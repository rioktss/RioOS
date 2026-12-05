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


/*
 * RioOS native GUI - Phone app (reference: app/phone). Keypad with the contact lookup line, recent calls, contacts with a live
 * search box, and the full screen call view (pulsing avatar, six toggle buttons, running call time, red end button). Layout, colours,
 * timings and easings follow the reference page; text uses the embedded fonts, icons the embedded icon masks. Nothing is dialled:
 * the kernel has no telephony, so "calling" only runs the call screen, exactly like the page does. Tabs fade up (.32 s), contact
 * rows slide in with a stagger (.35 s), buttons scale while pressed. Two details of the page script are kept on purpose: the
 * contact avatars have no tinted disc (the page builds an invalid css colour for it) and a call to a contact leaves the avatar letter black.
 * The state (number, tab, filter, running call) stays when the window is closed.
 */

#include "gui/gui.h"
#include "gui/ui.h"
#include "gui/assets.h"
#include "gui/animation.h"
#include "gui/platform.h"
#include "gui/internal.h"

namespace gui {

#define CSS(v) GUI_L6(v)
#define CSS100(v) ((int)(((long long)(v) * 2048 + 2250) / 4500))      /* css px * 100 -> Q6 viewport px */
#define CSSH(v2) CSS100((v2) * 50)                                     /* half css px -> Q6 viewport px */
#define VWQ (512 * 64)

static const Color C_BG = 0xFF101314u;
static const Color C_CARD = 0xFF1E2023u;
static const Color C_ACC = 0xFFA8C7FAu;
static const Color C_ON_ACC = 0xFF062E6Fu;
static const Color C_TEXT = 0xFFE3E3E3u;
static const Color C_MUTED = 0xFF8A918Fu;
static const Color C_WHITE = 0xFFFFFFFFu;
static const Color C_KEYP = 0xFF1C2B45u;
static const Color C_NAVOFF = 0xFF6E7378u;
static const Color C_HICON = 0xFFC4C7C5u;

/* ---- layout in css px (720 x 1080); Roboto line boxes are whole pixels: round(ascent) + round(descent) ---- */
static constexpr int LH(int px) { return ((px * 60800 + 32768) >> 16) + ((px * 16000 + 32768) >> 16); }
static constexpr int L11 = LH(11), L13 = LH(13), L14 = LH(14), L15 = LH(15), L16 = LH(16), L22 = LH(22), L26 = LH(26), L34 = LH(34);
static constexpr int HDR_H = 18 + 44 + 6;
static constexpr int NAVBTN_H = 8 + 24 + 5 + L11 + 8;
static constexpr int NAV_H = 1 + 8 + NAVBTN_H + 12;
static constexpr int NAV_TOP = 1080 - NAV_H;
static constexpr int DISP_Y = HDR_H + 8;
static constexpr int SUB_Y = DISP_Y + 56 + 2;
static constexpr int KEYPAD_Y = SUB_Y + 22 + 6;
static constexpr int BAR_H = 12 + 72 + 16;
static constexpr int BAR_Y = NAV_TOP - BAR_H;
static constexpr int KEYPAD_H = BAR_Y - KEYPAD_Y;
static constexpr int KEY_Y2 = 2 * (KEYPAD_Y + 6) + (KEYPAD_H - 12 - 300);       /* first key top, half css px */
static constexpr int SEARCH_Y = HDR_H + 8;
static constexpr int CON_LIST_Y = SEARCH_Y + 48 + 8;
static constexpr int ROW_H = 12 + 48 + 12 + 1;

enum { PG_KEY = 0, PG_REC, PG_CON, NPG };
static const char* const k_title[NPG] = {"Telepon", "Terakhir", "Kontak"};
static const char* const k_tab[NPG] = {"Keypad", "Terakhir", "Kontak"};
static constexpr int k_tab_icon[NPG] = {I_DIALPAD_24, I_HISTORY_24, I_CONTACTS_24};

struct Contact { const char* n; const char* p; Color c; };
#define NCONT 6
static const Contact k_cont[NCONT] = {
    {"Rio Pratama", "081234567890", 0xFFA8C7FAu}, {"Mama", "081298765432", 0xFFFF8A80u}, {"Budi Santoso", "085712345678", 0xFF7DDB8Au},
    {"Sinta Dewi", "082112233445", 0xFFE8A8F0u},  {"Kantor", "0221234567", 0xFF8AD0F0u},  {"Ayah", "081322334455", 0xFFF0C888u},
};
struct Recent { const char* n; const char* t; int icon; Color c; };
#define NREC 3
static const Recent k_rec[NREC] = {
    {"Mama", "10 mnt lalu \xE2\x80\xA2 Masuk", I_PHONE_INCOMING_24, 0xFF4CAF50u},
    {"081234567890", "1 jam lalu \xE2\x80\xA2 Keluar", I_PHONE_OUTGOING_24, 0xFF8A918Fu},
    {"Budi Santoso", "Kemarin \xE2\x80\xA2 Tak terjawab", I_PHONE_MISSED_24, 0xFFE53935u},
};
static const char* const k_dig[12] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "*", "0", "#"};
static const char* const k_let[12] = {"", "ABC", "DEF", "GHI", "JKL", "MNO", "PQRS", "TUV", "WXYZ", "", "+", ""};
static constexpr int k_act_icon[6] = {I_MICROPHONE_26, I_DIALPAD_26, I_VOLUME_HIGH_26, I_VIDEO_26, I_ACCOUNT_PLUS_26, I_PHONE_PAUSED_26};

/* what the pointer went down on */
enum { P_NONE = -1, P_KEY = 0, P_CALL = 12, P_DEL = 13, P_NAV = 14, P_HSRCH = 17, P_SEARCH = 18, P_ACT = 20, P_END = 26, P_ROW = 30 };

