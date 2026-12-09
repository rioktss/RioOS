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
#include "gui/animation.h"
#include "gui/platform.h"
#include "gui/internal.h"

/*
 * Doom app (games/doom): the Doom engine runs inside the kernel and this window is its screen and its controls. Portrait on purpose:
 * the picture (320 x 200, shown 512 x 384 with Doom's tall pixels) is on top and the touch controls are below it.
 *
 *   header      y   0..40    title, status (IWAD, frames per second) and the X that closes the window
 *   game        y  40..424   the picture. Touch and hold = fire, drag sideways while holding = turn
 *   latches     y 430..468   AUTO (keeps firing), LARI (run), GESER (the stick strafes), PETA (map), MENU (Esc)
 *   stick       left         drag from the centre: up / down = walk, left / right = turn (strafe with GESER), far out = run.
 *                            While Doom's own menu is open the stick moves the menu cursor instead
 *   buttons     right        TEMBAK (fire), AKSI (use / open), previous / next weapon, OK (Enter), Y and N (the menu's questions)
 *
 * The pointer is a single finger (Termux:X11 and the GUI event model), hence the latches: AUTO lets one thumb walk and shoot at once.
 * A physical keyboard works as in Doom (arrows, Ctrl fire, Space use, Shift run, Alt strafe, 1..7 weapons, Esc menu); it is read as key
 * down / up state, so held keys behave. Without such a keyboard the typed keys (EV_KEY) are used as short presses.
 *
 * The game keeps running (paused: it is only stepped while the window is open) when the window is closed with the X or the navigation
 * gesture, and goes on where it was when the window is opened again; Doom's menu -> Quit ends it, leaving the GUI for the text console
 * stops it. The engine starts about 0.65 s after the window opened (the opening animation first) and blocks the screen while it
 * loads the WAD.
 */

