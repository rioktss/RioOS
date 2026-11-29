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

#include "gui/ui.h"

namespace gui {

/* ---- text metrics --------------------------------------------------------------------------------------------------- */
namespace
{
/* Roboto ascent / descent per em in 16.16 (hhea 1900 / 500 of 2048): the page's body font (phone.css) for every screen */
const int k_asc = 60800;        /* 0.9277 */
const int k_desc = 16000;       /* 0.2441 */

/* whole css pixel ascent / descent of a font as Chrome computes them for the line box */
void css_metrics(const Font* f, int family, int* asc_q6, int* desc_q6)
{
    (void)family;
    int css_px = (int)(((long long)f->size_q6 * 45 + 1024) / 2048);
    if (css_px < 1) css_px = 1;
    int a = (int)(((long long)css_px * k_asc + 32768) >> 16);
    int d = (int)(((long long)css_px * k_desc + 32768) >> 16);
    *asc_q6 = GUI_L6(a);
    *desc_q6 = GUI_L6(d);
}
}   // namespace

int ui_line_height(int font_id, int family)
{
    const Font* f = font_get(font_id);
    if (!f) return 0;
    int a, d;
    css_metrics(f, family, &a, &d);
    return a + d;
}

int ui_baseline(const Font* f, int family, int top, int line_h)
{
    int a, d;
    css_metrics(f, family, &a, &d);
    if (line_h <= 0) line_h = a + d;
    return top + (line_h - a - d) / 2 + a;
}

static int text_advance(const Font* f, const char* str, int ls, int* count)
{
    int pen = 0, n = 0;
    unsigned prev = 0;
    const char* p = str;
    for (;;)
    {
        unsigned cp = utf8_next(&p);
        if (!cp) break;
        const Glyph* g = font_glyph(f, cp);
        if (!g) continue;
        if (prev) pen += font_kern(f, prev, cp);
        pen += g->adv + ls;
        prev = cp;
        ++n;
    }
    if (count) *count = n;
    return pen;
}

int ui_text_width(int font_id, const char* str, int ls)
{
    const Font* f = font_get(font_id);
    if (!f || !str) return 0;
    return text_advance(f, str, ls, 0);
}

int ui_text(Surface& s, const Rect* clip, int font_id, int family, int x, int top, int line_h, const char* str, Color c, int ls)
{
    const Font* f = font_get(font_id);
    if (!f || !str) return x;
    int base = q6_round(ui_baseline(f, family, top, line_h));
    int pen = x;
    unsigned prev = 0;
    const char* p = str;
    for (;;)
    {
        unsigned cp = utf8_next(&p);
        if (!cp) break;
        const Glyph* g = font_glyph(f, cp);
        if (!g) continue;
        if (prev) pen += font_kern(f, prev, cp);
        const uint8_t* bm = glyph_bitmap(f, g);
        if (bm) blit_mask(s, q6_round(pen) + g->bx, base + g->by, bm, g->w, g->h, g->w, c, clip);
        pen += g->adv + ls;
        prev = cp;
    }
    return pen;
}

int ui_text_center(Surface& s, const Rect* clip, int font_id, int family, int box_x, int box_w, int top, int line_h, const char* str, Color c, int ls)
{
    int w = ui_text_width(font_id, str, ls);
    return ui_text(s, clip, font_id, family, box_x + (box_w - w) / 2, top, line_h, str, c, ls);
}

int ui_text_right(Surface& s, const Rect* clip, int font_id, int family, int box_x, int box_w, int top, int line_h, const char* str, Color c, int ls)
{
    int w = ui_text_width(font_id, str, ls);
    return ui_text(s, clip, font_id, family, box_x + box_w - w, top, line_h, str, c, ls);
}

/* ---- wrapping ---------------------------------------------------------------------------------------------------- */
namespace
{
/* finds the end of the next line of the paragraph starting at `s`; returns the pointer past the consumed text (after a
   break space / newline) and sets *line_end to the end of the visible text */
const char* next_line(const Font* f, const char* s, int max_w, const char** line_end)
{
    const char* p = s;
    const char* last_break = 0;          /* end of the text before a space we could break at */
    const char* after_break = 0;
    int pen = 0;
    unsigned prev = 0;
    for (;;)
    {
        const char* at = p;
        unsigned cp = utf8_next(&p);
        if (cp == 0)
        {
            *line_end = at;
            return at;
        }
        if (cp == '\n')
        {
            *line_end = at;
            return p;
        }
        const Glyph* g = font_glyph(f, cp);
        int adv = g ? g->adv : 0;
        int k = (g && prev) ? font_kern(f, prev, cp) : 0;
        if (cp == ' ')
        {
            last_break = at;
            after_break = p;
            pen += k + adv;
            prev = cp;
            continue;
        }
        if (pen + k + adv > max_w && at != s)
        {
            if (last_break)
            {
                *line_end = last_break;
                return after_break;
            }
            *line_end = at;                 /* a single word wider than the box: break inside it */
            return at;
        }
        pen += k + adv;
        prev = cp;
    }
}

int copy_line(char* dst, int cap, const char* a, const char* b)
{
    int n = 0;
    while (a < b && n < cap - 1) dst[n++] = *a++;
    dst[n] = 0;
    return n;
}
}   // namespace

int ui_text_lines(int font_id, int max_w, const char* str)
{
    const Font* f = font_get(font_id);
    if (!f || !str || !*str) return 0;
    int n = 0;
    const char* p = str;
    while (*p && n < 1000)
    {
        const char* e;
        const char* nx = next_line(f, p, max_w, &e);
        ++n;
        if (nx == p) break;
        p = nx;
    }
    return n;
}

int ui_text_wrap(Surface& s, const Rect* clip, int font_id, int family, int x, int top, int line_h, int max_w, const char* str, Color c, int max_lines)
{
    const Font* f = font_get(font_id);
    if (!f || !str) return 0;
    int n = 0;
    const char* p = str;
    char buf[200];
    while (*p && n < max_lines)
    {
        const char* e;
        const char* nx = next_line(f, p, max_w, &e);
        copy_line(buf, sizeof(buf), p, e);
        ui_text(s, clip, font_id, family, x, top + n * line_h, line_h, buf, c, 0);
        ++n;
        if (nx == p) break;
        p = nx;
    }
    return n;
}

void ui_text_fit(Surface& s, const Rect* clip, int font_id, int family, int x, int top, int line_h, int max_w, const char* str, Color c)
{
    const Font* f = font_get(font_id);
    if (!f || !str) return;
    if (text_advance(f, str, 0, 0) <= max_w)
    {
        ui_text(s, clip, font_id, family, x, top, line_h, str, c, 0);
        return;
    }
    const Glyph* dots = font_glyph(f, 0x2026);
    static const char ell_utf8[] = "\xE2\x80\xA6";
    const char* ell = (dots && dots->cp == 0x2026) ? ell_utf8 : "...";
    int ew = text_advance(f, ell, 0, 0);
    char buf[200];
    int n = 0, pen = 0;
    unsigned prev = 0;
    const char* p = str;
    for (;;)
    {
        const char* at = p;
        unsigned cp = utf8_next(&p);
        if (!cp) break;
        const Glyph* g = font_glyph(f, cp);
        if (!g) continue;
        int adv = g->adv + (prev ? font_kern(f, prev, cp) : 0);
        if (pen + adv + ew > max_w) break;
        int len = (int)(p - at);
        if (n + len >= (int)sizeof(buf) - 8) break;
        for (int i = 0; i < len; ++i) buf[n++] = at[i];
        pen += adv;
        prev = cp;
    }
    for (const char* q = ell; *q && n < (int)sizeof(buf) - 1; ++q) buf[n++] = *q;
    buf[n] = 0;
    ui_text(s, clip, font_id, family, x, top, line_h, buf, c, 0);
}

/* ---- shapes ------------------------------------------------------------------------------------------------------ */
void ui_fill(Surface& s, const Rect* clip, int x, int y, int w, int h, int r, Color c) { fill_rrect(s, x, y, w, h, r, r, paint_solid(c), clip); }

void ui_fill_vgrad(Surface& s, const Rect* clip, int x, int y, int w, int h, int r, Color top, Color bottom)
{
    fill_rrect(s, x, y, w, h, r, r, paint_vgrad(top, bottom, y, y + h), clip);
}

void ui_border(Surface& s, const Rect* clip, int x, int y, int w, int h, int r, int bw, Color c) { stroke_rrect(s, x, y, w, h, r, r, bw, c, clip); }

void ui_circle(Surface& s, const Rect* clip, int cx, int cy, int radius, Color c) { fill_circle(s, cx, cy, radius, c, clip); }

void ui_shadow(Surface& s, const Rect* clip, int x, int y, int w, int h, int r, int dx, int dy, int blur, Color c)
{
    shadow_rrect_outside(s, x, y, w, h, r, r, dx, dy, blur / 2, c, clip);
}

void ui_icon(Surface& s, const Rect* clip, int icon_id, int px, int py, Color c)
{
    const uint8_t* a8;
    int w, h;
    if (asset_icon(icon_id, &a8, &w, &h)) return;
    blit_mask(s, px, py, a8, w, h, w, c, clip);
}

void ui_icon_center(Surface& s, const Rect* clip, int icon_id, int cx, int cy, Color c)
{
    const uint8_t* a8;
    int w, h;
    if (asset_icon(icon_id, &a8, &w, &h)) return;
    blit_mask(s, q6_round(cx - w * 32), q6_round(cy - h * 32), a8, w, h, w, c, clip);
}

void ui_avatar(Surface& s, const Rect* clip, int cx, int cy, int radius, Color bg, Color fg, const char* letter, int font_id, int family)
{
    fill_circle(s, cx, cy, radius, bg, clip);
    int lh = ui_line_height(font_id, family);
    ui_text_center(s, clip, font_id, family, cx - radius, 2 * radius, cy - lh / 2, lh, letter, fg, 0);
}

/* ---- strings ----------------------------------------------------------------------------------------------------- */
int ui_len(const char* s)
{
    int n = 0;
    while (s && s[n]) ++n;
    return n;
}

int ui_append(char* dst, int cap, const char* s)
{
    int n = ui_len(dst);
    if (cap <= 0) return 0;
    while (s && *s && n < cap - 1) dst[n++] = *s++;
    dst[n] = 0;
    return n;
}

int ui_append_int(char* dst, int cap, int value, int min_digits)
{
    char tmp[16];
    int n = 0;
    unsigned v = value < 0 ? 0u - (unsigned)value : (unsigned)value;
    do
    {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v && n < 12);
    while (n < min_digits && n < 12) tmp[n++] = '0';
    if (value < 0) tmp[n++] = '-';
    int len = ui_len(dst);
    while (n && len < cap - 1) dst[len++] = tmp[--n];
    if (cap > 0) dst[len] = 0;
    return len;
}

void ui_copy(char* dst, int cap, const char* s)
{
    if (cap <= 0) return;
    int n = 0;
    while (s && s[n] && n < cap - 1)
    {
        dst[n] = s[n];
        ++n;
    }
    dst[n] = 0;
}

int ui_eq(const char* a, const char* b)
{
    if (!a || !b) return a == b;
    while (*a && *a == *b)
    {
        ++a;
        ++b;
    }
    return *a == *b;
}

static char lower_ascii(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

int ui_contains_ci(const char* hay, const char* needle)
{
    if (!needle || !*needle) return 1;
    if (!hay) return 0;
    for (; *hay; ++hay)
    {
        int i = 0;
        while (needle[i] && hay[i] && lower_ascii(hay[i]) == lower_ascii(needle[i])) ++i;
        if (!needle[i]) return 1;
        if (!hay[i]) return 0;
    }
    return 0;
}

/* ---- scroller ---------------------------------------------------------------------------------------------------- */
namespace
{
const int SLOP_PX = 8;
const int FLING_MAX = 64 * 6000;        /* Q6 / s */
const int FLING_MIN = 64 * 24;
}   // namespace

void scroller_init(Scroller* s)
{
    s->pos = s->max = s->vel = s->dragging = s->start_y = s->start_pos = s->last_y = 0;
    s->last_t = s->tick_t = 0;
    s->moved = s->vel_sample = 0;
}

void scroller_set_max(Scroller* s, int max_q6)
{
    s->max = max_q6 < 0 ? 0 : max_q6;
    s->pos = clampi(s->pos, 0, s->max);
}

void scroller_down(Scroller* s, int y_px, uint32_t t)
{
    s->dragging = 1;
    s->start_y = y_px;
    s->start_pos = s->pos;
    s->last_y = y_px;
    s->last_t = t;
    s->moved = 0;
    s->vel = 0;
    s->vel_sample = 0;
}

int scroller_move(Scroller* s, int y_px, uint32_t t)
{
    if (!s->dragging) return 0;
    int dy = y_px - s->start_y;
    if (!s->moved && absi(dy) > SLOP_PX) s->moved = 1;
    int dt = (int)(t - s->last_t);
    if (dt > 0)
    {
        int v = (int)(((long long)(s->last_y - y_px) * 64 * 1000) / dt);
        s->vel_sample = (s->vel_sample * 2 + v) / 3;
    }
    s->last_y = y_px;
    s->last_t = t;
    if (!s->moved) return 0;
    int np = clampi(s->start_pos - dy * 64, 0, s->max);
    if (np == s->pos) return 0;
    s->pos = np;
    return 1;
}

void scroller_up(Scroller* s, uint32_t t)
{
    if (!s->dragging) return;
    s->dragging = 0;
    if (s->moved && (int)(t - s->last_t) < 90) s->vel = clampi(s->vel_sample, -FLING_MAX, FLING_MAX);
    else s->vel = 0;
    s->tick_t = t;
}

int scroller_wheel(Scroller* s, int notches)
{
    int np = clampi(s->pos - notches * GUI_L6(100), 0, s->max);
    s->vel = 0;
    if (np == s->pos) return 0;
    s->pos = np;
    return 1;
}

int scroller_tick(Scroller* s, uint32_t now)
{
    if (s->dragging || s->vel == 0) return 0;
    int dt = (int)(now - s->tick_t);
    if (dt <= 0) return 0;
    if (dt > 100) dt = 100;
    s->tick_t = now;
    int np = s->pos + (int)(((long long)s->vel * dt) / 1000);
    s->vel -= (int)(((long long)s->vel * dt * 3) / 1000);       /* about 3 / s exponential friction */
    if (absi(s->vel) < FLING_MIN) s->vel = 0;
    if (np <= 0 || np >= s->max)
    {
        np = clampi(np, 0, s->max);
        s->vel = 0;
    }
    if (np == s->pos) return 0;
    s->pos = np;
    return 1;
}

int scroller_was_drag(const Scroller* s) { return s->moved; }

/* ---- text field -------------------------------------------------------------------------------------------------- */
void tf_init(TextField* t, int max_len)
{
    t->text[0] = 0;
    t->len = t->caret = 0;
    t->max = clampi(max_len, 1, (int)sizeof(t->text) - 1);
}

void tf_clear(TextField* t)
{
    t->text[0] = 0;
    t->len = t->caret = 0;
}

int tf_key(TextField* t, int key)
{
    if (key >= 32 && key < 127)
    {
        if (t->len >= t->max) return 0;
        for (int i = t->len; i > t->caret; --i) t->text[i] = t->text[i - 1];
        t->text[t->caret++] = (char)key;
        t->text[++t->len] = 0;
        return 1;
    }
    switch (key)
    {
    case KEY_BACKSPACE:
        if (t->caret <= 0) return 0;
        for (int i = t->caret - 1; i < t->len; ++i) t->text[i] = t->text[i + 1];
        --t->caret;
        --t->len;
        return 1;
    case KEY_DELETE:
        if (t->caret >= t->len) return 0;
        for (int i = t->caret; i < t->len; ++i) t->text[i] = t->text[i + 1];
        --t->len;
        return 1;
    case KEY_LEFT:
        if (t->caret <= 0) return 0;
        --t->caret;
        return 1;
    case KEY_RIGHT:
        if (t->caret >= t->len) return 0;
        ++t->caret;
        return 1;
    case KEY_HOME:
        if (!t->caret) return 0;
        t->caret = 0;
        return 1;
    case KEY_END:
        if (t->caret == t->len) return 0;
        t->caret = t->len;
        return 1;
    default:
        return 0;
    }
}

void tf_paint(const TextField* t, Surface& s, const Rect* clip, int font_id, int family, int x, int top, int line_h, int w, Color color,
              Color ph_color, const char* placeholder, int focus, int caret_on)
{
    Rect area = ui_rect_q6(x, top, w, line_h > 0 ? line_h : ui_line_height(font_id, family));
    Rect c = clip ? rect_intersect(*clip, area) : area;
    if (rect_empty(c)) return;
    int lh = ui_line_height(font_id, family);
    int shift = 0;
    char head[160];
    int n = t->caret < (int)sizeof(head) - 1 ? t->caret : (int)sizeof(head) - 1;
    for (int i = 0; i < n; ++i) head[i] = t->text[i];
    head[n] = 0;
    int caret_x = ui_text_width(font_id, head, 0);
    if (caret_x > w - 64) shift = caret_x - (w - 64);
    if (t->len == 0)
    {
        if (placeholder) ui_text(s, &c, font_id, family, x, top, line_h, placeholder, ph_color, 0);
    }
    else
        ui_text(s, &c, font_id, family, x - shift, top, line_h, t->text, color, 0);
    if (focus && caret_on)
    {
        int ch = lh;
        int cy = top + ((line_h > 0 ? line_h : lh) - ch) / 2;
        Rect cr = ui_rect_q6(x + caret_x - shift, cy, 64, ch);
        fill_rect(s, cr, color, &c);
    }
}

}   /* namespace gui */