struct QR { int x, y, w, h; };      /* Q6 viewport px */

/* ---- state that survives closing the window ---- */
static int s_inited;
static char s_num[24];
static int s_numlen;
static int s_pg;
static TextField s_tf;
static int s_focus, s_caret_on;
static uint32_t s_caret_t;
static int s_cvis[NCONT], s_ncvis;
static char s_sub_text[32];
static int s_sub_show;
static Tween s_sub_tw;                              /* contact lookup line opacity 0..256 */
static Tween s_pg_tw;                               /* tab fade-up 0..65536 */
static Tween s_nav_tw[NPG];                         /* tab colour 0..256 */
static uint32_t s_stag_t0;                          /* start of the list row stagger */
static int s_press, s_press_in, s_press_span;
static int s_pv_id;
static Tween s_pv;                                  /* press visual of s_pv_id 0..256 (back easing may overshoot) */
static uint32_t s_del_last;
static int s_call;
static uint32_t s_call_t0;
static char s_cs_name[40], s_cs_letter[4];
static Color s_cs_bg, s_cs_fg;
static int s_act_on[6];
static Tween s_act_tw[6];
static Tween s_callin;
static uint32_t* s_cspr_mem;
static Surface s_cspr;
static int s_pg_prev, s_stag_prev, s_pv_prev, s_sub_prev, s_nav_prev, s_act_prev, s_callin_prev, s_sec_shown;

/* page fade fx for the painters below: opacity 0..256 and vertical offset (Q6) */
static int g_pa = 256, g_pdy = 0;

/* ---- small helpers ---- */
static inline Color ca(Color c, int a256) { return color_scale(c, (uint32_t)(a256 >= 255 ? 255 : (a256 < 0 ? 0 : a256))); }
static inline Color fx(Color c) { return ca(c, g_pa); }
static inline int YY(int css) { return CSS(css) + g_pdy; }
static inline int YH(int half) { return CSSH(half) + g_pdy; }
static inline QR qr(int x, int y, int w, int h) { QR r = {x, y, w, h}; return r; }
static inline int qr_hit(const QR& r, int px, int py, int slop)
{
    long long X = (long long)px * 64 + 32, Y = (long long)py * 64 + 32, S = (long long)slop * 64;
    return X >= r.x - S && X < (long long)r.x + r.w + S && Y >= r.y - S && Y < (long long)r.y + r.h + S;
}
static inline Rect qr_rect(const QR& r) { return ui_rect_q6(r.x, r.y, r.w, r.h); }
static inline Rect rect_grow(Rect r, int d) { r.x -= d; r.y -= d; r.w += 2 * d; r.h += 2 * d; return r; }

static void tv_set(Tween* t, int v)
{
    t->active = 0;
    t->from = t->to = v;
    t->t0 = 0;
    t->delay = 0;
    t->dur = 1;
    t->ease = EASE_LINEAR;
}

static void tv_go(Tween* t, uint32_t now, int to, int dur, int ease)
{
    tween_start(t, now, tween_value(t, now), to, dur, 0, ease);
}

static void fillr(Surface& s, const Rect& c, int x, int y, int w, int h, Color col)
{
    Rect r = rect_make(q6_round(x), q6_round(y), q6_round(x + w) - q6_round(x), q6_round(y + h) - q6_round(y));
    r = rect_intersect(r, c);
    if (!rect_empty(r)) fill_rect(s, r, col, 0);
}

static void inv_css(int x, int y, int w, int h, int grow)
{
    app_invalidate(rect_grow(ui_rect_q6(CSS(x), CSS(y), CSS(w), CSS(h)), grow));
}
static void inv_page() { inv_css(0, HDR_H, 720, NAV_TOP - HDR_H, 1); }
static void inv_nav() { inv_css(0, NAV_TOP, 720, NAV_H, 1); }
static void inv_q(const QR& r, int grow) { app_invalidate(rect_grow(qr_rect(r), grow)); }

static int upper(int ch) { return (ch >= 'a' && ch <= 'z') ? ch - 32 : ch; }

/* ---- lookup line, contact filter ---- */
static void sub_update(uint32_t now)
{
    int found = -1;
    if (s_numlen >= 3)
        for (int i = 0; i < NCONT && found < 0; ++i)
        {
            const char* p = k_cont[i].p;
            int k = 0;
            while (k < s_numlen && p[k] == s_num[k]) ++k;
            if (k == s_numlen) found = i;
        }
    int want = found >= 0;
    if (want) ui_copy(s_sub_text, 32, k_cont[found].n);
    if (want != s_sub_show)
    {
        s_sub_show = want;
        tv_go(&s_sub_tw, now, want ? 256 : 0, 250, EASE_CSS_EASE);
    }
}

static void filter_update(uint32_t now)
{
    s_ncvis = 0;
    for (int i = 0; i < NCONT; ++i)
        if (!s_tf.text[0] || ui_contains_ci(k_cont[i].n, s_tf.text) || ui_contains_ci(k_cont[i].p, s_tf.text)) s_cvis[s_ncvis++] = i;
    s_stag_t0 = now;
}

