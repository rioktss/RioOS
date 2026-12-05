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

#include "gui/internal.h"
#include "gui/animation.h"

/*
 * On-screen keyboard. A system overlay: it is drawn after the application window and below the control centre, the lock screen
 * and the navigation bar, and it sends ordinary EV_KEY events to the application (so every text field works with touch or mouse
 * exactly like with the physical keyboard). Apps ask for it with app_keyboard_show() when a field gets the focus; the system
 * slides the panel up from the bottom and pans the application window up (adjustPan) so the focused field stays visible.
 *
 * Layouts: letters, numbers + symbols, more symbols, a number pad (clock fields) and the terminal variant (an extra row with
 * Esc, Tab, a sticky Ctrl and the arrow keys). A key acts when the finger is lifted on it (sliding to a neighbour key moves the
 * highlight); Backspace and the arrows act on press and repeat while held. Shift: one tap = next letter capital, a second quick tap
 * = caps lock. A preview bubble shows the pressed character above the key.
 *
 * Geometry is whole viewport pixels (512 x 768); the panel ends at the top of the navigation strip, its background reaches the
 * bottom edge so the navigation pill sits on it.
 */

namespace gui {

namespace
{
enum Kind { K_CHAR = 0, K_SHIFT, K_BACK, K_ENTER, K_SPACE, K_PAGE, K_CODE, K_CTRL, K_PAD };

struct Key
{
    int x, y, w, h;
    int kind;
    int code;                   /* K_CHAR: the character, K_PAGE: target page, K_CODE: key code */
    const char* label;          /* function keys; characters use s_lbl */
    int icon;                   /* -1 none */
};

struct Spec
{
    int w;                      /* weight */
    int kind;
    int code;
    const char* label;
    int icon;
};

constexpr int MAXK = 48;
constexpr int MARGIN = 4, GAP = 6;
constexpr int HANDLE_H = 20, PAD_V = 6;
constexpr int KEY_H = 44, TERM_ROW_H = 34;
constexpr int ZONE_H = 360;
constexpr uint32_t REPEAT_DELAY = 420, REPEAT_MS = 55;
constexpr int SLIDE_IN_MS = 240, SLIDE_OUT_MS = 170;

const Color C_PANEL = 0xFF202124u;
const Color C_KEY = 0xFF3C4043u;
const Color C_KEY_DN = 0xFF646A70u;
const Color C_FKEY = 0xFF2D2F33u;
const Color C_FKEY_DN = 0xFF55595F;
const Color C_ACC = 0xFFA8C7FAu;
const Color C_ACC_DN = 0xFF8AB4F8u;
const Color C_ON_ACC = 0xFF062E6Fu;
const Color C_TEXT = 0xFFE8EAEDu;
const Color C_MUTED = 0xFF9AA0A6u;
const Color C_BUBBLE = 0xFF5F6368u;

Key s_k[MAXK];
char s_lbl[MAXK][2];
int s_nk;
int s_mode, s_page, s_shift, s_ctrl;
uint32_t s_shift_t;
int s_want;                      /* the keyboard should be up */
int s_ptop;                      /* panel top (px) for the current mode */
int s_pan_target;
Tween s_tw;                      /* 0 .. 65536 */
int s_serial;
int s_pan_now;
int s_p_now;

/* pointer */
int s_down, s_sel;               /* finger down; key under it (-1 none, -2 hide handle) */
int s_rep_key;                   /* repeating key index or -1 */
uint32_t s_rep_next;
int s_lx, s_ly;

void tv_set(Tween* t, int v)
{
    t->active = 0;
    t->from = t->to = v;
    t->t0 = 0;
    t->delay = 0;
    t->dur = 1;
    t->ease = EASE_LINEAR;
}

int panel_top_for(int mode)
{
    int nav = nav_hit_rect().y;
    int rows_h = 4 * KEY_H + 3 * GAP;
    if (mode == KB_TERMINAL) rows_h += TERM_ROW_H + GAP;
    return nav - (HANDLE_H + PAD_V + rows_h + PAD_V);
}

void add_key(int x, int y, int w, int h, const Spec& sp)
{
    if (s_nk >= MAXK) return;
    Key& k = s_k[s_nk];
    k.x = x;
    k.y = y;
    k.w = w;
    k.h = h;
    k.kind = sp.kind;
    k.code = sp.code;
    k.label = sp.label;
    k.icon = sp.icon;
    s_lbl[s_nk][0] = 0;
    s_lbl[s_nk][1] = 0;
    ++s_nk;
}

/* one row: the keys share the width by weight; pads (K_PAD) are empty space without a gap behind them */
void place_row(int y, int h, const Spec* sp, int n)
{
    int total = 0, keys = 0;
    for (int i = 0; i < n; ++i)
    {
        total += sp[i].w;
        if (sp[i].kind != K_PAD) ++keys;
    }
    int avail = (512 - 2 * MARGIN) - (keys > 0 ? (keys - 1) * GAP : 0);
    int acc = 0, placed = 0;
    for (int i = 0; i < n; ++i)
    {
        int c0 = (int)((long long)avail * acc / total);
        acc += sp[i].w;
        int c1 = (int)((long long)avail * acc / total);
        if (sp[i].kind == K_PAD) continue;
        add_key(MARGIN + c0 + placed * GAP, y, c1 - c0, h, sp[i]);
        ++placed;
    }
}

constexpr Spec chr(int c, int w = 10) { return Spec{w, K_CHAR, c, 0, -1}; }

/* a row of characters from a string */
int chars_row(Spec* out, int at, const char* s, int w)
{
    for (int i = 0; s[i]; ++i) out[at++] = chr((unsigned char)s[i], w);
    return at;
}

void update_labels()
{
    for (int i = 0; i < s_nk; ++i)
    {
        if (s_k[i].kind != K_CHAR) continue;
        int c = s_k[i].code;
        if (s_page == 0 && s_shift && c >= 'a' && c <= 'z') c -= 32;
        s_lbl[i][0] = (char)c;
        s_lbl[i][1] = 0;
    }
}

void build()
{
    s_nk = 0;
    s_ptop = panel_top_for(s_mode);
    int y = s_ptop + HANDLE_H + PAD_V;
    Spec r[16];
    int n;
    if (s_mode == KB_TERMINAL)
    {
        r[0] = Spec{14, K_CODE, 27, "Esc", -1};
        r[1] = Spec{14, K_CODE, 9, "Tab", -1};
        r[2] = Spec{14, K_CTRL, 0, "Ctrl", -1};
        r[3] = Spec{14, K_CODE, 0x82, 0, I_ARROW_LEFT_24};
        r[4] = Spec{14, K_CODE, 0x80, 0, I_ARROW_UP_24};
        r[5] = Spec{14, K_CODE, 0x81, 0, I_ARROW_DOWN_24};
        r[6] = Spec{14, K_CODE, 0x83, 0, I_ARROW_RIGHT_24};
        place_row(y, TERM_ROW_H, r, 7);
        y += TERM_ROW_H + GAP;
    }
    if (s_mode == KB_NUMBER)
    {
        const char* digits[3] = {"123", "456", "789"};
        for (int row = 0; row < 3; ++row)
        {
            n = chars_row(r, 0, digits[row], 10);
            place_row(y, KEY_H, r, n);
            y += KEY_H + GAP;
        }
        r[0] = Spec{10, K_BACK, 0, 0, I_BACKSPACE_24};
        r[1] = chr('0');
        r[2] = Spec{10, K_ENTER, 0, 0, I_CHECK_24};
        place_row(y, KEY_H, r, 3);
        update_labels();
        return;
    }
    if (s_page == 0)
    {
        n = chars_row(r, 0, "qwertyuiop", 10);
        place_row(y, KEY_H, r, n);
        y += KEY_H + GAP;
        r[0] = Spec{5, K_PAD, 0, 0, -1};
        n = chars_row(r, 1, "asdfghjkl", 10);
        r[n++] = Spec{5, K_PAD, 0, 0, -1};
        place_row(y, KEY_H, r, n);
        y += KEY_H + GAP;
        r[0] = Spec{15, K_SHIFT, 0, 0, s_shift == 2 ? I_CAPS_24 : (s_shift ? I_SHIFT_ON_24 : I_SHIFT_24)};
        n = chars_row(r, 1, "zxcvbnm", 10);
        r[n++] = Spec{15, K_BACK, 0, 0, I_BACKSPACE_24};
        place_row(y, KEY_H, r, n);
        y += KEY_H + GAP;
    }
    else
    {
        if (s_page == 1)
        {
            n = chars_row(r, 0, "1234567890", 10);
            place_row(y, KEY_H, r, n);
            y += KEY_H + GAP;
            n = chars_row(r, 0, "-/:;()$&@\"", 10);
            place_row(y, KEY_H, r, n);
            y += KEY_H + GAP;
            r[0] = Spec{15, K_PAGE, 2, "#+=", -1};
        }
        else
        {
            n = chars_row(r, 0, "[]{}#%^*+=", 10);
            place_row(y, KEY_H, r, n);
            y += KEY_H + GAP;
            r[0] = Spec{15, K_PAD, 0, 0, -1};
            n = chars_row(r, 1, "_\\|~<>`", 10);
            r[n++] = Spec{15, K_PAD, 0, 0, -1};
            place_row(y, KEY_H, r, n);
            y += KEY_H + GAP;
            r[0] = Spec{15, K_PAGE, 1, "123", -1};
        }
        n = chars_row(r, 1, ".,?!'", 14);
        r[n++] = Spec{15, K_BACK, 0, 0, I_BACKSPACE_24};
        place_row(y, KEY_H, r, n);
        y += KEY_H + GAP;
    }
    r[0] = s_page == 0 ? Spec{15, K_PAGE, 1, "?123", -1} : Spec{15, K_PAGE, 0, "ABC", -1};
    r[1] = chr(',');
    r[2] = Spec{50, K_SPACE, ' ', "spasi", -1};
    r[3] = chr('.');
    r[4] = Spec{15, K_ENTER, 0, 0, I_ENTER_24};
    place_row(y, KEY_H, r, 5);
    update_labels();
}

int is_repeat(const Key& k) { return k.kind == K_BACK || (k.kind == K_CODE && k.code >= 0x80 && k.code <= 0x83); }

int key_at(int x, int y)
{
    if (y >= s_ptop && y < s_ptop + HANDLE_H) return -2;
    for (int i = 0; i < s_nk; ++i)
    {
        const Key& k = s_k[i];
        if (x >= k.x - GAP / 2 - (k.x <= MARGIN ? MARGIN : 0) && x < k.x + k.w + GAP / 2 + (k.x + k.w >= 512 - MARGIN ? MARGIN : 0) &&
            y >= k.y - GAP / 2 && y < k.y + k.h + GAP / 2)
            return i;
    }
    return -1;
}

void bump() { ++s_serial; }

void send_key(int code, uint32_t t)
{
    Event e;
    e.type = EV_KEY;
    e.x = s_lx;
    e.y = s_ly;
    e.key = code;
    e.scroll = 0;
    e.time = t;
    launcher_event(e);
}

void set_page(int p)
{
    s_page = p;
    build();
    bump();
}

void fire(int idx, uint32_t t)
{
    const Key& k = s_k[idx];
    switch (k.kind)
    {
    case K_CHAR:
    {
        int c = k.code;
        if (s_page == 0 && s_shift && c >= 'a' && c <= 'z') c -= 32;
        if (s_ctrl)
        {
            int u = (c >= 'a' && c <= 'z') ? c - 32 : c;
            if (u >= '@' && u <= '_') c = u & 0x1F;
            s_ctrl = 0;
            bump();
        }
        send_key(c, t);
        if (s_shift == 1)
        {
            s_shift = 0;
            build();
            bump();
        }
        break;
    }
    case K_SPACE:
        send_key(' ', t);
        break;
    case K_BACK:
        send_key(KEY_BACKSPACE, t);
        break;
    case K_ENTER:
        send_key(KEY_ENTER, t);
        break;
    case K_CODE:
        send_key(k.code, t);
        s_ctrl = 0;
        break;
    case K_SHIFT:
        if (s_shift == 2)
            s_shift = 0;
        else if (s_shift == 1 && (uint32_t)(t - s_shift_t) < 400u)
            s_shift = 2;
        else
            s_shift = s_shift ? 0 : 1;
        s_shift_t = t;
        build();
        bump();
        break;
    case K_CTRL:
        s_ctrl = !s_ctrl;
        bump();
        break;
    case K_PAGE:
        set_page(k.code);
        break;
    default:
        break;
    }
}

void hide_now_state()
{
    s_want = 0;
    s_down = 0;
    s_sel = -1;
    s_rep_key = -1;
    s_pan_target = 0;
    tv_set(&s_tw, 0);
}
}   // namespace

void osk_init()
{
    s_nk = 0;
    s_mode = KB_TEXT;
    s_page = s_shift = s_ctrl = 0;
    s_shift_t = 0;
    s_serial = 0;
    s_pan_now = s_p_now = 0;
    s_lx = s_ly = 0;
    hide_now_state();
}

void osk_reset()
{
    int was = s_want || s_p_now > 0;
    hide_now_state();
    if (was) bump();
}

void app_keyboard_show(int mode, const Rect& focus)
{
    if (!g_prefs.osk || !launcher_app_open()) return;
    if (mode < KB_TEXT || mode > KB_TERMINAL) mode = KB_TEXT;
    uint32_t now = gui_now();
    if (!s_want || s_mode != mode)
    {
        s_mode = mode;
        s_page = 0;
        s_shift = 0;
        s_ctrl = 0;
        build();
        bump();
    }
    int bottom = focus.y + focus.h + 8;
    int pan = bottom - s_ptop;
    int limit = focus.y - 4;
    if (pan > limit) pan = limit;
    pan = clampi(pan, 0, GUI_VIEW_H - s_ptop);
    if (pan != s_pan_target) s_pan_target = pan;
    if (!s_want)
    {
        s_want = 1;
        tween_start(&s_tw, now, tween_value(&s_tw, now), Q16_ONE, SLIDE_IN_MS, 0, EASE_IOS);
    }
}

void app_keyboard_hide()
{
    if (!s_want) return;
    uint32_t now = gui_now();
    s_want = 0;
    s_down = 0;
    s_sel = -1;
    s_rep_key = -1;
    tween_start(&s_tw, now, tween_value(&s_tw, now), 0, SLIDE_OUT_MS, 0, EASE_OUT);
    bump();
}

int app_keyboard_visible() { return s_want; }
int app_keyboard_enabled() { return g_prefs.osk; }

void app_keyboard_set_enabled(int on)
{
    int v = on ? 1 : 0;
    if (v != g_prefs.osk)
    {
        g_prefs.osk = v;
        prefs_changed(plat_millis());
    }
    if (!g_prefs.osk) app_keyboard_hide();
}

void osk_update(uint32_t now)
{
    Scene& s = g_scene;
    int p = clampi(tween_value(&s_tw, now), 0, Q16_ONE);
    if (!launcher_app_open() && !s_want && p > 0)
    {
        hide_now_state();
        p = 0;
    }
    if (p == 0 && !s_want) s_pan_target = 0;
    s_p_now = p;
    s_pan_now = (int)(((long long)s_pan_target * p) >> 16);
    if (s_rep_key >= 0 && s_down && s_sel == s_rep_key && (int32_t)(now - s_rep_next) >= 0)
    {
        send_key(s_k[s_rep_key].kind == K_BACK ? KEY_BACKSPACE : s_k[s_rep_key].code, now);
        s_rep_next = now + REPEAT_MS;
    }
    s.osk_p = p;
    s.osk_pan = s_pan_now;
    s.osk_serial = s_serial;
}

int osk_busy(uint32_t now)
{
    return tween_running(&s_tw, now) || (s_rep_key >= 0 && s_down);
}

int osk_pan() { return g_scene.osk_pan; }

int osk_hit(int vx, int vy)
{
    if (!s_want || s_p_now <= 0 || s_nk == 0) return 0;
    return vx >= 0 && vx < GUI_VIEW_W && vy >= s_ptop && vy < GUI_VIEW_H;
}

void osk_pointer(int type, int vx, int vy, uint32_t t)
{
    s_lx = vx;
    s_ly = vy;
    if (type == EV_POINTER_DOWN)
    {
        s_down = 1;
        s_sel = key_at(vx, vy);
        s_rep_key = -1;
        if (s_sel >= 0 && is_repeat(s_k[s_sel]))
        {
            fire(s_sel, t);
            s_rep_key = s_sel;
            s_rep_next = t + REPEAT_DELAY;
        }
        bump();
    }
    else if (type == EV_POINTER_MOVE)
    {
        if (!s_down) return;
        int ns = key_at(vx, vy);
        if (ns != s_sel)
        {
            s_sel = ns;
            bump();
        }
    }
    else if (type == EV_POINTER_UP)
    {
        int sel = s_sel, rep = s_rep_key;
        s_down = 0;
        s_sel = -1;
        s_rep_key = -1;
        if (sel == -2)
            app_keyboard_hide();
        else if (sel >= 0 && rep != sel)
            fire(sel, t);
        bump();
    }
    else
    {
        s_down = 0;
        s_sel = -1;
        s_rep_key = -1;
        bump();
    }
}

int osk_key_center(int what, int* cx, int* cy)
{
    if (!s_want || s_nk == 0) return 0;
    if (what == OSK_KEY_HANDLE)
    {
        *cx = GUI_VIEW_W / 2;
        *cy = s_ptop + HANDLE_H / 2;
        return 1;
    }
    for (int i = 0; i < s_nk; ++i)
    {
        const Key& k = s_k[i];
        int hit = 0;
        if (what >= 0)
            hit = (k.kind == K_CHAR || k.kind == K_SPACE || k.kind == K_CODE) && k.code == what;
        else if (what == OSK_KEY_SHIFT) hit = k.kind == K_SHIFT;
        else if (what == OSK_KEY_BACK) hit = k.kind == K_BACK;
        else if (what == OSK_KEY_ENTER) hit = k.kind == K_ENTER;
        else if (what == OSK_KEY_CTRL) hit = k.kind == K_CTRL;
        else if (what <= OSK_KEY_PAGE0) hit = k.kind == K_PAGE && k.code == OSK_KEY_PAGE0 - what;
        if (!hit) continue;
        *cx = k.x + k.w / 2;
        *cy = k.y + k.h / 2;
        return 1;
    }
    return 0;
}

int osk_state(int* mode, int* page, int* shift, int* ctrl)
{
    *mode = s_mode;
    *page = s_page;
    *shift = s_shift;
    *ctrl = s_ctrl;
    return s_want;
}

Rect osk_zone()
{
    int y = GUI_VIEW_H - ZONE_H;
    return rect_make(0, y, GUI_VIEW_W, ZONE_H);
}

namespace
{
int q(int px) { return px * 64; }

void paint_key(Surface& d, const Rect& clip, int idx, int oy, int p_full)
{
    const Key& k = s_k[idx];
    int down = s_down && s_sel == idx;
    Color bg = C_KEY, fg = C_TEXT;
    switch (k.kind)
    {
    case K_CHAR:
    case K_SPACE:
        bg = down ? C_KEY_DN : C_KEY;
        break;
    case K_ENTER:
        bg = down ? C_ACC_DN : C_ACC;
        fg = C_ON_ACC;
        break;
    case K_SHIFT:
        bg = s_shift == 2 ? C_ACC : (s_shift == 1 ? C_KEY_DN : C_FKEY);
        if (down) bg = C_FKEY_DN;
        if (s_shift == 2) fg = C_ON_ACC;
        break;
    case K_CTRL:
        bg = s_ctrl ? C_ACC : (down ? C_FKEY_DN : C_FKEY);
        if (s_ctrl) fg = C_ON_ACC;
        break;
    default:
        bg = down ? C_FKEY_DN : C_FKEY;
        break;
    }
    int y = k.y + oy;
    ui_fill(d, &clip, q(k.x), q(y), q(k.w), q(k.h), q(7), bg);
    if (k.icon >= 0)
    {
        ui_icon_center(d, &clip, k.icon, q(k.x) + q(k.w) / 2, q(y) + q(k.h) / 2, fg);
        return;
    }
    const char* txt = k.kind == K_CHAR ? s_lbl[idx] : k.label;
    if (!txt || !txt[0]) return;
    int font = k.kind == K_CHAR ? F400_24 : (k.kind == K_SPACE ? F400_14 : F500_14);
    Color tc = k.kind == K_SPACE ? C_MUTED : fg;
    int lh = ui_line_height(font, FF_ROBOTO);
    ui_text_center(d, &clip, font, FF_ROBOTO, q(k.x), q(k.w), q(y) + (q(k.h) - lh) / 2, lh, txt, tc, 0);
    (void)p_full;
}
}   // namespace

void draw_osk(Surface& d, const Rect& clip, const Scene& sc)
{
    if (sc.osk_p <= 0 || s_nk == 0) return;
    int ph = GUI_VIEW_H - s_ptop;
    int oy = (int)(((long long)(Q16_ONE - sc.osk_p) * ph) >> 16);
    int top = s_ptop + oy;
    ui_fill(d, &clip, 0, q(top), q(GUI_VIEW_W), q(GUI_VIEW_H - top), 0, C_PANEL);
    ui_fill(d, &clip, 0, q(top), q(GUI_VIEW_W), 64, 0, rgbp(255, 255, 255, 12));
    ui_icon_center(d, &clip, I_CHEVRON_DOWN_24, q(GUI_VIEW_W / 2), q(top + HANDLE_H / 2 + 1), C_MUTED);
    int full = sc.osk_p >= Q16_ONE;
    for (int i = 0; i < s_nk; ++i) paint_key(d, clip, i, oy, full);
    if (full && s_down && s_sel >= 0 && s_k[s_sel].kind == K_CHAR)
    {
        const Key& k = s_k[s_sel];
        int bw = k.w + 16, bh = k.h + 16;
        int bx = clampi(k.x - 8, 2, GUI_VIEW_W - bw - 2), by = k.y - bh - 2;
        if (by < 2) by = 2;
        ui_shadow(d, &clip, q(bx), q(by), q(bw), q(bh), q(10), 0, q(3), q(10), rgbp(0, 0, 0, 35));
        ui_fill(d, &clip, q(bx), q(by), q(bw), q(bh), q(10), C_BUBBLE);
        int lh = ui_line_height(F400_36, FF_ROBOTO);
        ui_text_center(d, &clip, F400_36, FF_ROBOTO, q(bx), q(bw), q(by) + (q(bh) - lh) / 2, lh, s_lbl[s_sel], C_TEXT, 0);
    }
}

}   // namespace gui
