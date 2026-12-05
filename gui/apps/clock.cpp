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
 * Clock app (reference: app/clock). Four pages under a title and a bottom navigation: Jam (analog dial with hour / minute / second
 * hand, big digital time with a white to blue gradient, Indonesian date), Alarm (list with switches, add button, "Tambah alarm"
 * dialog), Timer (progress ring with a glow, 1 / 5 / 10 / 15 minute chips, Reset and Mulai / Jeda) and Stopwatch (mm:ss.cc, Putaran
 * laps). Timers keep running while the window is closed, exactly like the page whose intervals are never stopped.
 *
 * Like the page: the alarm list re-renders (and replays its staggered fade-in) on every toggle, the alarms never ring, the second
 * hand jumps with a small overshoot, the dialog sits in the top left corner of the screen (the page resets the dialog margin) and
 * keeps its values between uses. Differences: the page transitions and the big clock float-in do not scale (the page scales by
 * .99 / .95), the time field is a 24 hour field without the browser's picker button, and there are at most 20 alarms and 64 laps.
 */

namespace gui {

namespace
{
#define CSS(v) GUI_L6(v)
#define CSS100(v) ((int)(((long long)(v) * 2048 + 2250) / 4500))      /* css px * 100 -> Q6 viewport px */
#define VWQ (512 * 64)
#define VHQ (768 * 64)

const Color C_BG = 0xFF101314u;
const Color C_CARD = 0xFF1E2023u;
const Color C_CARD2 = 0xFF222527u;
const Color C_FOCUS = 0xFF2A2E33u;
const Color C_ACC = 0xFFA8C7FAu;
const Color C_ON_ACC = 0xFF062E6Fu;
const Color C_TEXT = 0xFFE3E3E3u;
const Color C_MUTED = 0xFF8A918Fu;
const Color C_CHIP = 0xFFC4C7C5u;
const Color C_WHITE = 0xFFFFFFFFu;
const Color C_SEC = 0xFFFF8A80u;
const Color C_SEG = 0xFF083DA8u;
const Color C_PLACEHOLDER = 0xFF757575u;

constexpr int LH(int px) { return ((px * 60800 + 32768) >> 16) + ((px * 16000 + 32768) >> 16); }

constexpr int MAX_ALARMS = 20;
constexpr int MAX_LAPS = 64;
constexpr int LBL_MAX = 40;

enum Ctl
{
    C_NONE = 0,
    C_NAV0 = 1,         /* 1..4 */
    C_CH0 = 5,          /* 5..8 */
    C_TRESET = 9,
    C_TSTART = 10,
    C_SLAP = 11,
    C_SSTART = 12,
    C_FAB = 13,
    C_D_HH = 14,
    C_D_MM = 15,
    C_D_LABEL = 16,
    C_D_CANCEL = 17,
    C_D_SAVE = 18,
    C_SCROLL = 19,
    C_SW0 = 32,         /* + alarm index */
    C_ITEM0 = 64        /* + alarm index */
};

enum Pulse
{
    P_CH0 = 0,
    P_TRESET = 4,
    P_TSTART = 5,
    P_SLAP = 6,
    P_SSTART = 7,
    P_FAB = 8,
    P_DCANCEL = 9,
    P_DSAVE = 10,
    P_ITEM0 = 11,
    P_COUNT = P_ITEM0 + MAX_ALARMS
};

const char* const k_title[4] = {"Jam", "Alarm", "Timer", "Stopwatch"};
const int k_nav_icon[4] = {I_CLOCK_OUTLINE_24, I_ALARM_24, I_TIMER_OUTLINE_24, I_SPEEDOMETER_24};
const char* const k_chip_txt[4] = {"1 mnt", "5 mnt", "10 mnt", "15 mnt"};
const int k_chip_sec[4] = {60, 300, 600, 900};
const char* const k_weekday[7] = {"Minggu", "Senin", "Selasa", "Rabu", "Kamis", "Jumat", "Sabtu"};
const char* const k_month[12] = {"Januari", "Februari", "Maret",   "April",   "Mei",      "Juni",
                                 "Juli",    "Agustus",  "September", "Oktober", "November", "Desember"};

struct Lap
{
    int n;
    char t[16];
    uint32_t born;
};

/* ---- state (survives closing the window) ---- */
int s_inited;
Lap s_lap[MAX_LAPS];
int s_nlap;
int s_lap_next = 1;

int s_page;
Tween s_pg[4];               /* -65536 (left, hidden) .. 0 (active) .. 65536 (right, hidden) */
Tween s_nav[4];              /* Q16 how active a nav button is */
Tween s_bar;                 /* Q16 width of the indicator bar of the active button */
Tween s_title;               /* Q16 opacity of the title */
int s_title_idx;
int s_title_pending = -1;
uint32_t s_title_swap_at;
uint32_t s_open_t;           /* start of the css animations that restart whenever the window is shown */
uint32_t s_alarm_t0;

PlatTime s_t;
int s_tv;
int s_t_key, s_d_key;
uint32_t s_t_poll;
Tween s_sec;                 /* angle of the second hand, 1/10 degree * 16 */
char s_time_str[12];
char s_date_str[40];

int s_t_total = 300, s_t_sec = 300, s_t_run;
int s_t_fire;                /* the timer reached zero and nobody was told yet */
int s_win_open;              /* the Clock window is shown (it steps the timer itself then) */
uint32_t s_t_next;
Tween s_ring;                /* Q16 fraction of the ring that is lit */
uint32_t s_ring_inv;

uint32_t s_sw_ms;
int s_sw_run;
uint32_t s_sw_last, s_sw_upd;
char s_sw_disp[16];

int s_dlg;
uint32_t s_dlg_t;
int s_dlg_h = 7, s_dlg_m = 0;
int s_dlg_focus;             /* 0 hours, 1 minutes, 2 label */
int s_dlg_typed;             /* one digit typed into the focused segment */
TextField s_dlg_label;
int s_caret_on;
uint32_t s_caret_t;
Surface s_lo;                /* blurred and dimmed backdrop of the dialog (quarter size) */
int s_lo_valid;
int s_lo_tried;

Surface s_glow;              /* blurred timer ring (the css drop-shadow) */
int s_glow_key = -1;

Tween s_pt[P_COUNT];
Scroller s_sc[4];
int s_press, s_press_in, s_scroll_on;

/* group opacity / offset used while a page is painted (page transitions, staggered rows) */
int g_a = 255;
int g_dx, g_dy;

/* ---- helpers --------------------------------------------------------------------------------------------------------- */
void tv_set(Tween* t, int v)
{
    t->active = 0;
    t->from = t->to = v;
    t->t0 = 0;
    t->delay = 0;
    t->dur = 1;
    t->ease = EASE_LINEAR;
}

Color A(Color c) { return g_a >= 255 ? c : color_scale(c, (uint32_t)(g_a < 0 ? 0 : g_a)); }

int hitr(int x, int y, int w, int h, int X, int Y) { return X >= x && X < x + w && Y >= y && Y < y + h; }

void inv_q6(int x, int y, int w, int h) { app_invalidate(ui_rect_q6(x - 64, y - 64, w + 128, h + 128)); }
void inv_pages() { app_invalidate(ui_rect_q6(0, CSS(62), VWQ, CSS(932))); }
void inv_nav() { app_invalidate(ui_rect_q6(0, CSS(990), VWQ, CSS(90))); }
void inv_head() { app_invalidate(ui_rect_q6(0, 0, VWQ, CSS(62))); }

void box(Surface& s, const Rect& c, int x, int y, int w, int h, int r, Color col)
{
    ui_fill(s, &c, x + g_dx, y + g_dy, w, h, r, A(col));
}

/* 1 device pixel line whose lower edge is at y (css border-bottom / border-top: 1px) */
void hline(Surface& s, const Rect& c, int x, int y, int w, Color col)
{
    int y1 = q6_round(y + g_dy);
    int x0 = q6_round(x + g_dx), x1 = q6_round(x + w + g_dx);
    Rect r = rect_intersect(rect_make(x0, y1 - 1, x1 - x0, 1), c);
    if (!rect_empty(r)) fill_rect(s, r, A(col), 0);
}

int page_visible(int p, uint32_t now) { return absi(tween_value(&s_pg[p], now)) < Q16_ONE; }

void fmt_pair(char* d, int cap, int a, int b, const char* sep)
{
    d[0] = 0;
    ui_append_int(d, cap, a, 2);
    ui_append(d, cap, sep);
    ui_append_int(d, cap, b, 2);
}

void fmt_sw(char* d, uint32_t ms)
{
    int m = (int)(ms / 60000u), sc = (int)((ms / 1000u) % 60u), cs = (int)((ms % 1000u) / 10u);
    d[0] = 0;
    ui_append_int(d, 16, m, 2);
    ui_append(d, 16, ":");
    ui_append_int(d, 16, sc, 2);
    ui_append(d, 16, ".");
    ui_append_int(d, 16, cs, 2);
}

void fmt_timer(char* d, int sec)
{
    fmt_pair(d, 12, sec / 60, sec % 60, ":");
}

void layout_scroll()
{
    int a = 104 * g_prefs.nalarm - 912;
    int l = 329 + 48 * s_nlap - 994;
    scroller_set_max(&s_sc[1], a > 0 ? CSS(a) : 0);
    scroller_set_max(&s_sc[3], l > 0 ? CSS(l) : 0);
}

void init_state()
{
    s_inited = 1;
    s_nlap = 0;
    s_lap_next = 1;
    s_t_total = s_t_sec = 300;
    s_t_run = 0;
    s_sw_ms = 0;
    s_sw_run = 0;
    fmt_sw(s_sw_disp, 0);
    s_dlg_h = 7;
    s_dlg_m = 0;
    tf_init(&s_dlg_label, LBL_MAX);
    for (int i = 0; i < 4; ++i) scroller_init(&s_sc[i]);
    for (int i = 0; i < P_COUNT; ++i) tv_set(&s_pt[i], 0);
    tv_set(&s_ring, Q16_ONE);
    s_page = 0;
}

/* ---- clock ----------------------------------------------------------------------------------------------------------- */
/* reads the time; returns 1 when the shown time or date changed */
int poll_time(uint32_t now, int snap)
{
    if (!snap && s_tv && (int32_t)(now - s_t_poll) < 50) return 0;
    s_t_poll = now;
    PlatTime t;
    plat_time(&t);
    int key = (t.hour * 60 + t.minute) * 60 + t.second;
    int dkey = (t.year * 13 + t.month) * 32 + t.day;
    if (!snap && s_tv && key == s_t_key && dkey == s_d_key) return 0;
    int first = !s_tv || dkey != s_d_key;
    s_t = t;
    s_tv = 1;
    s_t_key = key;
    s_d_key = dkey;
    s_time_str[0] = 0;
    ui_append_int(s_time_str, (int)sizeof(s_time_str), t.hour, 2);
    ui_append(s_time_str, (int)sizeof(s_time_str), ":");
    ui_append_int(s_time_str, (int)sizeof(s_time_str), t.minute, 2);
    ui_append(s_time_str, (int)sizeof(s_time_str), ":");
    ui_append_int(s_time_str, (int)sizeof(s_time_str), t.second, 2);
    if (first || snap)
    {
        s_date_str[0] = 0;
        ui_append(s_date_str, (int)sizeof(s_date_str), k_weekday[clampi(t.weekday, 0, 6)]);
        ui_append(s_date_str, (int)sizeof(s_date_str), ", ");
        ui_append_int(s_date_str, (int)sizeof(s_date_str), t.day, 0);
        ui_append(s_date_str, (int)sizeof(s_date_str), " ");
        ui_append(s_date_str, (int)sizeof(s_date_str), k_month[clampi(t.month - 1, 0, 11)]);
    }
    int target = t.second * 960;
    if (snap)
        tv_set(&s_sec, target);
    else
        tween_start(&s_sec, now, tween_value(&s_sec, now), target, 200, 0, EASE_BACK);
    return 1;
}

/* ---- timer / stopwatch / alarms ---------------------------------------------------------------------------------------- */
void ring_to(uint32_t now)
{
    int total = s_t_total > 0 ? s_t_total : 1;
    int target = (int)(((long long)s_t_sec * Q16_ONE) / total);
    tween_start(&s_ring, now, tween_value(&s_ring, now), clampi(target, 0, Q16_ONE), 1000, 0, EASE_LINEAR);
}

int timer_step(uint32_t now)
{
    if (!s_t_run) return 0;
    int moved = 0, stopped = 0;
    while (s_t_run && (int32_t)(now - s_t_next) >= 0)
    {
        if (s_t_sec > 0)
        {
            --s_t_sec;
            moved = 1;
            if (s_t_sec == 0) s_t_fire = 1;
        }
        else
        {
            s_t_run = 0;
            stopped = 1;
        }
        s_t_next += 1000;
    }
    if (moved) ring_to(now);
    return moved || stopped;
}

int sw_step(uint32_t now)
{
    if (!s_sw_run) return 0;
    if ((int32_t)(now - s_sw_upd) < 33) return 0;
    s_sw_ms += now - s_sw_last;
    s_sw_last = now;
    s_sw_upd = now;
    fmt_sw(s_sw_disp, s_sw_ms);
    return 1;
}

void add_lap(uint32_t now)
{
    if (!s_sw_run) return;
    if (s_nlap >= MAX_LAPS)
    {
        for (int i = 1; i < MAX_LAPS; ++i) s_lap[i - 1] = s_lap[i];
        s_nlap = MAX_LAPS - 1;
    }
    Lap& l = s_lap[s_nlap++];
    l.n = s_lap_next++;
    ui_copy(l.t, (int)sizeof(l.t), s_sw_disp);
    l.born = now;
    layout_scroll();
}

/* ---- navigation -------------------------------------------------------------------------------------------------------- */
void nav_to(int k, uint32_t now)
{
    if (k == s_page || k < 0 || k > 3) return;
    int old = s_page;
    tween_start(&s_pg[old], now, tween_value(&s_pg[old], now), -Q16_ONE, 380, 0, EASE_OUT);
    tween_start(&s_pg[k], now, tween_value(&s_pg[k], now), 0, 380, 50, EASE_OUT);
    s_page = k;
    tween_start(&s_nav[old], now, tween_value(&s_nav[old], now), 0, 250, 0, EASE_CSS_EASE);
    tween_start(&s_nav[k], now, tween_value(&s_nav[k], now), Q16_ONE, 250, 0, EASE_CSS_EASE);
    tween_start(&s_bar, now, 0, Q16_ONE, 300, 0, EASE_CSS_EASE);
    tween_start(&s_title, now, tween_value(&s_title, now), 0, 300, 0, EASE_CSS_EASE);
    s_title_pending = k;
    s_title_swap_at = now + 150;
    for (int i = 0; i < 4; ++i) s_sc[i].dragging = 0;
}

/* ---- geometry ---------------------------------------------------------------------------------------------------------- */
void chip_geo(int i, int* x, int* w)
{
    int ws[4], tot = 0;
    for (int k = 0; k < 4; ++k)
    {
        ws[k] = ui_text_width(F400_13, k_chip_txt[k], 0) + CSS(38);
        tot += ws[k];
    }
    tot += 3 * CSS(10);
    int x0 = VWQ / 2 - tot / 2;
    for (int k = 0; k < i; ++k) x0 += ws[k] + CSS(10);
    *x = x0;
    *w = ws[i];
}

void dlg_chip_geo(int* bx, int* bw, int* sx, int* sw)
{
    *sw = ui_text_width(F400_13, "Simpan", 0) + CSS(36);
    *sx = CSS(332) - *sw;
    *bw = ui_text_width(F400_13, "Batal", 0) + CSS(38);
    *bx = *sx - CSS(10) - *bw;
}

int hit_dialog(int X, int Y)
{
    int bx, bw, sx, sw;
    dlg_chip_geo(&bx, &bw, &sx, &sw);
    int cy = CSS100(24180), ch = CSS(37);
    if (hitr(sx, cy, sw, ch, X, Y)) return C_D_SAVE;
    if (hitr(bx, cy, bw, ch, X, Y)) return C_D_CANCEL;
    if (hitr(CSS(28), CSS(68), CSS(304), CSS100(7780), X, Y)) return X < CSS(180) ? C_D_HH : C_D_MM;
    if (hitr(CSS(28), CSS100(16580), CSS(304), CSS(52), X, Y)) return C_D_LABEL;
    return C_NONE;
}

int hit_control(int px, int py)
{
    int X = px * 64 + 32, Y = py * 64 + 32;
    if (s_dlg) return hit_dialog(X, Y);
    if (Y >= CSS(1003) && Y < CSS(1062))
    {
        int k = X / CSS(180);
        return C_NAV0 + clampi(k, 0, 3);
    }
    if (Y < CSS(62) || Y >= CSS(994)) return C_NONE;
    const int D = CSS(92);
    switch (s_page)
    {
    case 1:
    {
        int sp = s_sc[1].pos;
        if (hitr(CSS(634), CSS(832) - sp, CSS(66), CSS(66), X, Y)) return C_FAB;
        if (X >= CSS(20) && X < CSS(700))
            for (int i = 0; i < g_prefs.nalarm; ++i)
            {
                int top = CSS(72 + 104 * i) - sp;
                if (Y >= top && Y < top + CSS(104))
                {
                    if (hitr(CSS(640), top + CSS100(3450), CSS(54), CSS(34), X, Y)) return C_SW0 + i;
                    return C_ITEM0 + i;
                }
            }
        return C_SCROLL;
    }
    case 2:
    {
        for (int k = 0; k < 4; ++k)
        {
            int x, w;
            chip_geo(k, &x, &w);
            if (hitr(x, CSS(392), w, CSS(37), X, Y)) return C_CH0 + k;
        }
        if (hitr(CSS(259), CSS(451), D, D, X, Y)) return C_TRESET;
        if (hitr(CSS(369), CSS(451), D, D, X, Y)) return C_TSTART;
        return C_NONE;
    }
    case 3:
    {
        if (hitr(CSS(259), CSS(203), D, D, X, Y)) return C_SLAP;
        if (hitr(CSS(369), CSS(203), D, D, X, Y)) return C_SSTART;
        return C_SCROLL;
    }
    default:
        return C_NONE;
    }
}

int pulse_of(int id)
{
    if (id >= C_CH0 && id < C_CH0 + 4) return P_CH0 + (id - C_CH0);
    if (id >= C_ITEM0 && id < C_ITEM0 + MAX_ALARMS) return P_ITEM0 + (id - C_ITEM0);
    if (id >= C_SW0 && id < C_SW0 + MAX_ALARMS) return P_ITEM0 + (id - C_SW0);     /* :active reaches the ancestors too */
    switch (id)
    {
    case C_TRESET: return P_TRESET;
    case C_TSTART: return P_TSTART;
    case C_SLAP: return P_SLAP;
    case C_SSTART: return P_SSTART;
    case C_FAB: return P_FAB;
    case C_D_CANCEL: return P_DCANCEL;
    case C_D_SAVE: return P_DSAVE;
    default: return -1;
    }
}

void pulse(int id, int on, uint32_t now)
{
    int i = pulse_of(id);
    if (i < 0) return;
    int fab = i == P_FAB;
    tween_start(&s_pt[i], now, tween_value(&s_pt[i], now), on ? Q16_ONE : 0, fab ? 250 : 200, 0, fab ? EASE_BACK : EASE_CSS_EASE);
}

/* ---- drawing: clock page ----------------------------------------------------------------------------------------------- */
void hand(Surface& s, const Rect& c, int cx, int cy, int turns, int len, int w, Color col)
{
    int t = turns & 65535;
    long long dx = sin_q16(t), dy = -(long long)cos_q16(t);
    long long r = w / 2;
    int x0 = cx + (int)((r * dx) >> 16), y0 = cy + (int)((r * dy) >> 16);
    int x1 = cx + (int)(((long long)(len - r) * dx) >> 16), y1 = cy + (int)(((long long)(len - r) * dy) >> 16);
    fill_capsule(s, x0, y0, x1, y1, w, col, &c);
}

void paint_dial(Surface& s, const Rect& c, uint32_t now)
{
    int x = CSS(270) + g_dx, y = CSS(102) + g_dy, d = CSS(180);
    Rect ext = ui_rect_q6(x - CSS(60), y - CSS(50), d + CSS(120), d + CSS(120));
    if (rect_empty(rect_intersect(ext, c))) return;
    ui_shadow(s, &c, x, y, d, d, d / 2, 0, CSS(10), CSS(40), A(rgbp(0, 0, 0, 50)));
    Rect r = rect_intersect(ui_rect_q6(x, y, d, d), c);
    if (!rect_empty(r))
    {
        const int bw = 64;
        RRect outer = rrect_make(x, y, d, d, d / 2, d / 2);
        RRect inner = rrect_make(x + bw, y + bw, d - 2 * bw, d - 2 * bw, d / 2 - bw, d / 2 - bw);
        int gx = x + (int)(((long long)d * 30) / 100), gy = y + (int)(((long long)d * 30) / 100);
        long long gr = CSS100(17620);
        for (int py = r.y; py < r.y + r.h; ++py)
            for (int px = r.x; px < r.x + r.w; ++px)
            {
                int co = rrect_coverage(outer, px, py);
                if (co <= 0) continue;
                int ci = rrect_coverage(inner, px, py);
                long long ddx = (long long)px * 64 + 32 - gx, ddy = (long long)py * 64 + 32 - gy;
                uint32_t dist = isqrt64((uint64_t)(ddx * ddx + ddy * ddy));
                int t256 = clampi((int)(((long long)dist * 256) / gr), 0, 256);
                uint32_t col = color_mix(0xFF222527u, 0xFF101314u, t256);
                if (ci < 64) col = color_mix(C_CARD, col, ci * 4);
                uint32_t a = (uint32_t)(co * 255 / 64);
                a = a * (uint32_t)(g_a < 0 ? 0 : g_a) / 255;
                uint32_t* dst = &s.px[(long long)py * s.stride + px];
                *dst = blend_over(*dst, color_scale(col, a));
            }
    }
    int cx = CSS(360) + g_dx, cy = CSS(192) + g_dy;
    int sec16 = tween_value(&s_sec, now);
    int hd = (s_t.hour % 12) * 300 + s_t.minute * 5;                 /* 1/10 degree */
    int md = s_t.minute * 60 + s_t.second;
    hand(s, c, cx, cy, (int)(((long long)hd * 65536) / 3600), CSS(45), CSS(4), A(C_TEXT));
    hand(s, c, cx, cy, (int)(((long long)md * 65536) / 3600), CSS(65), CSS(3), A(C_ACC));
    hand(s, c, cx, cy, (int)(((long long)sec16 * 65536) / (3600 * 16)), CSS(75), CSS(2), A(C_SEC));
    ui_circle(s, &c, cx, cy, CSS(5), A(C_ACC));
}

/* text with a vertical gradient fill (css background-clip: text), painted row by row */
void grad_text_center(Surface& s, const Rect& c, int font, int box_x, int box_w, int top, int lh, const char* str, int ls, Color c0, Color c1,
                      int gtop, int gh)
{
    int w = ui_text_width(font, str, ls);
    int x = box_x + (box_w - w) / 2;
    Rect r = rect_intersect(c, ui_rect_q6(box_x, top, box_w, lh));
    for (int y = r.y; y < r.y + r.h; ++y)
    {
        int yc = y * 64 + 32;
        int t = clampi((int)(((long long)(yc - gtop) * 256) / gh), 0, 256);
        Rect row = rect_make(r.x, y, r.w, 1);
        ui_text(s, &row, font, FF_ROBOTO, x, top, lh, str, A(color_mix(c0, c1, t)), ls);
    }
}

void paint_clock_page(Surface& s, const Rect& c, uint32_t now)
{
    paint_dial(s, c, now);
    int el = (int)(now - s_open_t);
    int e = el >= 700 ? Q16_ONE : (el <= 0 ? 0 : ease_apply(EASE_OUT, (int)(((long long)el * Q16_ONE) / 700)));
    int sa = g_a, sdy = g_dy;
    g_a = (int)(((long long)g_a * e) >> 16);
    g_dy += (int)(((long long)CSS(30) * (Q16_ONE - e)) >> 16);
    if (g_a > 0)
    {
        grad_text_center(s, c, F300_76, CSS(20) + g_dx, CSS(680), CSS(330) + g_dy, CSS(LH(76)), s_time_str, -CSS(3), C_WHITE, C_ACC,
                         CSS(330) + g_dy, CSS(90));
        ui_text_center(s, &c, F400_15, FF_ROBOTO, CSS(20) + g_dx, CSS(680), CSS(430) + g_dy, CSS(LH(15)), s_date_str, A(C_MUTED), CSS100(50));
    }
    g_a = sa;
    g_dy = sdy;
}

/* ---- drawing: alarm page ----------------------------------------------------------------------------------------------- */
void paint_switch(Surface& s, const Rect& c, int x, int y, int on)
{
    int w = CSS(54), h = CSS(34);
    if (on) ui_shadow(s, &c, x + g_dx, y + g_dy, w, h, h / 2, 0, 0, CSS(20), A(rgbp(168, 199, 250, 35)));
    box(s, c, x, y, w, h, h / 2, on ? C_ACC : C_CARD2);
    if (!on) ui_border(s, &c, x + g_dx, y + g_dy, w, h, h / 2, 64, A(C_CARD));
    if (on)
    {
        int kc_x = x + CSS(27) + CSS(11), kc_y = y + CSS(7) + CSS(11);
        ui_circle(s, &c, kc_x + g_dx, kc_y + g_dy, CSS100(1210), A(C_ON_ACC));
    }
    else
        ui_circle(s, &c, x + CSS(7) + CSS(11) + g_dx, y + CSS(7) + CSS(11) + g_dy, CSS(11), A(C_WHITE));
}

void paint_alarm_page(Surface& s, const Rect& c, uint32_t now)
{
    int sp = s_sc[1].pos;
    for (int i = 0; i < g_prefs.nalarm; ++i)
    {
        int top = CSS(72 + 104 * i) - sp;
        if (top >= CSS(994) || top + CSS(104) <= CSS(62)) continue;
        int el = (int)(now - s_alarm_t0) - 80 * i;
        int e = el >= 450 ? Q16_ONE : (el <= 0 ? 0 : ease_apply(EASE_CSS_EASE, (int)(((long long)el * Q16_ONE) / 450)));
        if (e <= 0) continue;
        int sa = g_a, sdx = g_dx;
        g_a = (int)(((long long)g_a * e) >> 16);
        g_dx -= (int)(((long long)CSS(20) * (Q16_ONE - e)) >> 16);
        int pv = tween_value(&s_pt[P_ITEM0 + i], now);
        if (pv > 0) box(s, c, CSS(20), top, CSS(680), CSS(104), CSS(16), color_scale(C_CARD, (uint32_t)clampi(pv >> 8, 0, 255)));
        const AlarmRec& a = g_prefs.alarm[i];
        char tb[8];
        fmt_pair(tb, (int)sizeof(tb), a.h, a.m, ":");
        ui_text(s, &c, F300_38, FF_ROBOTO, CSS(26) + g_dx, top + CSS(20) + g_dy, CSS(LH(38)), tb, A(C_WHITE), 0);
        ui_text(s, &c, F400_13, FF_ROBOTO, CSS(26) + g_dx, top + CSS(68) + g_dy, CSS(LH(13)), a.label, A(C_MUTED), 0);
        paint_switch(s, c, CSS(640), top + CSS100(3450), a.on);
        hline(s, c, CSS(20), top + CSS(104), CSS(680), C_CARD);
        g_a = sa;
        g_dx = sdx;
    }
    /* add button, fixed to the page */
    int pv = tween_value(&s_pt[P_FAB], now);
    int sc = Q16_ONE - pv / 10;
    int w = (int)(((long long)CSS(66) * sc) >> 16);
    int cx = CSS(667), cy = CSS(865) - sp;
    if (cy + CSS(33) + CSS(60) > CSS(62) && cy - CSS(33) - CSS(40) < CSS(994))
    {
        int rr = (int)(((long long)CSS(22) * sc) >> 16);
        ui_shadow(s, &c, cx - w / 2 + g_dx, cy - w / 2 + g_dy, w, w, rr, 0, CSS(8), CSS(28), A(rgbp(168, 199, 250, 35)));
        box(s, c, cx - w / 2, cy - w / 2, w, w, rr, C_ACC);
        ui_icon_center(s, &c, I_PLUS_32, cx + g_dx, cy + g_dy, A(C_ON_ACC));
    }
}

/* ---- drawing: buttons ------------------------------------------------------------------------------------------------- */
void paint_chip(Surface& s, const Rect& c, int x, int y, int w, const char* label, int pv, int solid)
{
    int h = CSS(37);
    int sc = Q16_ONE - (int)(((long long)pv * 5243) >> 16);          /* :active scale(.92) */
    int cw = (int)(((long long)w * sc) >> 16), ch = (int)(((long long)h * sc) >> 16);
    int cx = x + w / 2, cy = y + h / 2;
    int bx = cx - cw / 2, by = cy - ch / 2;
    int t = clampi(pv >> 8, 0, 256);
    Color bg = solid ? C_ACC : color_mix(C_CARD, C_ACC, t);
    Color fg = solid ? C_ON_ACC : color_mix(C_CHIP, C_ON_ACC, t);
    box(s, c, bx, by, cw, ch, ch / 2, bg);
    if (!solid) ui_border(s, &c, bx + g_dx, by + g_dy, cw, ch, ch / 2, 64, A(C_CARD));
    ui_text_center(s, &c, F400_13, FF_ROBOTO, bx + g_dx, cw, cy - CSS(LH(13)) / 2 + g_dy, CSS(LH(13)), label, A(fg), 0);
}

void paint_round(Surface& s, const Rect& c, int x, int y, const char* label, int pv, int primary)
{
    int D = CSS(92);
    int sc = Q16_ONE - (int)(((long long)pv * 7864) >> 16);          /* :active scale(.88) */
    int d = (int)(((long long)D * sc) >> 16);
    int bx = x + (D - d) / 2, by = y + (D - d) / 2;
    if (primary) ui_shadow(s, &c, bx + g_dx, by + g_dy, d, d, d / 2, 0, CSS(4), CSS(20), A(rgbp(168, 199, 250, 30)));
    box(s, c, bx, by, d, d, d / 2, primary ? C_ACC : C_CARD);
    ui_text_center(s, &c, F500_14, FF_ROBOTO, x + g_dx, D, y + (D - CSS(LH(14))) / 2 + g_dy, CSS(LH(14)), label, A(primary ? C_ON_ACC : C_ACC), 0);
}

/* ---- drawing: timer page ----------------------------------------------------------------------------------------------- */
void glow_make(int f)
{
    int ox = q6_round(CSS(204)), oy = q6_round(CSS(76));
    int cx = CSS(360) - ox * 64, cy = CSS(232) - oy * 64;
    int R = CSS(110), hw = CSS(5);
    surface_clear(s_glow, 0);
    if (f > 0) fill_arc(s_glow, cx, cy, R - hw, R + hw, 0, f, C_ACC, 0);
    int t = f & 65535;
    fill_circle(s_glow, cx, cy - R, hw, C_ACC, 0);
    if (f > 0)
    {
        int ex = cx + (int)(((long long)R * sin_q16(t)) >> 16), ey = cy - (int)(((long long)R * cos_q16(t)) >> 16);
        fill_circle(s_glow, ex, ey, hw, C_ACC, 0);
    }
    surface_blur(s_glow, surface_bounds(s_glow), CSS(10));
    s_glow_key = f >> 2;
}

void paint_timer_page(Surface& s, const Rect& c, uint32_t now)
{
    int cx = CSS(360) + g_dx, cy = CSS(232) + g_dy, R = CSS(110), hw = CSS(5);
    Rect ring = ui_rect_q6(CSS(204) + g_dx, CSS(76) + g_dy, CSS(312), CSS(312));
    if (!rect_empty(rect_intersect(ring, c)))
    {
        int f = clampi(tween_value(&s_ring, now), 0, Q16_ONE);
        fill_arc(s, cx, cy, R - hw, R + hw, 0, Q16_ONE, A(C_CARD), &c);
        if (s_glow.px)
        {
            if (s_glow_key != (f >> 2)) glow_make(f);
            int op = (int)(((long long)127 * (g_a < 0 ? 0 : g_a)) / 255);
            blit_surface(s, q6_round(CSS(204) + g_dx), q6_round(CSS(76) + g_dy), s_glow, surface_bounds(s_glow), op, &c);
        }
        if (f > 0) fill_arc(s, cx, cy, R - hw, R + hw, 0, f, A(C_ACC), &c);
        ui_circle(s, &c, cx, cy - R, hw, A(C_ACC));
        if (f > 0)
        {
            int t = f & 65535;
            ui_circle(s, &c, cx + (int)(((long long)R * sin_q16(t)) >> 16), cy - (int)(((long long)R * cos_q16(t)) >> 16), hw, A(C_ACC));
        }
        char tb[12];
        fmt_timer(tb, s_t_sec);
        ui_text_center(s, &c, F300_52, FF_ROBOTO, CSS(230) + g_dx, CSS(260), CSS100(20200) + g_dy, CSS(LH(52)), tb, A(C_WHITE), 0);
    }
    for (int k = 0; k < 4; ++k)
    {
        int x, w;
        chip_geo(k, &x, &w);
        paint_chip(s, c, x, CSS(392), w, k_chip_txt[k], tween_value(&s_pt[P_CH0 + k], now), 0);
    }
    paint_round(s, c, CSS(259), CSS(451), "Reset", tween_value(&s_pt[P_TRESET], now), 0);
    paint_round(s, c, CSS(369), CSS(451), s_t_run ? "Jeda" : "Mulai", tween_value(&s_pt[P_TSTART], now), 1);
}

/* ---- drawing: stopwatch page -------------------------------------------------------------------------------------------- */
void paint_sw_page(Surface& s, const Rect& c, uint32_t now)
{
    int sp = s_sc[3].pos;
    ui_text_center(s, &c, F300_52, FF_ROBOTO, CSS(20) + g_dx, CSS(680), CSS(122) + g_dy, CSS(LH(52)), s_sw_disp, A(C_WHITE), 0);
    paint_round(s, c, CSS(259), CSS(203), "Putaran", tween_value(&s_pt[P_SLAP], now), 0);
    paint_round(s, c, CSS(369), CSS(203), s_sw_run ? "Jeda" : "Mulai", tween_value(&s_pt[P_SSTART], now), !s_sw_run);
    for (int k = 0; k < s_nlap; ++k)
    {
        const Lap& l = s_lap[s_nlap - 1 - k];
        int top = CSS(319 + 48 * k) - sp;
        if (top >= CSS(994) || top + CSS(48) <= CSS(62)) continue;
        int el = (int)(now - l.born);
        int e = el >= 300 ? Q16_ONE : (el <= 0 ? 0 : ease_apply(EASE_CSS_EASE, (int)(((long long)el * Q16_ONE) / 300)));
        if (e <= 0) continue;
        int sa = g_a, sdx = g_dx;
        g_a = (int)(((long long)g_a * e) >> 16);
        g_dx -= (int)(((long long)CSS(20) * (Q16_ONE - e)) >> 16);
        char nb[24];
        nb[0] = 0;
        ui_append(nb, (int)sizeof(nb), "Putaran ");
        ui_append_int(nb, (int)sizeof(nb), l.n, 0);
        ui_text(s, &c, F400_16, FF_ROBOTO, CSS(26) + g_dx, top + CSS(14) + g_dy, CSS(LH(16)), nb, A(C_TEXT), 0);
        ui_text_right(s, &c, F400_16, FF_ROBOTO, CSS(26) + g_dx, CSS(668), top + CSS(14) + g_dy, CSS(LH(16)), l.t, A(C_TEXT), 0);
        hline(s, c, CSS(20), top + CSS(48), CSS(680), C_CARD);
        g_a = sa;
        g_dx = sdx;
    }
}

/* ---- drawing: shell ------------------------------------------------------------------------------------------------------ */
void paint_pages(Surface& s, const Rect& c, uint32_t now)
{
    Rect pr = rect_intersect(c, ui_rect_q6(0, CSS(62), VWQ, CSS(932)));
    if (rect_empty(pr)) return;
    for (int p = 0; p < 4; ++p)
    {
        int v = tween_value(&s_pg[p], now);
        int av = absi(v);
        if (av >= Q16_ONE) continue;
        g_a = (int)(((long long)(Q16_ONE - av) * 255) >> 16);
        g_dx = (int)(((long long)CSS(30) * v) >> 16);
        g_dy = 0;
        switch (p)
        {
        case 0: paint_clock_page(s, pr, now); break;
        case 1: paint_alarm_page(s, pr, now); break;
        case 2: paint_timer_page(s, pr, now); break;
        default: paint_sw_page(s, pr, now); break;
        }
    }
    g_a = 255;
    g_dx = g_dy = 0;
}

void paint_header(Surface& s, const Rect& c, uint32_t now)
{
    int op = clampi((int)(((long long)tween_value(&s_title, now) * 255) >> 16), 0, 255);
    ui_text(s, &c, F400_26, FF_ROBOTO, CSS(22), CSS(22), CSS(LH(26)), k_title[s_title_idx], color_scale(C_WHITE, (uint32_t)op), -CSS100(50));
}

void paint_nav(Surface& s, const Rect& c, uint32_t now)
{
    if (rect_empty(rect_intersect(c, ui_rect_q6(0, CSS(990), VWQ, CSS(90))))) return;
    Rect bg = rect_intersect(c, ui_rect_q6(0, CSS(994), VWQ, CSS(86)));
    if (!rect_empty(bg)) fill_rect(s, bg, C_BG, 0);
    hline(s, c, 0, CSS(994) + 64, VWQ, C_CARD);
    static const char* const lab[4] = {"Jam", "Alarm", "Timer", "Stopwatch"};
    for (int i = 0; i < 4; ++i)
    {
        int a = clampi(tween_value(&s_nav[i], now), 0, Q16_ONE);
        int off = -(int)(((long long)CSS(2) * a) >> 16);
        Color col = color_mix(C_MUTED, C_ACC, a >> 8);
        ui_icon_center(s, &c, k_nav_icon[i], CSS(180 * i + 90), CSS(1025) + off, col);
        ui_text_center(s, &c, F500_11, FF_ROBOTO, CSS(180 * i), CSS(180), CSS(1042) + off, CSS(LH(11)), lab[i], col, 0);
        if (i == s_page)
        {
            int w = (int)(((long long)CSS(32) * clampi(tween_value(&s_bar, now), 0, Q16_ONE)) >> 16);
            ui_fill(s, &c, CSS(180 * i + 90) - w / 2, CSS(994) + off, w, CSS(3), CSS(3) / 2, C_ACC);
        }
    }
}

/* backdrop of the dialog: the whole window blurred (8 css px) and dimmed (black at 60 %), kept at a quarter of the resolution */
void build_backdrop(const Surface& win)
{
    s_lo_tried = 1;
    surface_free(&s_lo);
    s_lo = surface_alloc(GUI_VIEW_W / 4, GUI_VIEW_H / 4);
    if (!s_lo.px) return;
    for (int y = 0; y < s_lo.h; ++y)
        for (int x = 0; x < s_lo.w; ++x)
        {
            uint32_t r = 0, g = 0, b = 0;
            for (int j = 0; j < 4; ++j)
                for (int i = 0; i < 4; ++i)
                {
                    uint32_t p = win.px[(long long)(y * 4 + j) * win.stride + x * 4 + i];
                    r += (p >> 16) & 255;
                    g += (p >> 8) & 255;
                    b += p & 255;
                }
            s_lo.px[(long long)y * s_lo.w + x] = 0xFF000000u | ((r / 16) << 16) | ((g / 16) << 8) | (b / 16);
        }
    surface_blur(s_lo, surface_bounds(s_lo), CSS(8) / 4);
    for (int i = 0; i < s_lo.w * s_lo.h; ++i)
    {
        uint32_t p = s_lo.px[i];
        uint32_t r = ((p >> 16) & 255) * 102 / 255, g = ((p >> 8) & 255) * 102 / 255, b = (p & 255) * 102 / 255;
        s_lo.px[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
    s_lo_valid = 1;
}

void paint_input_box(Surface& s, const Rect& c, int x, int y, int w, int h, int focus)
{
    int r = CSS(18);
    if (focus) ui_fill(s, &c, x - CSS(2), y - CSS(2), w + CSS(4), h + CSS(4), r + CSS(2), C_ACC);
    ui_fill(s, &c, x, y, w, h, r, C_CARD);
    ui_fill(s, &c, x + 64, y + 64, w - 128, h - 128, r - 64, focus ? C_FOCUS : C_CARD2);
}

void paint_dialog(Surface& s, const Rect& c, uint32_t now)
{
    ui_fill(s, &c, 0, 0, CSS(360), CSS100(30680), CSS(32), C_CARD);
    ui_text(s, &c, F700_19, FF_ROBOTO, CSS(28), CSS(28), CSS(22), "Tambah alarm", C_TEXT, 0);
    /* time field */
    int ty = CSS(68), th = CSS100(7780);
    paint_input_box(s, c, CSS(28), ty, CSS(304), th, s_dlg_focus < 2);
    char hh[4], mm[4];
    hh[0] = mm[0] = 0;
    ui_append_int(hh, (int)sizeof(hh), s_dlg_h, 2);
    ui_append_int(mm, (int)sizeof(mm), s_dlg_m, 2);
    int wh = ui_text_width(F400_36, "00", 0), wc = ui_text_width(F400_36, ":", 0);
    int lh = CSS(LH(36));
    int tx = CSS(180) - (2 * wh + wc) / 2;
    int tt = ty + (th - lh) / 2;
    if (s_dlg_focus == 0) ui_fill(s, &c, tx - CSS(1), tt, wh + CSS(2), lh, 0, C_SEG);
    if (s_dlg_focus == 1) ui_fill(s, &c, tx + wh + wc - CSS(1), tt, wh + CSS(2), lh, 0, C_SEG);
    ui_text(s, &c, F400_36, FF_ROBOTO, tx, tt, lh, hh, C_WHITE, 0);
    ui_text(s, &c, F400_36, FF_ROBOTO, tx + wh, tt, lh, ":", C_WHITE, 0);
    ui_text(s, &c, F400_36, FF_ROBOTO, tx + wh + wc, tt, lh, mm, C_WHITE, 0);
    /* label field */
    paint_input_box(s, c, CSS(28), CSS100(16580), CSS(304), CSS(52), s_dlg_focus == 2);
    tf_paint(&s_dlg_label, s, &c, F400_16, FF_ROBOTO, CSS(45), CSS100(18230), CSS(LH(16)), CSS(270), C_WHITE, C_PLACEHOLDER, "Label alarm",
             s_dlg_focus == 2, s_caret_on);
    /* buttons */
    int bx, bw, sx, sw;
    dlg_chip_geo(&bx, &bw, &sx, &sw);
    int cy = CSS100(24180);
    paint_chip(s, c, bx, cy, bw, "Batal", tween_value(&s_pt[P_DCANCEL], now), 0);
    paint_chip(s, c, sx, cy, sw, "Simpan", tween_value(&s_pt[P_DSAVE], now), 1);
}

void paint_base(Surface& win, const Rect& c, uint32_t now)
{
    fill_rect(win, c, C_BG, 0);
    paint_header(win, c, now);
    paint_pages(win, c, now);
    paint_nav(win, c, now);
}

int dialog_fade(uint32_t now)
{
    int el = (int)(now - s_dlg_t);
    if (el >= 300) return 255;
    if (el <= 0) return 0;
    return (ease_apply(EASE_CSS_EASE, (int)(((long long)el * Q16_ONE) / 300)) * 255) >> 16;
}

void paint(Surface& win, const Rect& clip)
{
    Rect c = rect_intersect(clip, surface_bounds(win));
    if (rect_empty(c)) return;
    uint32_t now = gui_now();
    if (!s_dlg)
    {
        paint_base(win, c, now);
        return;
    }
    /* the dialog always repaints the whole window: the backdrop depends on all of it */
    Rect full = surface_bounds(win);
    int fade = dialog_fade(now);
    if (!s_lo_valid || fade < 255)
    {
        paint_base(win, full, now);
        if (!s_lo_valid && !s_lo_tried) build_backdrop(win);
        if (s_lo_valid)
            blit_scaled(win, 0, 0, VWQ, VHQ, s_lo, surface_bounds(s_lo), fade, &full);
        else
            fill_rect(win, full, rgba(0, 0, 0, (unsigned)(153 * fade / 255)), 0);
    }
    else
        blit_scaled(win, 0, 0, VWQ, VHQ, s_lo, surface_bounds(s_lo), 255, &full);
    paint_dialog(win, full, now);
}

/* ---- actions ----------------------------------------------------------------------------------------------------------- */
void close_dialog()
{
    app_keyboard_hide();
    s_dlg = 0;
    s_lo_valid = 0;
    s_lo_tried = 0;
    surface_free(&s_lo);
    tv_set(&s_pt[P_DCANCEL], 0);
    tv_set(&s_pt[P_DSAVE], 0);
    app_invalidate_all();
}

void open_dialog(uint32_t now)
{
    s_dlg = 1;
    s_dlg_t = now;
    s_dlg_focus = 0;
    s_dlg_typed = 0;
    s_caret_on = 1;
    s_caret_t = now;
    s_lo_valid = 0;
    s_lo_tried = 0;
    app_invalidate_all();
    app_keyboard_show(KB_NUMBER, ui_rect_q6(CSS(28), CSS(68), CSS(304), CSS100(7780)));
}

void save_alarm(uint32_t now)
{
    if (g_prefs.nalarm < MAX_ALARMS)
    {
        AlarmRec& a = g_prefs.alarm[g_prefs.nalarm++];
        a.h = s_dlg_h;
        a.m = s_dlg_m;
        a.on = 1;
        ui_copy(a.label, (int)sizeof(a.label), s_dlg_label.len > 0 ? s_dlg_label.text : "Alarm");
        s_alarm_t0 = now;
        layout_scroll();
        prefs_changed(now);
    }
    close_dialog();
}

void activate(int id, uint32_t now)
{
    if (id >= C_NAV0 && id < C_NAV0 + 4)
    {
        nav_to(id - C_NAV0, now);
        return;
    }
    if (id >= C_CH0 && id < C_CH0 + 4)
    {
        s_t_total = s_t_sec = k_chip_sec[id - C_CH0];
        ring_to(now);
        return;
    }
    if (id >= C_SW0 && id < C_SW0 + MAX_ALARMS)
    {
        int i = id - C_SW0;
        if (i < g_prefs.nalarm)
        {
            g_prefs.alarm[i].on = !g_prefs.alarm[i].on;
            s_alarm_t0 = now;
            prefs_changed(now);
        }
        return;
    }
    switch (id)
    {
    case C_TRESET:
        s_t_run = 0;
        s_t_sec = s_t_total;
        ring_to(now);
        break;
    case C_TSTART:
        if (s_t_run)
            s_t_run = 0;
        else
        {
            s_t_run = 1;
            s_t_next = now + 1000;
        }
        break;
    case C_SLAP:
        add_lap(now);
        break;
    case C_SSTART:
        if (s_sw_run)
            s_sw_run = 0;
        else
        {
            s_sw_run = 1;
            s_sw_last = now;
            s_sw_upd = now;
        }
        break;
    case C_FAB:
        open_dialog(now);
        break;
    case C_D_HH:
        s_dlg_focus = 0;
        s_dlg_typed = 0;
        app_keyboard_show(KB_NUMBER, ui_rect_q6(CSS(28), CSS(68), CSS(304), CSS100(7780)));
        break;
    case C_D_MM:
        s_dlg_focus = 1;
        s_dlg_typed = 0;
        app_keyboard_show(KB_NUMBER, ui_rect_q6(CSS(28), CSS(68), CSS(304), CSS100(7780)));
        break;
    case C_D_LABEL:
        s_dlg_focus = 2;
        s_caret_on = 1;
        s_caret_t = now;
        app_keyboard_show(KB_TEXT, ui_rect_q6(CSS(28), CSS100(16580), CSS(304), CSS(52)));
        break;
    case C_D_CANCEL:
        close_dialog();
        break;
    case C_D_SAVE:
        save_alarm(now);
        break;
    default:
        break;
    }
}

/* ---- keyboard (the dialog is the only part that takes keys) ------------------------------------------------------------- */
void time_key(int key)
{
    int* seg = s_dlg_focus == 0 ? &s_dlg_h : &s_dlg_m;
    int maxv = s_dlg_focus == 0 ? 23 : 59;
    int firstmax = s_dlg_focus == 0 ? 2 : 5;
    if (key >= '0' && key <= '9')
    {
        int d = key - '0';
        if (!s_dlg_typed)
        {
            *seg = d;
            if (d > firstmax)
            {
                if (s_dlg_focus == 0) s_dlg_focus = 1;
            }
            else
                s_dlg_typed = 1;
            if (d > firstmax) s_dlg_typed = 0;
        }
        else
        {
            *seg = clampi(*seg * 10 + d, 0, maxv);
            s_dlg_typed = 0;
            if (s_dlg_focus == 0) s_dlg_focus = 1;
        }
        return;
    }
    s_dlg_typed = 0;
    switch (key)
    {
    case KEY_UP: *seg = *seg >= maxv ? 0 : *seg + 1; break;
    case KEY_DOWN: *seg = *seg <= 0 ? maxv : *seg - 1; break;
    case KEY_LEFT: s_dlg_focus = 0; break;
    case KEY_RIGHT:
    case ':':
    case '.':
    case ' ': s_dlg_focus = 1; break;
    case KEY_BACKSPACE:
    case KEY_DELETE: *seg = 0; break;
    default: break;
    }
}

int on_key(int key, uint32_t now)
{
    if (!s_dlg) return 0;
    if (key == KEY_ESC)
    {
        close_dialog();
        return 1;
    }
    if (key == KEY_ENTER)
    {
        save_alarm(now);
        return 1;
    }
    if (key == KEY_TAB)
    {
        s_dlg_focus = (s_dlg_focus + 1) % 3;
        s_dlg_typed = 0;
        s_caret_on = 1;
        s_caret_t = now;
        app_invalidate_all();
        return 1;
    }
    if (s_dlg_focus < 2)
    {
        time_key(key);
        app_invalidate_all();
        return 1;
    }
    if (tf_key(&s_dlg_label, key))
    {
        s_caret_on = 1;
        s_caret_t = now;
        app_invalidate_all();
    }
    return 1;
}

int on_event(const Event& e)
{
    uint32_t now = e.time;
    switch (e.type)
    {
    case EV_KEY:
        return on_key(e.key, now);
    case EV_SCROLL:
        if (s_dlg) return 1;
        if ((s_page == 1 || s_page == 3) && scroller_wheel(&s_sc[s_page], e.scroll)) inv_pages();
        return 1;
    case EV_POINTER_DOWN:
    {
        s_press = hit_control(e.x, e.y);
        s_press_in = 1;
        if (s_press) pulse(s_press, 1, now);
        s_scroll_on = 0;
        if (!s_dlg && (s_page == 1 || s_page == 3) && e.y * 64 + 32 >= CSS(62) && e.y * 64 + 32 < CSS(994))
        {
            scroller_down(&s_sc[s_page], e.y, now);
            s_scroll_on = 1;
        }
        app_invalidate_all();
        return 1;
    }
    case EV_POINTER_MOVE:
    {
        if (s_scroll_on && s_sc[s_page].dragging)
        {
            if (scroller_move(&s_sc[s_page], e.y, now)) inv_pages();
            if (scroller_was_drag(&s_sc[s_page]) && s_press_in)
            {
                s_press_in = 0;
                if (s_press) pulse(s_press, 0, now);
            }
            return 1;
        }
        if (!s_press) return 1;
        int in = hit_control(e.x, e.y) == s_press;
        if (in != s_press_in)
        {
            s_press_in = in;
            pulse(s_press, in, now);
        }
        return 1;
    }
    case EV_POINTER_UP:
    {
        int id = s_press, in = s_press_in, drag = 0;
        s_press = C_NONE;
        s_press_in = 0;
        if (s_scroll_on)
        {
            Scroller* sc = &s_sc[s_page];
            if (sc->dragging)
            {
                drag = scroller_was_drag(sc);
                scroller_up(sc, now);
            }
            s_scroll_on = 0;
        }
        if (id) pulse(id, 0, now);
        if (id && in && !drag && hit_control(e.x, e.y) == id) activate(id, now);
        app_invalidate_all();
        return 1;
    }
    case EV_POINTER_CANCEL:
        if (s_press) pulse(s_press, 0, now);
        s_press = C_NONE;
        s_press_in = 0;
        s_scroll_on = 0;
        for (int i = 0; i < 4; ++i) s_sc[i].dragging = 0;
        app_invalidate_all();
        return 1;
    default:
        return 0;
    }
}

void on_open()
{
    if (!s_inited) init_state();
    s_win_open = 1;
    uint32_t now = gui_now();
    s_open_t = now;
    s_alarm_t0 = now;
    for (int i = 0; i < s_nlap; ++i) s_lap[i].born = now;
    s_press = C_NONE;
    s_press_in = 0;
    s_scroll_on = 0;
    if (s_dlg) close_dialog();
    for (int i = 0; i < 4; ++i)
    {
        tv_set(&s_pg[i], i == s_page ? 0 : Q16_ONE);
        tv_set(&s_nav[i], i == s_page ? Q16_ONE : 0);
        s_sc[i].dragging = 0;
    }
    for (int i = 0; i < P_COUNT; ++i) tv_set(&s_pt[i], 0);
    tv_set(&s_bar, Q16_ONE);
    tv_set(&s_title, Q16_ONE);
    s_title_idx = s_page;
    s_title_pending = -1;
    s_tv = 0;
    poll_time(now, 1);
    timer_step(now);
    {
        int total = s_t_total > 0 ? s_t_total : 1;
        tv_set(&s_ring, clampi((int)(((long long)s_t_sec * Q16_ONE) / total), 0, Q16_ONE));
    }
    sw_step(now + 33);
    layout_scroll();
    surface_free(&s_glow);
    s_glow = surface_alloc(q6_ceil(CSS(312)) + 2, q6_ceil(CSS(312)) + 2);
    s_glow_key = -1;
    app_invalidate_all();
}

void on_close()
{
    s_win_open = 0;
    s_press = C_NONE;
    s_press_in = 0;
    s_scroll_on = 0;
    if (s_dlg) close_dialog();
    app_set_backdrop(0);
    surface_free(&s_glow);
    s_glow_key = -1;
}

int on_tick(uint32_t now)
{
    int changed = 0;
    app_set_backdrop(s_dlg ? dialog_fade(now) : 0);
    /* logic first: it runs whatever is visible */
    int clock_changed = poll_time(now, 0);
    int timer_changed = timer_step(now);
    int sw_changed = sw_step(now);
    if (s_title_pending >= 0 && (int32_t)(now - s_title_swap_at) >= 0)
    {
        s_title_idx = s_title_pending;
        s_title_pending = -1;
        tween_start(&s_title, now, tween_value(&s_title, now), Q16_ONE, 300, 0, EASE_CSS_EASE);
        inv_head();
        changed = 1;
    }
    if (s_dlg)
    {
        if (dialog_fade(now) < 255 || (s_dlg_focus == 2 && (int32_t)(now - s_caret_t) >= 530))
        {
            if (s_dlg_focus == 2 && (int32_t)(now - s_caret_t) >= 530)
            {
                s_caret_t = now;
                s_caret_on = !s_caret_on;
            }
            app_invalidate_all();
            changed = 1;
        }
        return changed;
    }
    /* page transitions */
    int pages = 0;
    for (int p = 0; p < 4; ++p)
    {
        int run = tween_running(&s_pg[p], now);
        int fin = tween_finished(&s_pg[p], now);
        if (fin && tween_value(&s_pg[p], now) < 0) tv_set(&s_pg[p], Q16_ONE);
        if (run || fin) pages = 1;
    }
    /* navigation bar and title */
    int nav = 0;
    for (int i = 0; i < 4; ++i)
    {
        int run = tween_running(&s_nav[i], now), fin = tween_finished(&s_nav[i], now);
        if (run || fin) nav = 1;
    }
    {
        int run = tween_running(&s_bar, now), fin = tween_finished(&s_bar, now);
        if (run || fin) nav = 1;
        run = tween_running(&s_title, now);
        fin = tween_finished(&s_title, now);
        if (run || fin)
        {
            inv_head();
            changed = 1;
        }
    }
    if (nav)
    {
        inv_nav();
        changed = 1;
    }
    /* pressed controls */
    for (int i = 0; i < P_COUNT; ++i)
    {
        int run = tween_running(&s_pt[i], now), fin = tween_finished(&s_pt[i], now);
        if (run || fin) pages = 1;
    }
    /* clock page */
    if (page_visible(0, now))
    {
        int sec_run = tween_running(&s_sec, now), sec_fin = tween_finished(&s_sec, now);
        if (clock_changed || sec_run || sec_fin)
        {
            inv_q6(CSS(270), CSS(102), CSS(180), CSS(180));
            inv_q6(CSS(20), CSS(300), CSS(680), CSS(150));
            changed = 1;
        }
        if ((int)(now - s_open_t) < 750) pages = 1;
    }
    else
    {
        tween_finished(&s_sec, now);
    }
    /* alarm list fade-in / lap fade-in */
    if (page_visible(1, now) && g_prefs.nalarm > 0 && (int)(now - s_alarm_t0) < 80 * (g_prefs.nalarm - 1) + 500) pages = 1;
    if (page_visible(3, now))
        for (int i = 0; i < s_nlap; ++i)
            if ((int)(now - s_lap[i].born) < 350)
            {
                pages = 1;
                break;
            }
    /* timer */
    if (page_visible(2, now))
    {
        int ring_run = tween_running(&s_ring, now), ring_fin = tween_finished(&s_ring, now);
        if (timer_changed)
        {
            inv_q6(CSS(204), CSS(76), CSS(312), CSS(312));
            inv_q6(CSS(259), CSS(451), CSS(202), CSS(92));
            changed = 1;
        }
        if ((ring_run && (int32_t)(now - s_ring_inv) >= 50) || ring_fin)
        {
            s_ring_inv = now;
            inv_q6(CSS(204), CSS(76), CSS(312), CSS(312));
            changed = 1;
        }
    }
    else
    {
        tween_finished(&s_ring, now);
    }
    /* stopwatch */
    if (sw_changed && page_visible(3, now))
    {
        inv_q6(CSS(20), CSS(122), CSS(680), CSS(61));
        changed = 1;
    }
    if (timer_changed && s_page == 3) pages = 1;
    /* fling */
    for (int p = 1; p <= 3; p += 2)
        if (page_visible(p, now) && scroller_tick(&s_sc[p], now)) pages = 1;
    if (pages)
    {
        inv_pages();
        changed = 1;
    }
    return changed;
}

/* ---- the service: alarms and the timer keep working with the window closed -------------------------------------------------- */
/* days since 1970-01-01 of a civil date (Howard Hinnant's algorithm) */
long long days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    long long era = (y >= 0 ? y : y - 399) / 400;
    long long yoe = y - era * 400;
    long long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

const int SNOOZE_MS = 5 * 60 * 1000;
const int SVC_STEP_MS = 100;
const int CATCH_UP_MIN = 5;

uint32_t s_svc_t;
int s_svc_have;
long long s_svc_key;                 /* last minute (since the epoch) that was looked at */
int s_snz_on;
uint32_t s_snz_at;
char s_snz_time[12];
char s_snz_label[LBL_MAX + 4];
char s_ring_time[12];
char s_ring_label[LBL_MAX + 4];
int s_ring_is_alarm;
unsigned s_missed;

void fmt_hm(char* d, int h, int m)
{
    d[0] = 0;
    fmt_pair(d, 12, h, m, ":");
}

void ring_alarm_now(const char* tm, const char* label, uint32_t now)
{
    if (ringer_active())
    {
        ++s_missed;                                  /* something else is ringing already */
        return;
    }
    ui_copy(s_ring_time, (int)sizeof(s_ring_time), tm);
    ui_copy(s_ring_label, (int)sizeof(s_ring_label), label);
    s_ring_is_alarm = 1;
    ringer_start(RING_ALARM, tm, label, now);
}

void check_alarms_at(int mod, uint32_t now)
{
    for (int i = 0; i < g_prefs.nalarm; ++i)
    {
        const AlarmRec& a = g_prefs.alarm[i];
        if (!a.on || a.h * 60 + a.m != mod) continue;
        char tm[12];
        fmt_hm(tm, a.h, a.m);
        ring_alarm_now(tm, a.label[0] ? a.label : "Alarm", now);
        return;                                      /* one screen at a time */
    }
}
}   // namespace

void clock_service_init(uint32_t now)
{
    (void)now;
    if (!s_inited) init_state();
    s_svc_have = 0;
    s_svc_t = now - SVC_STEP_MS;
    s_snz_on = 0;
    s_ring_is_alarm = 0;
    s_t_fire = 0;
}

void clock_ring_closed(int kind, int snoozed, int timed_out)
{
    uint32_t now = plat_millis();
    (void)timed_out;
    if (kind == RING_ALARM)
    {
        if (snoozed)
        {
            ui_copy(s_snz_time, (int)sizeof(s_snz_time), s_ring_time);
            ui_copy(s_snz_label, (int)sizeof(s_snz_label), s_ring_label);
            s_snz_on = 1;
            s_snz_at = now + SNOOZE_MS;
        }
        else
            s_snz_on = 0;
        s_ring_is_alarm = 0;
        return;
    }
    /* the timer: stopping it puts it back to the full time */
    s_t_run = 0;
    s_t_sec = s_t_total;
    ring_to(now);
    app_invalidate_all();
}

void clock_service_tick(uint32_t now)
{
    if (!s_inited) return;
    if ((int32_t)(now - s_svc_t) < SVC_STEP_MS) return;
    s_svc_t = now;

    /* the timer: with the window open the app steps it (and repaints); the flag tells us it ran out */
    if (!s_win_open) timer_step(now);
    if (s_t_fire)
    {
        s_t_fire = 0;
        if (!ringer_active())
        {
            char tm[12];
            fmt_timer(tm, s_t_total);
            s_ring_is_alarm = 0;
            ringer_start(RING_TIMER, tm, "Timer selesai", now);
        }
        else
            ++s_missed;
    }

    /* a snoozed alarm comes back after five minutes */
    if (s_snz_on && (int32_t)(now - s_snz_at) >= 0)
    {
        if (!ringer_active())
        {
            s_snz_on = 0;
            ring_alarm_now(s_snz_time, s_snz_label, now);
        }
    }

    /* alarms: look at every minute that passed since the last look (a clock that jumps, e.g. a new time zone, is only noted) */
    PlatTime t;
    plat_time(&t);
    int mod = t.hour * 60 + t.minute;
    long long key = days_from_civil(t.year, t.month, t.day) * 1440 + mod;
    if (!s_svc_have)
    {
        s_svc_have = 1;
        s_svc_key = key;
        return;
    }
    if (key == s_svc_key) return;
    long long delta = key - s_svc_key;
    s_svc_key = key;
    if (delta < 1 || delta > CATCH_UP_MIN) return;
    for (int k = (int)delta - 1; k >= 0; --k)
    {
        int m2 = ((mod - k) % 1440 + 1440) % 1440;
        check_alarms_at(m2, now);
    }
}

unsigned clock_missed_rings() { return s_missed; }

const App app_clock = {"Jam", on_open, on_close, paint, on_event, on_tick};

}   // namespace gui