/* ---- geometry (Q6 viewport px) ---- */
static QR key_qr(int i) { return qr(CSS(230 + 88 * (i % 3)), CSSH(KEY_Y2 + 152 * (i / 3)), CSS(84), CSS(72)); }
static QR call_qr() { return qr(CSS(324), CSS(BAR_Y + 12), CSS(72), CSS(72)); }
static QR del_qr() { return qr(CSS(506), CSS(BAR_Y + 12), CSS(72), CSS(72)); }
static QR nav_qr(int i) { return qr(CSS(240) * i, CSS(NAV_TOP + 1 + 8), CSS(240), CSS(NAVBTN_H)); }
static QR hsrch_qr() { return qr(CSS(664), CSS(18), CSS(44), CSS(44)); }
static QR search_qr() { return qr(CSS(16), CSS(SEARCH_Y), CSS(688), CSS(48)); }
static int list_y() { return s_pg == PG_CON ? CON_LIST_Y : HDR_H; }
static QR row_qr(int k) { return qr(CSS(8), CSS(list_y() + k * ROW_H), CSS(704), CSS(ROW_H)); }
static QR act_qr(int i) { return qr(CSS(234 + 94 * (i % 3)), CSS(292 + 82 * (i / 3)), CSS(64), CSS(64)); }
static QR end_qr() { return qr(CSS(324), CSS(466), CSS(72), CSS(72)); }
static QR span_qr(int k, int which)     /* which 1 = video, 2 = call */
{
    return qr(CSS(which == 1 ? 614 : 658), CSS(list_y() + k * ROW_H + 15), CSS(42), CSS(42));
}
static int nrows() { return s_pg == PG_CON ? s_ncvis : (s_pg == PG_REC ? NREC : 0); }

static int ctl_qr(int id, QR* out)
{
    if (id >= P_KEY && id < P_KEY + 12) { if (s_call || s_pg != PG_KEY) return 0; *out = key_qr(id - P_KEY); return 1; }
    if (id == P_CALL || id == P_DEL)
    {
        if (s_call || s_pg != PG_KEY) return 0;
        if (id == P_DEL && !s_numlen) return 0;
        *out = id == P_CALL ? call_qr() : del_qr();
        return 1;
    }
    if (id >= P_NAV && id < P_NAV + NPG) { if (s_call) return 0; *out = nav_qr(id - P_NAV); return 1; }
    if (id == P_HSRCH) { if (s_call) return 0; *out = hsrch_qr(); return 1; }
    if (id == P_SEARCH) { if (s_call || s_pg != PG_CON) return 0; *out = search_qr(); return 1; }
    if (id >= P_ACT && id < P_ACT + 6) { if (!s_call) return 0; *out = act_qr(id - P_ACT); return 1; }
    if (id == P_END) { if (!s_call) return 0; *out = end_qr(); return 1; }
    if (id >= P_ROW && id < P_ROW + NCONT)
    {
        if (s_call || id - P_ROW >= nrows()) return 0;
        *out = row_qr(id - P_ROW);
        return 1;
    }
    return 0;
}

static int hit_control(int x, int y)
{
    QR r;
    if (s_call)
    {
        for (int i = 0; i < 6; ++i)
            if (ctl_qr(P_ACT + i, &r) && qr_hit(r, x, y, 0)) return P_ACT + i;
        if (ctl_qr(P_END, &r) && qr_hit(r, x, y, 0)) return P_END;
        return P_NONE;
    }
    for (int i = 0; i < NPG; ++i)
        if (qr_hit(nav_qr(i), x, y, 0)) return P_NAV + i;
    if (qr_hit(hsrch_qr(), x, y, 0)) return P_HSRCH;
    if (s_pg == PG_KEY)
    {
        for (int i = 0; i < 12; ++i)
            if (qr_hit(key_qr(i), x, y, 0)) return P_KEY + i;
        if (qr_hit(call_qr(), x, y, 0)) return P_CALL;
        if (s_numlen && qr_hit(del_qr(), x, y, 0)) return P_DEL;
        return P_NONE;
    }
    if (s_pg == PG_CON && qr_hit(search_qr(), x, y, 0)) return P_SEARCH;
    int n = nrows();
    if (y >= q6_floor(CSS(NAV_TOP))) return P_NONE;
    for (int k = 0; k < n; ++k)
        if (qr_hit(row_qr(k), x, y, 0)) return P_ROW + k;
    return P_NONE;
}

static int press_hit(int id, int x, int y)
{
    QR r;
    return ctl_qr(id, &r) && qr_hit(r, x, y, 0);
}

/* ---- press visuals (:active) ---- */
static void pv_class(int id, int* dur, int* ease, int* minscale256)
{
    *dur = 150;
    *ease = EASE_CSS_EASE;
    *minscale256 = 256;
    if (id >= P_KEY && id < P_KEY + 12) *minscale256 = 235;                 /* scale(.92) */
    else if (id == P_CALL) { *dur = 180; *ease = EASE_BACK; *minscale256 = 225; }
    else if (id == P_DEL) *minscale256 = 230;                                /* .9 */
    else if (id >= P_ROW && id < P_ROW + NCONT) { *dur = 180; *minscale256 = 251; }   /* .98 */
    else if (id >= P_ACT && id < P_ACT + 6) { *dur = 180; *minscale256 = 225; }
    else if (id == P_END) { *dur = 180; *minscale256 = 225; }
    else if (id == P_HSRCH) *dur = 200;
}

static void pv_press(int id, uint32_t now)
{
    int dur, ease, ms;
    pv_class(id, &dur, &ease, &ms);
    int from = (s_pv_id == id) ? tween_value(&s_pv, now) : 0;
    s_pv_id = id;
    tween_start(&s_pv, now, from, 256, dur, 0, ease);
}

static void pv_release(uint32_t now)
{
    if (s_pv_id == P_NONE) return;
    int dur, ease, ms;
    pv_class(s_pv_id, &dur, &ease, &ms);
    tween_start(&s_pv, now, tween_value(&s_pv, now), 0, dur, 0, ease);
}

static int pv_val(int id, uint32_t now) { return s_pv_id == id ? clampi(tween_value(&s_pv, now), 0, 320) : 0; }

/* scale (Q16) of a pressed control: 1 -> minscale as the press value goes 0 -> 256 (may overshoot with the back easing) */
static int pv_scale(int id, int v)
{
    int dur, ease, ms;
    pv_class(id, &dur, &ease, &ms);
    int s256 = 256 - (((256 - ms) * v) >> 8);
    return s256 * 256;
}

