/*
 * MIT License
 *
 * Copyright (c) 2026 Rio okta kusuma
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files, to deal in the Software
 * without restriction, including without limitation the rights to use, copy,
 * modify, merge, publish, distribute, sublicense, and/or sell copies of the
 * Software, and to permit persons to whom the Software is furnished to do so,
 * subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */
#include "gui/gui.h"
#include "gui/ui.h"
#include "gui/assets.h"
#include "gui/platform.h"

/*
 * Terminal app: a native window onto the RioOS shell. It does not run a second shell and has no private text model: the cells
 * come from the kernel's text console (the same model the full screen terminal mode and the serial line share), drawn with the
 * 8 x 16 monospace font in the console's 16 colours. Keys go to the shell exactly as typed on the keyboard; the mouse wheel,
 * dragging and Page Up / Page Down scroll the history. While the window is open the console is resized to the window
 * (62 x 42 cells); closing it gives the console its full size back. If the kernel has no text console (plat_term_info fails)
 * the window says so instead of showing a blank screen.
 */

namespace gui {

namespace
{
#define CSS(v) GUI_L6(v)
#define CSS100(v) ((int)(((long long)(v) * 2048 + 2250) / 4500))
#define VWQ (512 * 64)

constexpr int HEAD_PX = 44;
constexpr int CELL_W = 8, CELL_H = 16;
constexpr int T_COLS = 62, T_ROWS = 42;
constexpr int TX = 8, TY = 48;

const Color C_HEAD = 0xFF101314u;
const Color C_LINE = 0xFF1E2023u;
const Color C_WHITE = 0xFFFFFFFFu;
const Color C_MUTED = 0xFF8A918Fu;
const Color C_BLACK = 0xFF000000u;

/* Linux virtual console palette, the same the full screen console uses */
const uint32_t k_pal[16] = {0xFF000000u, 0xFFAA0000u, 0xFF00AA00u, 0xFFAA5500u, 0xFF0000AAu, 0xFFAA00AAu, 0xFF00AAAAu, 0xFFAAAAAAu,
                            0xFF555555u, 0xFFFF5555u, 0xFF55FF55u, 0xFFFFFF55u, 0xFF5555FFu, 0xFFFF55FFu, 0xFF55FFFFu, 0xFFFFFFFFu};

constexpr int LH(int px) { return ((px * 60800 + 32768) >> 16) + ((px * 16000 + 32768) >> 16); }

uint32_t s_shadow[T_ROWS][T_COLS];
int s_gen_valid;
uint32_t s_gen;
int s_unavail;
int s_last_off = -1, s_last_back = -1;
int s_cols = T_COLS, s_rows = T_ROWS;
int s_drag, s_drag_y, s_drag_acc;
int s_moved, s_down_y;
int s_kb_row = -1;
constexpr int KB_BTN_X = 512 - 52;                  /* keyboard button in the header (px) */

uint32_t cell_key(uint16_t cell, int cursor) { return (uint32_t)cell | (cursor ? 0x10000u : 0u); }

void reset_shadow()
{
    for (int r = 0; r < T_ROWS; ++r)
        for (int c = 0; c < T_COLS; ++c) s_shadow[r][c] = 0xFFFFFFFFu;
    s_gen_valid = 0;
    s_last_off = s_last_back = -1;
}

Rect row_rect(int r0, int r1) { return rect_make(0, TY + r0 * CELL_H, 512, (r1 - r0 + 1) * CELL_H); }

void paint_message(Surface& s, const Rect& c)
{
    ui_text_center(s, &c, F400_16, FF_ROBOTO, 0, VWQ, CSS(420), CSS(LH(16)), "Terminal tidak tersedia", C_WHITE, 0);
    ui_text_center(s, &c, F400_13, FF_ROBOTO, 0, VWQ, CSS(420 + LH(16) + 8), CSS(LH(13)), "Konsol teks kernel tidak aktif saat ini.", C_MUTED, 0);
}

void paint_header(Surface& s, const Rect& c, const PlatTermInfo* info)
{
    Rect h = rect_intersect(c, rect_make(0, 0, 512, HEAD_PX));
    if (rect_empty(h)) return;
    fill_rect(s, h, C_HEAD, 0);
    Rect l = rect_intersect(c, rect_make(0, HEAD_PX - 1, 512, 1));
    if (!rect_empty(l)) fill_rect(s, l, C_LINE, 0);
    ui_text(s, &c, F400_26, FF_ROBOTO, CSS(22), (HEAD_PX * 64 - CSS(LH(26))) / 2, CSS(LH(26)), "Terminal", C_WHITE, -CSS100(50));
    ui_icon_center(s, &c, I_KEYBOARD_22, (512 - 26) * 64, HEAD_PX * 32, C_WHITE);
    if (info)
    {
        char b[16];
        b[0] = 0;
        ui_append_int(b, (int)sizeof(b), s_cols, 0);
        ui_append(b, (int)sizeof(b), "x");
        ui_append_int(b, (int)sizeof(b), s_rows, 0);
        ui_text_right(s, &c, F400_12, FF_ROBOTO, 0, KB_BTN_X * 64 - CSS(6), (HEAD_PX * 64 - CSS(LH(12))) / 2, CSS(LH(12)), b, C_MUTED, 0);
    }
}

/* one text row: runs of cells with the same attribute are one rectangle and one string */
void paint_row(Surface& s, const Rect& c, int r, const PlatTermInfo& info)
{
    Rect rr = rect_intersect(c, rect_make(0, TY + r * CELL_H, 512, CELL_H));
    if (rect_empty(rr)) return;
    int cur_c = (info.cursor_visible && info.scroll_offset == 0 && info.cursor_row == r) ? info.cursor_col : -1;
    int col = 0;
    while (col < s_cols)
    {
        uint16_t cell = plat_term_cell(r, col);
        int attr = cell >> 8;
        int cursor = col == cur_c;
        int end = col + 1;
        if (!cursor)
            while (end < s_cols && end != cur_c && (int)(plat_term_cell(r, end) >> 8) == attr) ++end;
        int fgi = attr & 15, bgi = (attr >> 4) & 15;
        Color fg = k_pal[fgi], bg = k_pal[bgi];
        if (cursor)
        {
            Color t = fg;
            fg = bg;
            bg = t;
            if (fg == bg) fg = C_BLACK;
        }
        Rect run = rect_make(TX + col * CELL_W, TY + r * CELL_H, (end - col) * CELL_W, CELL_H);
        Rect vis = rect_intersect(run, rr);
        if (!rect_empty(vis))
        {
            fill_rect(s, vis, bg, 0);
            char buf[T_COLS + 2];
            int n = 0;
            for (int k = col; k < end && n < T_COLS; ++k)
            {
                unsigned ch = plat_term_cell(r, k) & 0xFFu;
                buf[n++] = (ch >= 32 && ch < 127) ? (char)ch : ' ';
            }
            buf[n] = 0;
            bool blank = true;
            for (int k = 0; k < n; ++k)
                if (buf[k] != ' ') blank = false;
            if (!blank) ui_text(s, &vis, F_MONO, FF_ROBOTO, run.x * 64, run.y * 64, CELL_H * 64, buf, fg, 0);
        }
        col = end;
    }
}

void paint_scrollbar(Surface& s, const Rect& c, const PlatTermInfo& info)
{
    Rect bar = rect_make(512 - 5, TY, 4, T_ROWS * CELL_H);
    Rect v = rect_intersect(bar, c);
    if (rect_empty(v)) return;
    fill_rect(s, v, C_BLACK, 0);
    if (info.scroll_offset <= 0 || info.scrollback_lines <= 0) return;
    int track_h = s_rows * CELL_H;
    int total = info.scrollback_lines + s_rows;
    int thumb_h = (int)((long long)track_h * s_rows / total);
    if (thumb_h < 12) thumb_h = 12;
    int span = track_h - thumb_h;
    int off = clampi(info.scroll_offset, 0, info.scrollback_lines);
    int top = (int)((long long)span * (info.scrollback_lines - off) / info.scrollback_lines);
    Rect thumb = rect_intersect(rect_make(bar.x + 1, TY + top, 2, thumb_h), c);
    if (!rect_empty(thumb)) fill_rect(s, thumb, 0xFF777777u, 0);
}

void paint(Surface& win, const Rect& clip)
{
    Rect c = rect_intersect(clip, surface_bounds(win));
    if (rect_empty(c)) return;
    fill_rect(win, c, C_BLACK, 0);
    PlatTermInfo info;
    if (plat_term_info(&info) != 0)
    {
        paint_header(win, c, 0);
        paint_message(win, c);
        return;
    }
    s_cols = clampi(info.cols, 1, T_COLS);
    s_rows = clampi(info.rows, 1, T_ROWS);
    paint_header(win, c, &info);
    for (int r = 0; r < s_rows; ++r) paint_row(win, c, r, info);
    paint_scrollbar(win, c, info);
}

/* the on-screen keyboard with the terminal row; the window is panned so the line with the cursor stays visible */
void kb_show()
{
    PlatTermInfo info;
    int row = 0;
    if (plat_term_info(&info) == 0) row = clampi(info.cursor_row, 0, s_rows - 1);
    s_kb_row = row;
    app_keyboard_show(KB_TERMINAL, row_rect(row, row));
}

void tap(int x, int y)
{
    if (s_unavail) return;
    if (y < HEAD_PX)
    {
        if (x < KB_BTN_X) return;
        if (app_keyboard_visible())
            app_keyboard_hide();
        else
            kb_show();
        return;
    }
    kb_show();
}

int on_event(const Event& e)
{
    switch (e.type)
    {
    case EV_KEY:
    {
        if (s_unavail) return 0;
        if (e.key == KEY_PGUP)
            plat_term_scroll(s_rows > 2 ? s_rows - 1 : 1);
        else if (e.key == KEY_PGDN)
            plat_term_scroll(-(s_rows > 2 ? s_rows - 1 : 1));
        else
            plat_term_key(e.key);
        return 1;
    }
    case EV_SCROLL:
        if (!s_unavail && e.scroll != 0) plat_term_scroll(e.scroll * 3);
        return 1;
    case EV_POINTER_DOWN:
        s_drag = 1;
        s_drag_y = e.y;
        s_drag_acc = 0;
        s_moved = 0;
        s_down_y = e.y;
        return 1;
    case EV_POINTER_MOVE:
        if (s_drag && absi(e.y - s_down_y) > 6) s_moved = 1;
        if (s_drag && !s_unavail)
        {
            s_drag_acc += e.y - s_drag_y;
            s_drag_y = e.y;
            int lines = s_drag_acc / CELL_H;
            if (lines != 0)
            {
                s_drag_acc -= lines * CELL_H;
                plat_term_scroll(lines);            /* dragging down shows older lines */
            }
        }
        return 1;
    case EV_POINTER_UP:
        if (s_drag && !s_moved) tap(e.x, e.y);
        s_drag = 0;
        return 1;
    case EV_POINTER_CANCEL:
        s_drag = 0;
        return 1;
    default:
        return 0;
    }
}

void on_open()
{
    plat_term_resize(T_COLS, T_ROWS);
    reset_shadow();
    s_drag = 0;
    s_unavail = 0;
    app_invalidate_all();
}

void on_close()
{
    s_drag = 0;
    plat_term_resize(0, 0);                         /* the console gets its full size back */
}

int on_tick(uint32_t now)
{
    (void)now;
    PlatTermInfo info;
    if (plat_term_info(&info) != 0)
    {
        if (!s_unavail)
        {
            s_unavail = 1;
            app_invalidate_all();
            return 1;
        }
        return 0;
    }
    if (s_unavail)
    {
        s_unavail = 0;
        reset_shadow();
        app_invalidate_all();
        return 1;
    }
    int cols = clampi(info.cols, 1, T_COLS), rows = clampi(info.rows, 1, T_ROWS);
    if (app_keyboard_visible() && clampi(info.cursor_row, 0, rows - 1) != s_kb_row) kb_show();       /* follow the cursor line */
    if (s_gen_valid && info.generation == s_gen && cols == s_cols && rows == s_rows) return 0;
    s_gen = info.generation;
    s_gen_valid = 1;
    int geom = cols != s_cols || rows != s_rows;
    s_cols = cols;
    s_rows = rows;
    int first = rows, last = -1;
    int cur_c = (info.cursor_visible && info.scroll_offset == 0) ? info.cursor_col : -1;
    for (int r = 0; r < rows; ++r)
    {
        int changed = 0;
        for (int c = 0; c < cols; ++c)
        {
            int cursor = r == info.cursor_row && c == cur_c;
            uint32_t k = cell_key(plat_term_cell(r, c), cursor);
            if (s_shadow[r][c] != k)
            {
                s_shadow[r][c] = k;
                changed = 1;
            }
        }
        if (changed)
        {
            if (r < first) first = r;
            if (r > last) last = r;
        }
    }
    int bar = info.scroll_offset != s_last_off || info.scrollback_lines != s_last_back;
    s_last_off = info.scroll_offset;
    s_last_back = info.scrollback_lines;
    if (geom)
    {
        app_invalidate_all();
        return 1;
    }
    if (last >= 0) app_invalidate(row_rect(first, last));
    if (bar) app_invalidate(rect_make(512 - 5, TY, 4, T_ROWS * CELL_H));
    return last >= 0 || bar;
}
}   // namespace

const App app_terminal = {"Terminal", on_open, on_close, paint, on_event, on_tick};

}   // namespace gui