namespace gui {

namespace
{
/* Doom key codes (games/doom/engine/doomkeys.h) */
enum
{
    DK_ESC = 27,
    DK_ENTER = 13,
    DK_TAB = 9,
    DK_BACKSPACE = 0x7F,
    DK_RIGHT = 0xAE,
    DK_LEFT = 0xAC,
    DK_UP = 0xAD,
    DK_DOWN = 0xAF,
    DK_STRAFE_L = 0xA0,
    DK_STRAFE_R = 0xA1,
    DK_USE = 0xA2,
    DK_FIRE = 0xA3,
    DK_SHIFT = 0xB6,
    DK_ALT = 0xB8,
    DK_F1 = 0xBB,
    DK_F11 = 0xD7,
    DK_F12 = 0xD8,
    DK_PAUSE = 0xFF
};

constexpr int GAME_X = 0, GAME_Y = 40, GAME_W = 512, GAME_H = 384;
constexpr int PAD_X = 8, PAD_Y = 476, PAD_W = 248, PAD_H = 260;     /* where a touch grabs the stick */
constexpr int PAD_CX = 132, PAD_CY = 606, PAD_R = 108, PAD_KNOB = 34, PAD_TRAVEL = 72;
constexpr int PAD_DEAD = 26, PAD_RUN = 88;
constexpr int AIM_DEAD = 28;
constexpr uint32_t MIN_HOLD_MS = 60;        /* a key stays down at least this long: Doom reads use / fire once per game tic (28 ms) */
constexpr uint32_t LOAD_DELAY_MS = 650;     /* let the opening animation finish before the engine blocks the screen */

const Color C_BG = 0xFF0B0C0Eu;
const Color C_HEAD = 0xFF14161Au;
const Color C_PANEL = 0xFF101214u;
const Color C_BTN = 0xFF26292Du;
const Color C_BTN_ON = 0xFF3C4148u;
const Color C_FIRE = 0xFF9C2A22u;
const Color C_FIRE_ON = 0xFFE5483Eu;
const Color C_ACC = 0xFFA8C7FAu;
const Color C_ON_ACC = 0xFF062E6Fu;
const Color C_TEXT = 0xFFE3E3E3u;
const Color C_MUTED = 0xFF8A918Fu;
const Color C_RED = 0xFFE53935u;

enum Btn
{
    B_AUTO = 0,
    B_RUN,
    B_STRAFE,
    B_MAP,
    B_MENU,
    B_FIRE,
    B_USE,
    B_PREV,
    B_NEXT,
    B_OK,
    B_Y,
    B_N,
    B_COUNT
};

struct BtnDef
{
    int x, y, w, h;
    const char* label;
    int key;            /* Doom key; 0 for the latches */
    int font;
};

const BtnDef k_btn[B_COUNT] = {
    {8, 430, 94, 38, "AUTO", 0, F500_16},
    {108, 430, 94, 38, "LARI", 0, F500_16},
    {208, 430, 94, 38, "GESER", 0, F500_16},
    {308, 430, 94, 38, "PETA", DK_TAB, F500_16},
    {408, 430, 94, 38, "MENU", DK_ESC, F500_16},
    {268, 476, 116, 120, "TEMBAK", DK_FIRE, F700_19},
    {392, 476, 112, 120, "AKSI", DK_USE, F700_19},
    {268, 604, 116, 60, "< Senjata", '[', F500_16},
    {392, 604, 112, 60, "Senjata >", ']', F500_16},
    {268, 672, 72, 64, "OK", DK_ENTER, F500_20},
    {348, 672, 72, 64, "Y", 'y', F500_20},
    {428, 672, 72, 64, "N", 'n', F500_20},
};

enum Phase { PH_LOADING = 0, PH_PLAY, PH_ENDED, PH_ERROR };
enum Own { O_NONE = 0, O_CLOSE, O_RESTART, O_AIM, O_PAD, O_BTN };
enum Src { SRC_PHYS = 1, SRC_PAD = 2, SRC_BTN = 4, SRC_AIM = 8, SRC_LATCH = 16, SRC_TAP = 32 };

struct DKey
{
    uint8_t mask;       /* Src bits that hold the key down */
    uint8_t sent;       /* Doom was told it is down */
    uint32_t until;     /* not released before this time ... */
    uint32_t tic0;      /* ... and not before the engine ran a game tic after the press */
};

int s_phase;
int s_own, s_own_btn;
uint32_t s_load_at;
PlatDoomInfo s_info;
char s_err[200];
int s_auto, s_run, s_strafe;
int s_pad_dx, s_pad_dy;
int s_aim_x0;
int s_pad_dir;
uint32_t s_pad_next;
int s_menu_prev;
int s_have_kbd;
uint32_t s_tics;
uint32_t s_fps_t;
int s_fps_n, s_fps;
DKey s_key[256];
uint8_t s_phys_dk[256];
int s_phys_cnt[256];
uint16_t s_xmap[GAME_W];
int s_xmap_ready;

Rect btn_rect(int i) { return rect_make(k_btn[i].x, k_btn[i].y, k_btn[i].w, k_btn[i].h); }
Rect game_rect() { return rect_make(GAME_X, GAME_Y, GAME_W, GAME_H); }
Rect head_rect() { return rect_make(0, 0, GUI_VIEW_W, 40); }
Rect close_rect() { return rect_make(440, 0, 72, 40); }
Rect pad_hit_rect() { return rect_make(PAD_X, PAD_Y, PAD_W, PAD_H); }
Rect pad_draw_rect() { return rect_make(PAD_CX - PAD_R - 4, PAD_CY - PAD_R - 4, 2 * PAD_R + 8, 2 * PAD_R + 8); }
Rect restart_rect() { return rect_make(156, 292, 200, 56); }
Rect ctrl_rect() { return rect_make(0, 424, GUI_VIEW_W, GUI_VIEW_H - 424); }

int lh_of(int font) { return ui_line_height(font, FF_ROBOTO); }

/* ---- keys: a Doom key is down while any source holds it; it is let go once it was down long enough for the engine to see it ---- */
void key_src(int dk, int src, int on, uint32_t now)
{
    if (dk <= 0 || dk > 255) return;
    DKey& k = s_key[dk];
    if (on)
    {
        k.mask = (uint8_t)(k.mask | src);
        if (!k.sent)
        {
            k.sent = 1;
            k.tic0 = s_tics;
            plat_doom_key(dk, 1);
        }
        k.until = now + MIN_HOLD_MS;
    }
    else
        k.mask = (uint8_t)(k.mask & ~src);
}

void key_tap(int dk, uint32_t now)
{
    key_src(dk, SRC_TAP, 1, now);
    key_src(dk, SRC_TAP, 0, now);
}

void keys_flush(uint32_t now)
{
    for (int dk = 1; dk < 256; ++dk)
    {
        DKey& k = s_key[dk];
        if (k.sent && !k.mask && (int32_t)(now - k.until) >= 0 && s_tics > k.tic0)
        {
            k.sent = 0;
            plat_doom_key(dk, 0);
        }
    }
}

/* every key up (the engine is told when it still runs) and every source forgotten */
void keys_release_all()
{
    for (int dk = 1; dk < 256; ++dk)
    {
        if (s_key[dk].sent) plat_doom_key(dk, 0);
        s_key[dk].mask = 0;
        s_key[dk].sent = 0;
        s_key[dk].until = 0;
        s_key[dk].tic0 = 0;
        s_phys_dk[dk] = 0;
        s_phys_cnt[dk] = 0;
    }
}

/* ---- a physical keyboard (Linux key codes, US layout) ---- */
int linux_to_doom(int code, int menu)
{
    static const char row_q[] = "qwertyuiop";
    static const char row_a[] = "asdfghjkl";
    static const char row_z[] = "zxcvbnm";
    if (code >= 2 && code <= 10) return '1' + (code - 2);
    if (code >= 16 && code <= 25) return row_q[code - 16];
    if (code >= 30 && code <= 38) return row_a[code - 30];
    if (code >= 44 && code <= 50) return row_z[code - 44];
    if (code >= 59 && code <= 68) return DK_F1 + (code - 59);
    switch (code)
    {
    case 1: return DK_ESC;
    case 11: return '0';
    case 12: return '-';
    case 13: return '=';
    case 14: return DK_BACKSPACE;
    case 15: return DK_TAB;
    case 26: return '[';
    case 27: return ']';
    case 28: case 96: return DK_ENTER;
    case 29: case 97: return DK_FIRE;
    case 39: return ';';
    case 40: return '\'';
    case 41: return '`';
    case 42: case 54: return DK_SHIFT;
    case 43: return '\\';
    case 51: return menu ? (int)',' : (int)DK_STRAFE_L;
    case 52: return menu ? (int)'.' : (int)DK_STRAFE_R;
    case 53: return '/';
    case 56: case 100: return DK_ALT;
    case 57: return menu ? (int)' ' : (int)DK_USE;
    case 87: return DK_F11;
    case 88: return DK_F12;
    case 103: return DK_UP;
    case 105: return DK_LEFT;
    case 106: return DK_RIGHT;
    case 108: return DK_DOWN;
    case 119: return DK_PAUSE;
    default: return 0;
    }
}

void phys_up(int code, uint32_t now)
{
    int dk = s_phys_dk[code];
    if (!dk) return;
    s_phys_dk[code] = 0;
    if (--s_phys_cnt[dk] <= 0)
    {
        s_phys_cnt[dk] = 0;
        key_src(dk, SRC_PHYS, 0, now);
    }
}

void phys_poll(uint32_t now)
{
    uint8_t held[32], pressed[32];
    for (int i = 0; i < 32; ++i) held[i] = pressed[i] = 0;
    if (!plat_keys_poll(held, pressed))
    {
        s_have_kbd = 0;
        return;
    }
    s_have_kbd = 1;
    int menu = s_info.menu_open;
    for (int code = 1; code < 256; ++code)
    {
        int bit = 1 << (code & 7), idx = code >> 3;
        int h = (held[idx] & bit) != 0, p = (pressed[idx] & bit) != 0;
        if (!h && !p && !s_phys_dk[code]) continue;
        if (s_phys_dk[code] && (!h || p)) phys_up(code, now);              /* let go (or let go and pressed again between two polls) */
        if (p || (h && !s_phys_dk[code]))
        {
            int dk = linux_to_doom(code, menu);
            if (dk)
            {
                s_phys_dk[code] = (uint8_t)dk;
                ++s_phys_cnt[dk];
                key_src(dk, SRC_PHYS, 1, now);
            }
            if (p && !h) phys_up(code, now);                                /* pressed and released within one poll */
        }
    }
}

/* a typed key (EV_KEY) as a short press; 0 when it means nothing to Doom */
int gui_key_to_doom(int key, int menu)
{
    switch (key)
    {
    case KEY_UP: return DK_UP;
    case KEY_DOWN: return DK_DOWN;
    case KEY_LEFT: return DK_LEFT;
    case KEY_RIGHT: return DK_RIGHT;
    case KEY_ENTER: return DK_ENTER;
    case KEY_ESC: return DK_ESC;
    case KEY_BACKSPACE: return DK_BACKSPACE;
    case KEY_TAB: return DK_TAB;
    case ' ': return menu ? (int)' ' : (int)DK_USE;
    case ',': return menu ? (int)',' : (int)DK_STRAFE_L;
    case '.': return menu ? (int)'.' : (int)DK_STRAFE_R;
    default: break;
    }
    if (key >= 'A' && key <= 'Z') return key - 'A' + 'a';
    if (key > ' ' && key < 127) return key;
    return 0;
}

/* ---- touch controls ---- */
int btn_at(int x, int y)
{
    for (int i = 0; i < B_COUNT; ++i)
        if (rect_contains(btn_rect(i), x, y)) return i;
    return -1;
}

int latch_on(int b) { return b == B_AUTO ? s_auto : b == B_RUN ? s_run : b == B_STRAFE ? s_strafe : 0; }

void invalidate_pad() { app_invalidate(pad_draw_rect()); }

void pad_set(int x, int y)
{
    int dx = clampi(x - PAD_CX, -PAD_R, PAD_R), dy = clampi(y - PAD_CY, -PAD_R, PAD_R);
    if (dx == s_pad_dx && dy == s_pad_dy) return;
    s_pad_dx = dx;
    s_pad_dy = dy;
    invalidate_pad();
}

void pad_clear()
{
    if (s_pad_dx || s_pad_dy)
    {
        s_pad_dx = s_pad_dy = 0;
        invalidate_pad();
    }
    s_pad_dir = 0;
}

/* the stick as walking keys */
void pad_walk(uint32_t now)
{
    int up = 0, down = 0, left = 0, right = 0, run = 0;
    if (s_own == O_PAD && !s_info.menu_open)
    {
        up = s_pad_dy < -PAD_DEAD;
        down = s_pad_dy > PAD_DEAD;
        left = s_pad_dx < -PAD_DEAD;
        right = s_pad_dx > PAD_DEAD;
        run = maxi(absi(s_pad_dx), absi(s_pad_dy)) >= PAD_RUN;
    }
    key_src(DK_UP, SRC_PAD, up, now);
    key_src(DK_DOWN, SRC_PAD, down, now);
    key_src(DK_LEFT, SRC_PAD, left && !s_strafe, now);
    key_src(DK_RIGHT, SRC_PAD, right && !s_strafe, now);
    key_src(DK_STRAFE_L, SRC_PAD, left && s_strafe, now);
    key_src(DK_STRAFE_R, SRC_PAD, right && s_strafe, now);
    key_src(DK_SHIFT, SRC_PAD, run, now);
}

/* the stick as the menu cursor: one press when it leaves the middle, then repeating */
void pad_menu(uint32_t now)
{
    int dir = 0;
    if (s_own == O_PAD && s_info.menu_open)
    {
        int ax = absi(s_pad_dx), ay = absi(s_pad_dy);
        if (maxi(ax, ay) > PAD_DEAD)
            dir = ay >= ax ? (s_pad_dy < 0 ? 1 : 2) : (s_pad_dx < 0 ? 3 : 4);
    }
    static const int k_dir_key[5] = {0, DK_UP, DK_DOWN, DK_LEFT, DK_RIGHT};
    if (dir != s_pad_dir)
    {
        s_pad_dir = dir;
        s_pad_next = now + 380;
        if (dir) key_tap(k_dir_key[dir], now);
    }
    else if (dir && (int32_t)(now - s_pad_next) >= 0)
    {
        s_pad_next = now + 140;
        key_tap(k_dir_key[dir], now);
    }
}

void aim_apply(uint32_t now, int x)
{
    int dx = x - s_aim_x0;
    key_src(DK_LEFT, SRC_AIM, s_own == O_AIM && dx < -AIM_DEAD, now);
    key_src(DK_RIGHT, SRC_AIM, s_own == O_AIM && dx > AIM_DEAD, now);
}

void latches_apply(uint32_t now)
{
    key_src(DK_FIRE, SRC_LATCH, s_auto, now);
    key_src(DK_SHIFT, SRC_LATCH, s_run, now);
}

void release_pointer(uint32_t now)
{
    int own = s_own, b = s_own_btn;
    s_own = O_NONE;
    s_own_btn = -1;
    switch (own)
    {
    case O_AIM:
        key_src(DK_FIRE, SRC_AIM, 0, now);
        key_src(DK_LEFT, SRC_AIM, 0, now);
        key_src(DK_RIGHT, SRC_AIM, 0, now);
        break;
    case O_PAD:
        pad_clear();
        pad_walk(now);
        break;
    case O_BTN:
        if (b >= 0 && k_btn[b].key) key_src(k_btn[b].key, SRC_BTN, 0, now);
        if (b >= 0) app_invalidate(btn_rect(b));
        break;
    case O_CLOSE:
        app_invalidate(close_rect());
        break;
    case O_RESTART:
        app_invalidate(restart_rect());
        break;
    default:
        break;
    }
}

/* ---- the game ---- */
void to_loading(uint32_t now)
{
    s_phase = PH_LOADING;
    s_load_at = now + LOAD_DELAY_MS;
    s_err[0] = 0;
    app_invalidate_all();
}

void finish_game()
{
    keys_release_all();
    pad_clear();
    s_own = O_NONE;
    s_own_btn = -1;
    s_auto = s_run = 0;
    ui_copy(s_err, (int)sizeof(s_err), s_info.message);
    s_phase = s_info.state == DOOM_ERROR ? PH_ERROR : PH_ENDED;
    plat_doom_stop();
    app_invalidate_all();
}

void start_game()
{
    keys_release_all();
    s_tics = 0;
    s_auto = s_run = 0;
    int rc = plat_doom_start();
    plat_doom_info(&s_info);
    uint8_t held[32], pressed[32];
    plat_keys_poll(held, pressed);          /* what was typed before the game started is not for it */
    if (rc == 0 && s_info.state == DOOM_RUNNING)
    {
        s_phase = PH_PLAY;
        s_menu_prev = 0;
        s_fps_t = plat_millis();
        s_fps_n = s_fps = 0;
    }
    else
    {
        ui_copy(s_err, (int)sizeof(s_err), s_info.message[0] ? s_info.message : "Doom could not start");
        s_phase = PH_ERROR;
        plat_doom_stop();
    }
    app_invalidate_all();
}

/* ---- painting ---- */
void fill_px(Surface& win, const Rect& clip, int x, int y, int w, int h, int r, Color c)
{
    Rect b = rect_make(x, y, w, h);
    if (rect_empty(rect_intersect(b, clip))) return;
    ui_fill(win, &clip, q6(x), q6(y), q6(w), q6(h), q6(r), c);
}

void text_in(Surface& win, const Rect& clip, int font, int x, int y, int w, int h, const char* s, Color c)
{
    int lh = lh_of(font);
    ui_text_center(win, &clip, font, FF_ROBOTO, q6(x), q6(w), q6(y) + (q6(h) - lh) / 2, lh, s, c, 0);
}

void draw_button(Surface& win, const Rect& clip, const Rect& r, const char* label, int font, Color bg, Color fg, int radius)
{
    if (rect_empty(rect_intersect(r, clip))) return;
    fill_px(win, clip, r.x, r.y, r.w, r.h, radius, bg);
    ui_border(win, &clip, q6(r.x), q6(r.y), q6(r.w), q6(r.h), q6(radius), q6(1), rgbp(255, 255, 255, 14));
    text_in(win, clip, font, r.x, r.y, r.w, r.h, label, fg);
}

void paint_header(Surface& win, const Rect& clip)
{
    Rect h = head_rect();
    if (rect_empty(rect_intersect(h, clip))) return;
    fill_px(win, clip, 0, 0, GUI_VIEW_W, 40, 0, C_HEAD);
    fill_px(win, clip, 0, 39, GUI_VIEW_W, 1, 0, rgbp(255, 255, 255, 10));
    int lh = lh_of(F700_19);
    ui_text(win, &clip, F700_19, FF_ROBOTO, q6(16), (q6(40) - lh) / 2, lh, "DOOM", C_RED, 0);
    char info[64];
    info[0] = 0;
    switch (s_phase)
    {
    case PH_LOADING: ui_append(info, (int)sizeof(info), "memuat..."); break;
    case PH_PLAY:
        ui_append(info, (int)sizeof(info), s_info.wad);
        ui_append(info, (int)sizeof(info), "   ");
        ui_append_int(info, (int)sizeof(info), s_fps, 1);
        ui_append(info, (int)sizeof(info), " fps");
        break;
    case PH_ENDED: ui_append(info, (int)sizeof(info), "selesai"); break;
    default: ui_append(info, (int)sizeof(info), "gagal"); break;
    }
    int lh2 = lh_of(F400_14);
    ui_text(win, &clip, F400_14, FF_ROBOTO, q6(92), (q6(40) - lh2) / 2, lh2, info, C_MUTED, 0);
    Rect cr = close_rect();
    if (s_own == O_CLOSE) fill_px(win, clip, cr.x + 8, 4, cr.w - 16, 32, 16, rgbp(255, 255, 255, 14));
    int lh24 = lh_of(F400_24);
    int xw = ui_text_width(F400_24, "X", 0);
    ui_text(win, &clip, F400_24, FF_ROBOTO, q6(cr.x + cr.w / 2) - xw / 2, (q6(40) - lh24) / 2, lh24, "X", C_TEXT, 0);
}

/* the picture: 320 x 200 palette indices scaled to 512 x 384 (x by 8 / 5, y by 48 / 25), nearest */
void paint_picture(Surface& win, const Rect& clip)
{
    Rect c = rect_intersect(clip, game_rect());
    if (rect_empty(c)) return;
    const uint8_t* fb = plat_doom_frame();
    const uint32_t* pal = plat_doom_palette();
    if (!fb || !pal)
    {
        fill_rect(win, c, 0xFF000000u, 0);
        return;
    }
    if (!s_xmap_ready)
    {
        for (int x = 0; x < GAME_W; ++x) s_xmap[x] = (uint16_t)(x * DOOM_FRAME_W / GAME_W);
        s_xmap_ready = 1;
    }
    int prev_sy = -1;
    const uint32_t* prev = 0;
    for (int y = c.y; y < c.y + c.h; ++y)
    {
        int sy = (y - GAME_Y) * DOOM_FRAME_H / GAME_H;
        uint32_t* dst = win.px + (long)y * win.stride + c.x;
        if (sy == prev_sy && prev)
        {
            for (int i = 0; i < c.w; ++i) dst[i] = prev[i];
        }
        else
        {
            const uint8_t* src = fb + sy * DOOM_FRAME_W;
            const uint16_t* xm = s_xmap + (c.x - GAME_X);
            for (int i = 0; i < c.w; ++i) dst[i] = pal[src[xm[i]]];
        }
        prev_sy = sy;
        prev = dst;
    }
}

void paint_overlay(Surface& win, const Rect& clip)
{
    Rect g = game_rect();
    if (rect_empty(rect_intersect(g, clip))) return;
    fill_rect(win, rect_intersect(g, clip), 0xFF050506u, 0);
    int lh36 = lh_of(F700_36), lh22 = lh_of(F700_22), lh15 = lh_of(F400_15), lh16 = lh_of(F400_16);
    if (s_phase == PH_LOADING)
    {
        ui_text_center(win, &clip, F700_36, FF_ROBOTO, 0, q6(512), q6(GAME_Y + 96), lh36, "DOOM", C_RED, 0);
        ui_text_center(win, &clip, F400_16, FF_ROBOTO, 0, q6(512), q6(GAME_Y + 150), lh16, "Memuat game...", C_TEXT, 0);
        static const char* const hint[4] = {"Stik kiri: jalan dan putar (jauh = lari).", "Sentuh layar game: tembak; geser: putar.",
                                            "AKSI membuka pintu. MENU: simpan, muat, keluar.", "AUTO menembak terus selagi jalan."};
        for (int i = 0; i < 4; ++i)
            ui_text_center(win, &clip, F400_15, FF_ROBOTO, 0, q6(512), q6(GAME_Y + 210 + i * 24), lh15, hint[i], C_MUTED, 0);
        return;
    }
    const char* title = s_phase == PH_ENDED ? "Game selesai" : "Doom tidak bisa jalan";
    ui_text_center(win, &clip, F700_22, FF_ROBOTO, 0, q6(512), q6(GAME_Y + 90), lh22, title, s_phase == PH_ENDED ? C_TEXT : C_RED, 0);
    if (s_phase == PH_ENDED)
        ui_text_center(win, &clip, F400_15, FF_ROBOTO, 0, q6(512), q6(GAME_Y + 140), lh15, "Doom ditutup lewat menunya.", C_MUTED, 0);
    else
        ui_text_wrap(win, &clip, F400_15, FF_ROBOTO, q6(36), q6(GAME_Y + 134), lh15, q6(440), s_err, C_MUTED, 5);
    Rect r = restart_rect();
    draw_button(win, clip, r, s_phase == PH_ENDED ? "Main lagi" : "Coba lagi", F500_20, s_own == O_RESTART ? C_BTN_ON : C_BTN, C_TEXT, 16);
}

void paint_pad(Surface& win, const Rect& clip)
{
    if (rect_empty(rect_intersect(pad_draw_rect(), clip))) return;
    ui_circle(win, &clip, q6(PAD_CX), q6(PAD_CY), q6(PAD_R), rgb(30, 33, 37));
    ui_circle(win, &clip, q6(PAD_CX), q6(PAD_CY), q6(PAD_R - 8), rgb(21, 23, 26));
    Color tick = rgbp(255, 255, 255, 30);
    fill_px(win, clip, PAD_CX - 3, PAD_CY - PAD_R + 14, 6, 14, 3, tick);
    fill_px(win, clip, PAD_CX - 3, PAD_CY + PAD_R - 28, 6, 14, 3, tick);
    fill_px(win, clip, PAD_CX - PAD_R + 14, PAD_CY - 3, 14, 6, 3, tick);
    fill_px(win, clip, PAD_CX + PAD_R - 28, PAD_CY - 3, 14, 6, 3, tick);
    int kx = clampi(s_pad_dx, -PAD_TRAVEL, PAD_TRAVEL), ky = clampi(s_pad_dy, -PAD_TRAVEL, PAD_TRAVEL);
    ui_circle(win, &clip, q6(PAD_CX + kx), q6(PAD_CY + ky), q6(PAD_KNOB), s_own == O_PAD ? C_ACC : rgb(72, 78, 86));
}

void paint_controls(Surface& win, const Rect& clip)
{
    Rect cr = ctrl_rect();
    if (rect_empty(rect_intersect(cr, clip))) return;
    fill_rect(win, rect_intersect(cr, clip), C_PANEL, 0);
    for (int i = 0; i < B_COUNT; ++i)
    {
        Rect r = btn_rect(i);
        if (rect_empty(rect_intersect(r, clip))) continue;
        int pressed = s_own == O_BTN && s_own_btn == i;
        if (i <= B_STRAFE)
        {
            int on = latch_on(i);
            draw_button(win, clip, r, k_btn[i].label, k_btn[i].font, on ? C_ACC : (pressed ? C_BTN_ON : C_BTN), on ? C_ON_ACC : C_TEXT, 12);
        }
        else if (i == B_FIRE)
            draw_button(win, clip, r, k_btn[i].label, k_btn[i].font, pressed ? C_FIRE_ON : C_FIRE, rgb(255, 255, 255), 24);
        else
            draw_button(win, clip, r, k_btn[i].label, k_btn[i].font, pressed ? C_BTN_ON : C_BTN, C_TEXT, i == B_USE ? 24 : 14);
    }
    paint_pad(win, clip);
}

void paint(Surface& win, const Rect& clip)
{
    fill_rect(win, clip, C_BG, 0);
    paint_header(win, clip);
    if (s_phase == PH_PLAY)
        paint_picture(win, clip);
    else
        paint_overlay(win, clip);
    paint_controls(win, clip);
}

/* ---- input ---- */
int pointer_down(const Event& e)
{
    uint32_t now = gui_now();
    release_pointer(now);
    if (rect_contains(close_rect(), e.x, e.y))
    {
        s_own = O_CLOSE;
        app_invalidate(close_rect());
        return 1;
    }
    if (s_phase != PH_PLAY)
    {
        if (s_phase != PH_LOADING && rect_contains(restart_rect(), e.x, e.y))
        {
            s_own = O_RESTART;
            app_invalidate(restart_rect());
        }
        return 1;
    }
    int b = btn_at(e.x, e.y);
    if (b >= 0)
    {
        s_own = O_BTN;
        s_own_btn = b;
        if (k_btn[b].key) key_src(k_btn[b].key, SRC_BTN, 1, now);
        app_invalidate(btn_rect(b));
        return 1;
    }
    if (rect_contains(pad_hit_rect(), e.x, e.y))
    {
        s_own = O_PAD;
        pad_set(e.x, e.y);
        invalidate_pad();
        return 1;
    }
    if (rect_contains(game_rect(), e.x, e.y))
    {
        s_own = O_AIM;
        s_aim_x0 = e.x;
        if (!s_info.menu_open) key_src(DK_FIRE, SRC_AIM, 1, now);
        return 1;
    }
    return 1;
}

int pointer_move(const Event& e)
{
    uint32_t now = gui_now();
    if (s_own == O_PAD) pad_set(e.x, e.y);
    else if (s_own == O_AIM && !s_info.menu_open) aim_apply(now, e.x);
    return 1;
}

int pointer_up(const Event& e)
{
    uint32_t now = gui_now();
    int own = s_own, b = s_own_btn;
    if (own == O_BTN && b >= 0 && b <= B_STRAFE && rect_contains(btn_rect(b), e.x, e.y))
    {
        if (b == B_AUTO) s_auto = !s_auto;
        else if (b == B_RUN) s_run = !s_run;
        else s_strafe = !s_strafe;
    }
    release_pointer(now);
    if (own == O_CLOSE && rect_contains(close_rect(), e.x, e.y)) app_request_close();
    if (own == O_RESTART && rect_contains(restart_rect(), e.x, e.y)) to_loading(now);
    return 1;
}

int event(const Event& e)
{
    switch (e.type)
    {
    case EV_POINTER_DOWN: return pointer_down(e);
    case EV_POINTER_MOVE: return pointer_move(e);
    case EV_POINTER_UP: return pointer_up(e);
    case EV_POINTER_CANCEL:
        release_pointer(gui_now());
        return 1;
    case EV_KEY:
    {
        if (s_phase != PH_PLAY)
        {
            if ((s_phase == PH_ENDED || s_phase == PH_ERROR) && e.key == KEY_ENTER)
            {
                to_loading(gui_now());
                return 1;
            }
            return 0;                                   /* Esc closes the window */
        }
        if (s_have_kbd) return 1;                       /* the keyboard is read as key state (phys_poll); its typed keys are the same keys */
        int dk = gui_key_to_doom(e.key, s_info.menu_open);
        if (dk) key_tap(dk, gui_now());
        return 1;
    }
    default:
        return 0;
    }
}

void open()
{
    s_own = O_NONE;
    s_own_btn = -1;
    s_pad_dx = s_pad_dy = 0;
    s_pad_dir = 0;
    s_have_kbd = 0;
    for (int dk = 0; dk < 256; ++dk)
    {
        s_key[dk].mask = 0;
        s_key[dk].sent = 0;
        s_phys_dk[dk] = 0;
        s_phys_cnt[dk] = 0;
    }
    plat_doom_info(&s_info);
    if (s_info.state == DOOM_RUNNING)
    {
        s_phase = PH_PLAY;                              /* back to a game that was left running: carry on where it was */
        s_tics = s_info.tics;
        s_menu_prev = s_info.menu_open;
        plat_doom_resync();
        s_fps_t = plat_millis();
        s_fps_n = 0;
    }
    else
    {
        s_phase = PH_LOADING;
        s_load_at = plat_millis() + LOAD_DELAY_MS;
        s_err[0] = 0;
    }
}

void close_app()
{
    if (s_phase == PH_PLAY) keys_release_all();
    s_own = O_NONE;
    s_own_btn = -1;
    s_pad_dx = s_pad_dy = 0;
    s_pad_dir = 0;
}

int tick(uint32_t now)
{
    if (s_phase == PH_LOADING)
    {
        if (!launcher_app_open())
        {
            s_load_at = now + LOAD_DELAY_MS;            /* the window is on its way out: no engine for it */
            return 0;
        }
        if ((int32_t)(now - s_load_at) >= 0) start_game();
        return 1;
    }
    if (s_phase != PH_PLAY) return 0;
    phys_poll(now);
    latches_apply(now);
    if (s_info.menu_open != s_menu_prev)
    {
        s_menu_prev = s_info.menu_open;
        s_pad_dir = 0;
    }
    pad_walk(now);
    pad_menu(now);
    int changed = plat_doom_step();
    plat_doom_info(&s_info);
    s_tics = s_info.tics;
    if (s_info.state != DOOM_RUNNING)
    {
        finish_game();
        return 1;
    }
    keys_flush(now);
    if (changed)
    {
        ++s_fps_n;
        app_invalidate(game_rect());
    }
    if ((int32_t)(now - s_fps_t) >= 1000)
    {
        int fps = (int)((uint64_t)s_fps_n * 1000 / (uint32_t)(now - s_fps_t));
        s_fps_n = 0;
        s_fps_t = now;
        if (fps != s_fps)
        {
            s_fps = fps;
            app_invalidate(head_rect());
        }
    }
    return 1;
}
}   // namespace

/* the GUI leaves (back to the text console): the game that was left running goes away with it */
void doom_app_shutdown()
{
    plat_doom_stop();
    s_phase = PH_LOADING;
}

const App app_doom = {"Doom", open, close_app, paint, event, tick};

}   // namespace gui