static void scaled_box(const QR& r, int sc, int* x, int* y, int* w, int* h)
{
    *w = (int)(((long long)r.w * sc) >> 16);
    *h = (int)(((long long)r.h * sc) >> 16);
    *x = r.x + (r.w - *w) / 2;
    *y = r.y + (r.h - *h) / 2;
}

/* ---- painting ---- */
static constexpr int L10 = LH(10), L20 = LH(20), L44 = LH(44);
static const Color C_GREEN = 0xFF2DB757u;
static const Color C_RED = 0xFFE53935u;

static void paint_keypad_page(Surface& s, const Rect& c, uint32_t now)
{
    if (s_numlen) ui_text_center(s, &c, F300_34, FF_ROBOTO, CSS(20), CSS(680), YY(DISP_Y), CSS(L34), s_num, fx(C_TEXT), CSS(1));
    int sa = clampi(tween_value(&s_sub_tw, now), 0, 256);
    if (sa > 0) ui_text_center(s, &c, F400_14, FF_ROBOTO, 0, VWQ, YY(SUB_Y), CSS(L14), s_sub_text, ca(C_ACC, g_pa * sa / 256));
    for (int i = 0; i < 12; ++i)
    {
        QR k = key_qr(i);
        int half = KEY_Y2 + 152 * (i / 3);
        int v = pv_val(P_KEY + i, now);
        if (v > 0)
        {
            int x, y, w, h, sc = pv_scale(P_KEY + i, v);
            QR kk = qr(k.x, k.y + g_pdy, k.w, k.h);
            scaled_box(kk, sc, &x, &y, &w, &h);
            ui_fill(s, &c, x, y, w, h, (int)(((long long)CSS(24) * sc) >> 16), ca(C_KEYP, mini(v, 256) * g_pa / 256));
        }
        ui_text_center(s, &c, F300_28, FF_ROBOTO, k.x, k.w, CSS100(half * 50 + 1259) + g_pdy, CSS100(3080), k_dig[i], fx(C_TEXT));
        if (k_let[i][0]) ui_text_center(s, &c, F400_10, FF_ROBOTO, k.x, k.w, CSS100(half * 50 + 4539) + g_pdy, CSS(L10), k_let[i], fx(C_MUTED), CSS(2));
    }
    {
        QR b = call_qr();
        b.y += g_pdy;
        int v = pv_val(P_CALL, now), sc = pv_scale(P_CALL, v), x, y, w, h;
        scaled_box(b, sc, &x, &y, &w, &h);
        ui_shadow(s, &c, x, y, w, h, w / 2, 0, (int)(((long long)CSS(6) * sc) >> 16), (int)(((long long)CSS(24) * sc) >> 16), ca(rgbp(45, 183, 87, 35), g_pa));
        ui_circle(s, &c, x + w / 2, y + h / 2, w / 2, fx(C_GREEN));
        ui_icon_center(s, &c, I_PHONE_30, b.x + b.w / 2, b.y + b.h / 2, fx(C_WHITE));
    }
    if (s_numlen)
    {
        QR b = del_qr();
        b.y += g_pdy;
        int v = pv_val(P_DEL, now), sc = pv_scale(P_DEL, v), x, y, w, h;
        scaled_box(b, sc, &x, &y, &w, &h);
        if (v > 0) ui_circle(s, &c, x + w / 2, y + h / 2, w / 2, ca(C_CARD, mini(v, 256) * g_pa / 256));
        ui_icon_center(s, &c, I_BACKSPACE_24, b.x + b.w / 2, b.y + b.h / 2, fx(C_MUTED));
    }
}

static void stag(int idx, int step, uint32_t now, int* a, int* tx)
{
    int t = (int)(now - s_stag_t0) - idx * step;
    if (t < 0) { *a = 0; *tx = -CSS(18); return; }
    if (t >= 350) { *a = 256; *tx = 0; return; }
    int p = ease_apply(EASE_CSS_EASE, (int)((long long)t * 65536 / 350));
    *a = clampi(p >> 8, 0, 256);
    *tx = -(int)(((long long)CSS(18) * (65536 - p)) >> 16);
}

/* one list row (contact or recent call) with its stagger opacity a (0..256) and offset tx */
static void paint_row(Surface& s, const Rect& c, int k, int recent, int a, int tx, uint32_t now)
{
    int ly = list_y() + k * ROW_H;
    int y = YY(ly);
    a = a * g_pa / 256;
    if (a <= 0) return;
    int rid = P_ROW + k, v = pv_val(rid, now);
    if (v > 0)
    {
        int x, yy, w, h, sc = pv_scale(rid, v);
        scaled_box(qr(CSS(8) + tx, y, CSS(704), CSS(ROW_H)), sc, &x, &yy, &w, &h);
        ui_fill(s, &c, x, yy, w, h, (int)(((long long)CSS(18) * sc) >> 16), ca(C_CARD, mini(v, 256) * a / 256));
    }
    const char* name;
    const char* sub;
    if (recent)
    {
        const Recent& r = k_rec[k];
        name = r.n;
        sub = r.t;
        ui_circle(s, &c, CSS(44) + tx, YY(ly + 36), CSS(24), ca(C_CARD, a));
        ui_icon_center(s, &c, r.icon, CSS(44) + tx, YY(ly + 36), ca(r.c, a));
    }
    else
    {
        const Contact& ct = k_cont[s_cvis[k]];
        name = ct.n;
        sub = ct.p;
        char l[2] = {(char)upper(ct.n[0]), 0};
        ui_text_center(s, &c, F500_20, FF_ROBOTO, CSS(20) + tx, CSS(48), YY(ly + 12 + (48 - L20) / 2), CSS(L20), l, ca(ct.c, a));
    }
    ui_text_fit(s, &c, F400_16, FF_ROBOTO, CSS(84) + tx, YY(ly + 18), CSS(L16), CSS(514), name, ca(C_TEXT, a));
    ui_text(s, &c, F400_13, FF_ROBOTO, CSS(84) + tx, YY(ly + 18 + L16 + 2), CSS(L13), sub, ca(C_MUTED, a));
    for (int w = recent ? 2 : 1; w <= 2; ++w)
    {
        int cx = CSS(w == 1 ? 635 : 679) + tx, cy = YY(ly + 36);
        int hot = (s_press == rid && s_press_span == w) ? mini(v, 256) : 0;
        if (hot) ui_circle(s, &c, cx, cy, CSS(21), ca(C_KEYP, hot * a / 256));
        ui_icon_center(s, &c, w == 1 ? I_VIDEO_22 : I_PHONE_22, cx, cy, ca(color_mix(C_MUTED, C_ACC, hot), a));
    }
    int by = q6_round(y + CSS(ROW_H)) * 64 - 64;
    fillr(s, c, CSS(18) + tx, by, CSS(684), 64, ca(C_CARD, a));
}

static void paint_page(Surface& s, const Rect& c, uint32_t now)
{
    if (s_pg == PG_KEY) paint_keypad_page(s, c, now);
    else if (s_pg == PG_REC)
    {
        for (int k = 0; k < NREC; ++k)
        {
            int a, tx;
            stag(k, 70, now, &a, &tx);
            paint_row(s, c, k, 1, a, tx, now);
        }
    }
    else
    {
        QR b = search_qr();
        ui_fill(s, &c, b.x, b.y + g_pdy, b.w, b.h, b.h / 2, fx(C_CARD));
        ui_icon_center(s, &c, I_MAGNIFY_24, CSS(47), YY(SEARCH_Y + 24), fx(C_MUTED));
        tf_paint(&s_tf, s, &c, F400_15, FF_ROBOTO, CSS(71), YH(2 * SEARCH_Y + 48 - L15), CSS(L15), CSS(614), fx(C_WHITE), fx(C_MUTED), "Cari kontak",
                 s_focus, s_caret_on);
        for (int k = 0; k < s_ncvis; ++k)
        {
            int a, tx;
            stag(k, 50, now, &a, &tx);
            paint_row(s, c, k, 0, a, tx, now);
        }
    }
}

static void paint_header(Surface& s, const Rect& c, uint32_t now)
{
    Rect h = rect_intersect(c, rect_make(0, 0, 512, q6_ceil(CSS(HDR_H))));
    if (rect_empty(h)) return;
    fillr(s, h, 0, 0, VWQ, CSS(HDR_H), C_BG);
    ui_text(s, &h, F400_22, FF_ROBOTO, CSS(20), CSSH(2 * 18 + 44 - L22), CSS(L22), k_title[s_pg], C_TEXT);
    QR b = hsrch_qr();
    int v = pv_val(P_HSRCH, now);
    if (v > 0) ui_circle(s, &h, b.x + b.w / 2, b.y + b.h / 2, b.w / 2, ca(C_CARD, mini(v, 256)));
    ui_icon_center(s, &h, I_MAGNIFY_24, b.x + b.w / 2, b.y + b.h / 2, C_HICON);
}

static void paint_nav(Surface& s, const Rect& c, uint32_t now)
{
    int top = CSS(NAV_TOP);
    Rect nr = rect_intersect(c, rect_make(0, q6_floor(top), 512, 768 - q6_floor(top)));
    if (rect_empty(nr)) return;
    fillr(s, nr, 0, top, VWQ, CSS(NAV_H), C_BG);
    fillr(s, nr, 0, q6_round(top) * 64, VWQ, 64, C_CARD);
    for (int i = 0; i < NPG; ++i)
    {
        QR b = nav_qr(i);
        int t = clampi(tween_value(&s_nav_tw[i], now), 0, 256);
        Color col = color_mix(C_NAVOFF, C_ACC, t);
        ui_icon_center(s, &nr, k_tab_icon[i], b.x + b.w / 2, b.y + CSS(8 + 12), col);
        ui_text_center(s, &nr, F500_11, FF_ROBOTO, b.x, b.w, b.y + CSS(8 + 24 + 5), CSS(L11), k_tab[i], col);
        if (i == s_pg) ui_fill(s, &nr, b.x + (b.w - CSS(28)) / 2, b.y - CSS(9), CSS(28), CSS(3), CSS(3) / 2, C_ACC);
    }
}

static void call_status(char* d, int cap, uint32_t now)
{
    d[0] = 0;
    int el = (int)(now - s_call_t0);
    if (el < 2800)
    {
        ui_append(d, cap, "Memanggil...");
        return;
    }
    int sec = (el - 1800) / 1000;
    ui_append_int(d, cap, (sec / 60) % 100, 2);
    ui_append(d, cap, ":");
    ui_append_int(d, cap, sec % 60, 2);
}

static void paint_call(Surface& s, const Rect& c, uint32_t now)
{
    fill_rect_paint(s, c, paint_vgrad(rgb(14, 31, 56), C_BG, 0, CSS(702)), 0);
    int t = (int)((now - s_call_t0) % 2200);
    if (t < 1540)
    {
        int p = ease_apply(EASE_CSS_EASE, (int)((long long)t * 65536 / 1540));
        int spread = (int)(((long long)CSS(22) * p) >> 16);
        int al = (int)((89LL * (65536 - p)) >> 16);
        if (al > 0) ui_circle(s, &c, CSS(360), CSS(128), CSS(56) + spread, rgba(168, 199, 250, (unsigned)al));
    }
    ui_circle(s, &c, CSS(360), CSS(128), CSS(56), s_cs_bg);
    ui_text_center(s, &c, F300_44, FF_ROBOTO, CSS(304), CSS(112), CSSH(2 * 72 + 112 - L44), CSS(L44), s_cs_letter, s_cs_fg);
    ui_text_center(s, &c, F400_26, FF_ROBOTO, 0, VWQ, CSS(202), CSS(L26), s_cs_name, C_TEXT);
    char st[16];
    call_status(st, 16, now);
    ui_text_center(s, &c, F400_14, FF_ROBOTO, 0, VWQ, CSS(202 + L26 + 8), CSS(L14), st, C_MUTED);
    for (int i = 0; i < 6; ++i)
    {
        QR a = act_qr(i);
        int v = pv_val(P_ACT + i, now), tog = clampi(tween_value(&s_act_tw[i], now), 0, 256);
        int tt = maxi(tog, mini(v, 256)), x, y, w, h;
        scaled_box(a, pv_scale(P_ACT + i, v), &x, &y, &w, &h);
        ui_circle(s, &c, x + w / 2, y + h / 2, w / 2, color_mix(rgbp(255, 255, 255, 8), C_ACC, tt));
        ui_icon_center(s, &c, k_act_icon[i], a.x + a.w / 2, a.y + a.h / 2, color_mix(C_TEXT, C_ON_ACC, tt));
    }
    {
        QR b = end_qr();
        int v = pv_val(P_END, now), sc = pv_scale(P_END, v), x, y, w, h;
        scaled_box(b, sc, &x, &y, &w, &h);
        ui_shadow(s, &c, x, y, w, h, w / 2, 0, (int)(((long long)CSS(6) * sc) >> 16), (int)(((long long)CSS(24) * sc) >> 16), rgbp(229, 57, 53, 40));
        ui_circle(s, &c, x + w / 2, y + h / 2, w / 2, C_RED);
        ui_icon_center(s, &c, I_PHONE_30_R135, b.x + b.w / 2, b.y + b.h / 2, C_WHITE);
    }
}

static void cspr_free()
{
    if (s_cspr_mem) plat_free(s_cspr_mem);
    s_cspr_mem = 0;
    s_cspr.px = 0;
}

static void cspr_build(uint32_t now)
{
    cspr_free();
    uint32_t* mem = (uint32_t*)plat_alloc((unsigned long)512 * 768 * 4);
    if (!mem) return;
    s_cspr_mem = mem;
    s_cspr = surface_make(mem, 512, 768, 512);
    s_cspr.opaque = 1;
    paint_call(s_cspr, surface_bounds(s_cspr), now);
}

static void paint(Surface& win, const Rect& clip)
{
    Rect c = rect_intersect(clip, surface_bounds(win));
    if (rect_empty(c)) return;
    uint32_t now = gui_now();
    fill_rect(win, c, C_BG, 0);
    paint_header(win, c, now);
    Rect pc = rect_intersect(c, rect_make(0, q6_floor(CSS(HDR_H)), 512, q6_ceil(CSS(NAV_TOP)) - q6_floor(CSS(HDR_H))));
    if (!rect_empty(pc))
    {
        int p = clampi(tween_value(&s_pg_tw, now), 0, 65536);
        g_pa = p >> 8;
        g_pdy = (int)(((long long)CSS(16) * (65536 - p)) >> 16);
        paint_page(win, pc, now);
        g_pa = 256;
        g_pdy = 0;
    }
    paint_nav(win, c, now);
    if (!s_call) return;
    if (s_cspr_mem && tween_running(&s_callin, now))
    {
        int p = clampi(tween_value(&s_callin, now), 0, 65536);
        long long sc = 69468 + (((long long)(65536 - 69468) * p) >> 16);                  /* scale 1.06 -> 1 */
        int dw = (int)((512LL * 64 * sc) >> 16), dh = (int)((768LL * 64 * sc) >> 16);
        blit_scaled(win, 256 * 64 - dw / 2, 384 * 64 - dh / 2, dw, dh, s_cspr, surface_bounds(s_cspr), p >> 8, &c);
    }
    else
        paint_call(win, c, now);
}

/* ---- actions ---- */
static void go(int pg, uint32_t now)
{
    if (pg < 0 || pg >= NPG || pg == s_pg) return;
    tv_go(&s_nav_tw[s_pg], now, 0, 220, EASE_CSS_EASE);
    tv_go(&s_nav_tw[pg], now, 256, 220, EASE_CSS_EASE);
    s_pg = pg;
    tween_start(&s_pg_tw, now, 0, 65536, 320, 0, EASE_OUT);
    s_stag_t0 = now;
    s_focus = 0;
    app_keyboard_hide();
    app_invalidate_all();
}

static void num_press(int ch, uint32_t now)
{
    if (s_numlen > 18) return;
    s_num[s_numlen++] = (char)ch;
    s_num[s_numlen] = 0;
    sub_update(now);
    inv_page();
}

static void num_backspace(uint32_t now)
{
    if (s_numlen > 0) s_num[--s_numlen] = 0;
    sub_update(now);
    inv_page();
}

static void num_clear(uint32_t now)
{
    s_numlen = 0;
    s_num[0] = 0;
    sub_update(now);
    inv_page();
}

static void begin_call(const char* name, uint32_t now)
{
    ui_copy(s_cs_name, 40, name);
    s_cs_letter[0] = name[0] ? (char)upper(name[0]) : '#';
    s_cs_letter[1] = 0;
    s_call = 1;
    s_call_t0 = now;
    s_sec_shown = -1;
    sound_play(SOUND_RINGBACK, g_prefs.vol_ring, 1);                 /* the ring-back tone until the call is "answered" */
    tween_start(&s_callin, now, 0, 65536, 450, 0, EASE_OUT);
    cspr_build(now);
    s_focus = 0;
    app_keyboard_hide();
    app_invalidate_all();
}

static void call_to(const char* name, Color bg, uint32_t now)
{
    s_cs_bg = bg;
    s_cs_fg = 0xFF000000u;
    begin_call(name, now);
}

static void dial(uint32_t now)
{
    if (!s_numlen) return;
    s_cs_bg = C_ACC;
    begin_call(s_sub_show ? s_sub_text : s_num, now);
}

static void end_call()
{
    sound_stop(SOUND_RINGBACK);
    s_call = 0;
    cspr_free();
    tv_set(&s_callin, 65536);
    app_invalidate_all();
}

static void focus_search(uint32_t now, int kb)
{
    if (s_pg != PG_CON) return;
    s_focus = 1;
    s_caret_on = 1;
    s_caret_t = now;
    inv_q(search_qr(), 2);
    if (kb) app_keyboard_show(KB_TEXT, qr_rect(search_qr()));       /* a touch or a click: the on-screen keyboard */
}

static void activate(int id, uint32_t now)
{
    if (id >= P_KEY && id < P_KEY + 12) num_press(k_dig[id - P_KEY][0], now);
    else if (id == P_CALL) dial(now);
    else if (id == P_DEL)
    {
        num_backspace(now);
        if (s_del_last && (int32_t)(now - s_del_last) < 350)
        {
            num_clear(now);                                         /* double click: clear everything */
            s_del_last = 0;
        }
        else s_del_last = now ? now : 1;
    }
    else if (id >= P_NAV && id < P_NAV + NPG) go(id - P_NAV, now);
    else if (id == P_HSRCH) focus_search(now, 1);
    else if (id >= P_ACT && id < P_ACT + 6)
    {
        int k = id - P_ACT;
        s_act_on[k] = !s_act_on[k];
        tv_go(&s_act_tw[k], now, s_act_on[k] ? 256 : 0, 180, EASE_CSS_EASE);
    }
    else if (id == P_END) end_call();
    else if (id >= P_ROW && id < P_ROW + NCONT)
    {
        int k = id - P_ROW;
        if (s_pg == PG_CON && k < s_ncvis) call_to(k_cont[s_cvis[k]].n, k_cont[s_cvis[k]].c, now);
        else if (s_pg == PG_REC && k < NREC) call_to(k_rec[k].n, C_ACC, now);
    }
}

static void press_cancel(uint32_t now)
{
    if (s_press == P_NONE) return;
    if (s_press_in) pv_release(now);
    s_press = P_NONE;
    s_press_in = 0;
    s_press_span = 0;
}

static int on_key(int key, uint32_t now)
{
    if (s_call)
    {
        if (key == KEY_ESC || key == KEY_ENTER) end_call();
        return 1;
    }
    if (s_pg == PG_CON)
    {
        if (key == KEY_ESC)
        {
            if (s_tf.len > 0)
            {
                tf_clear(&s_tf);
                filter_update(now);
                inv_page();
            }
            else if (s_focus)
            {
                s_focus = 0;
                app_keyboard_hide();
                inv_q(search_qr(), 2);
            }
            else app_request_close();
            return 1;
        }
        int printable = key >= 32 && key < 127;
        if (!s_focus && !printable)
        {
            if (key == KEY_LEFT) { go(s_pg - 1, now); return 1; }
            if (key == KEY_RIGHT) { go(s_pg + 1, now); return 1; }
            return 0;
        }
        if (!s_focus) focus_search(now, 0);
        if (key == KEY_ENTER)
        {
            s_focus = 0;                                            /* "search" key: done typing */
            app_keyboard_hide();
            inv_q(search_qr(), 2);
            return 1;
        }
        if (tf_key(&s_tf, key))
        {
            filter_update(now);
            s_caret_on = 1;
            s_caret_t = now;
            inv_page();
        }
        return 1;
    }
    if (key == KEY_LEFT) { go(s_pg - 1, now); return 1; }
    if (key == KEY_RIGHT) { go(s_pg + 1, now); return 1; }
    if (key == KEY_ESC) { app_request_close(); return 1; }
    if (s_pg != PG_KEY) return 0;
    if ((key >= '0' && key <= '9') || key == '*' || key == '#') { num_press(key, now); return 1; }
    if (key == KEY_BACKSPACE || key == KEY_DELETE) { num_backspace(now); return 1; }
    if (key == KEY_ENTER) { dial(now); return 1; }
    return 0;
}

static int on_event(const Event& e)
{
    uint32_t now = gui_now();
    switch (e.type)
    {
    case EV_KEY: return on_key(e.key, now);
    case EV_SCROLL: return 1;
    case EV_POINTER_DOWN:
    {
        press_cancel(now);
        int id = hit_control(e.x, e.y);
        if (s_focus && id != P_SEARCH)
        {
            s_focus = 0;
            app_keyboard_hide();
            inv_q(search_qr(), 2);
        }
        if (id == P_NONE) return 1;
        s_press = id;
        s_press_in = 1;
        s_press_span = 0;
        if (id >= P_ROW && id < P_ROW + NCONT)
        {
            int k = id - P_ROW;
            if (qr_hit(span_qr(k, 2), e.x, e.y, 0)) s_press_span = 2;
            else if (s_pg == PG_CON && qr_hit(span_qr(k, 1), e.x, e.y, 0)) s_press_span = 1;
        }
        if (id == P_SEARCH) focus_search(now, 1);
        else if (id < P_NAV || id == P_HSRCH || id >= P_ACT) pv_press(id, now);
        return 1;
    }
    case EV_POINTER_MOVE:
        if (s_press != P_NONE)
        {
            int in = press_hit(s_press, e.x, e.y);
            if (in != s_press_in)
            {
                s_press_in = in;
                if (s_press == P_SEARCH || (s_press >= P_NAV && s_press < P_NAV + NPG)) break;
                if (in) pv_press(s_press, now);
                else pv_release(now);
            }
        }
        return 1;
    case EV_POINTER_UP:
    {
        int id = s_press, in = s_press_in;
        if (id == P_NONE) return 1;
        if (in) pv_release(now);
        s_press = P_NONE;
        s_press_in = 0;
        s_press_span = 0;
        if (in && press_hit(id, e.x, e.y)) activate(id, now);
        return 1;
    }
    case EV_POINTER_CANCEL:
        press_cancel(now);
        return 1;
    default:
        return 0;
    }
    return 1;
}

static int on_tick(uint32_t now)
{
    int changed = 0;
    if (s_call && (int)(now - s_call_t0) >= 2800) sound_stop(SOUND_RINGBACK);      /* answered: the timer runs, the tone ends */
    int r = tween_running(&s_pg_tw, now);
    if (r || s_pg_prev)
    {
        inv_page();
        changed = 1;
    }
    s_pg_prev = r;
    int n = nrows();
    int sr = (s_pg != PG_KEY) && (int)(now - s_stag_t0) < 350 + 70 * n + 34;
    if (sr || s_stag_prev)
    {
        inv_css(0, list_y(), 720, n * ROW_H + 2, 1);
        changed = 1;
    }
    s_stag_prev = sr;
    int pr = tween_running(&s_pv, now);
    if ((pr || s_pv_prev) && s_pv_id != P_NONE)
    {
        QR q;
        if (ctl_qr(s_pv_id, &q)) inv_q(q, 34);
        changed = 1;
    }
    s_pv_prev = pr;
    int su = tween_running(&s_sub_tw, now);
    if (su || s_sub_prev) inv_css(0, SUB_Y, 720, 22, 1);
    s_sub_prev = su;
    int nv = 0;
    for (int i = 0; i < NPG; ++i)
        if (tween_running(&s_nav_tw[i], now)) nv = 1;
    if (nv || s_nav_prev) inv_nav();
    s_nav_prev = nv;
    if (s_call)
    {
        inv_css(360 - 84, 128 - 84, 168, 168, 1);                                  /* pulse ring */
        int sec = (int)(now - s_call_t0) < 2800 ? -1 : ((int)(now - s_call_t0) - 1800) / 1000;
        if (sec != s_sec_shown)
        {
            s_sec_shown = sec;
            inv_css(0, 202 + L26 + 8, 720, L14 + 2, 1);
        }
        int ar = 0;
        for (int i = 0; i < 6; ++i)
            if (tween_running(&s_act_tw[i], now)) ar = 1;
        if (ar || s_act_prev) inv_css(200, 280, 320, 170, 1);
        s_act_prev = ar;
        int cr = tween_running(&s_callin, now);
        if (cr || s_callin_prev) app_invalidate_all();
        if (!cr && s_cspr_mem) cspr_free();
        s_callin_prev = cr;
        changed = 1;
    }
    if (s_focus && s_pg == PG_CON && (int32_t)(now - s_caret_t) >= 530)
    {
        s_caret_t = now;
        s_caret_on = !s_caret_on;
        inv_q(search_qr(), 2);
    }
    return changed;
}

/* ---- window lifetime ---- */
static void init_state()
{
    s_num[0] = 0;
    s_numlen = 0;
    s_pg = PG_KEY;
    tf_init(&s_tf, 30);
    s_sub_text[0] = 0;
    s_sub_show = 0;
    tv_set(&s_sub_tw, 0);
    tv_set(&s_pg_tw, 65536);
    for (int i = 0; i < NPG; ++i) tv_set(&s_nav_tw[i], i == 0 ? 256 : 0);
    for (int i = 0; i < 6; ++i)
    {
        s_act_on[i] = 0;
        tv_set(&s_act_tw[i], 0);
    }
    tv_set(&s_pv, 0);
    tv_set(&s_callin, 65536);
    s_pv_id = P_NONE;
    s_press = P_NONE;
    s_call = 0;
    s_cs_bg = C_ACC;
    s_cs_fg = C_ON_ACC;
    s_cs_name[0] = '-';
    s_cs_name[1] = 0;
    s_cs_letter[0] = 'R';
    s_cs_letter[1] = 0;
    filter_update(0);
    s_inited = 1;
}

static void on_open()
{
    uint32_t now = gui_now();
    if (!s_inited) init_state();
    tv_set(&s_pg_tw, 65536);
    for (int i = 0; i < NPG; ++i) tv_set(&s_nav_tw[i], i == s_pg ? 256 : 0);
    for (int i = 0; i < 6; ++i) tv_set(&s_act_tw[i], s_act_on[i] ? 256 : 0);
    tv_set(&s_sub_tw, s_sub_show ? 256 : 0);
    tv_set(&s_pv, 0);
    tv_set(&s_callin, 65536);
    cspr_free();
    s_stag_t0 = now - 5000;
    s_press = P_NONE;
    s_press_in = 0;
    s_press_span = 0;
    s_pv_id = P_NONE;
    s_focus = 0;
    app_keyboard_hide();
    s_caret_on = 1;
    s_caret_t = now;
    s_pg_prev = s_stag_prev = s_pv_prev = s_sub_prev = s_nav_prev = s_act_prev = s_callin_prev = 0;
    s_sec_shown = -2;
    app_invalidate_all();
}

static void on_close()
{
    sound_stop(SOUND_RINGBACK);
    cspr_free();
    s_press = P_NONE;
    s_press_in = 0;
    s_focus = 0;
    app_keyboard_hide();
}

const App app_phone = {"Telepon", on_open, on_close, paint, on_event, on_tick};

}   /* namespace gui */
