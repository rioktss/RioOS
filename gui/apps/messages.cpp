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

/*
 * Messages app (reference: app/masage). Conversation list with a live search box and unread badges, the chat view with bubbles,
 * a typing indicator and a canned reply 1.1 s after a message is sent, exactly like the page script. The conversations live in
 * memory only and survive closing the window. Differences from the page, none of them visible in the layout: the bubbles fade in
 * but do not scale (the page scales them from .96), "Pesan baru" (the page calls alert()) opens a small dialog, and the message
 * field takes the keyboard focus as soon as a chat opens.
 */

namespace gui {

namespace
{
#define CSS(v) GUI_L6(v)
#define CSS100(v) ((int)(((long long)(v) * 2048 + 2250) / 4500))      /* css px * 100 -> Q6 viewport px */
#define VWQ (512 * 64)
#define VHQ (768 * 64)

const Color C_WIN = 0xFF1A1A1Au;
const Color C_BG = 0xFF101314u;
const Color C_CARD = 0xFF1E2023u;
const Color C_CARD2 = 0xFF222527u;
const Color C_ACC = 0xFFA8C7FAu;
const Color C_ON_ACC = 0xFF062E6Fu;
const Color C_TEXT = 0xFFE3E3E3u;
const Color C_MUTED = 0xFF8A918Fu;
const Color C_HICON = 0xFFC4C7C5u;
const Color C_WHITE = 0xFFFFFFFFu;
const Color C_PRESS = 0xFF17191Cu;
const Color C_ONLINE = 0xFF6FDB8Au;
const Color C_CHIP = 0xFF9AA0A6u;

constexpr int LH(int px) { return ((px * 60800 + 32768) >> 16) + ((px * 16000 + 32768) >> 16); }

constexpr int NCHAT = 4;
constexpr int MAXMSG = 24;
constexpr int MAXTXT = 92;

struct Msg
{
    char t[MAXTXT + 4];
    int me;
    char ti[10];
};

struct Chat
{
    const char* name;
    Color color;
    char time[10];
    int unread;
    int n;
    Msg m[MAXMSG];
};

Chat s_chat[NCHAT];
int s_inited;

/* ui state */
int s_page;                  /* 0 list, 1 chat */
int s_cur;
TextField s_q, s_inp;
int s_focus;                 /* 0 none, 1 search, 2 message field */
int s_caret_on;
uint32_t s_caret_t;
Scroller s_lsc, s_msc;
int s_press;                 /* pressed control, see H_* */
int s_press_in;
int s_alert;
uint32_t s_alert_t;
uint32_t s_pop_t0;           /* the bubbles fade in (re-rendered messages) */
int s_pop_prev;
int s_dots_prev;

/* pending canned replies */
struct Reply
{
    int used;
    int chat;
    uint32_t show_at, reply_at;
    char ti[10];
};
Reply s_rep[4];

enum
{
    H_NONE = 0,
    H_SEARCHBTN,
    H_MORE,
    H_SEARCHBAR,
    H_FAB,
    H_BACK,
    H_VIDEO,
    H_CALL,
    H_INPUT,
    H_EMOJI,
    H_SEND,
    H_ALERT_OK,
    H_LIST,
    H_MSGS,
    H_ROW = 100
};

/* ---- helpers --------------------------------------------------------------------------------------------------------- */
Color alpha(Color c, int a256) { return color_scale(c, (uint32_t)clampi(a256, 0, 255)); }

void fillr(Surface& s, const Rect& c, int x, int y, int w, int h, Color col)
{
    Rect r = rect_make(q6_round(x), q6_round(y), q6_round(x + w) - q6_round(x), q6_round(y + h) - q6_round(y));
    r = rect_intersect(r, c);
    if (!rect_empty(r)) fill_rect(s, r, col, 0);
}

int hit_q6(int x, int y, int w, int h, int px, int py)
{
    int X = px * 64 + 32, Y = py * 64 + 32;
    return X >= x && X < x + w && Y >= y && Y < y + h;
}

void inv_q6(int x, int y, int w, int h) { app_invalidate(ui_rect_q6(x - 64, y - 64, w + 128, h + 128)); }

void time_label(char* out, int cap)
{
    PlatTime t;
    plat_time(&t);
    out[0] = 0;
    ui_append_int(out, cap, t.hour, 2);
    ui_append(out, cap, ".");
    ui_append_int(out, cap, t.minute, 2);
}

void add_msg(Chat& c, const char* text, int me, const char* ti)
{
    if (c.n >= MAXMSG)
    {
        for (int i = 1; i < MAXMSG; ++i) c.m[i - 1] = c.m[i];
        c.n = MAXMSG - 1;
    }
    Msg& m = c.m[c.n++];
    ui_copy(m.t, (int)sizeof(m.t), text);
    m.me = me;
    ui_copy(m.ti, (int)sizeof(m.ti), ti);
}

void init_state()
{
    s_inited = 1;
    char* p = (char*)s_chat;
    for (unsigned i = 0; i < sizeof(s_chat); ++i) p[i] = 0;
    s_chat[0].name = "Mama";
    s_chat[0].color = 0xFFFF9E99u;
    ui_copy(s_chat[0].time, 10, "09:16");
    s_chat[0].unread = 2;
    add_msg(s_chat[0], "Nak udah makan?", 0, "09:12");
    add_msg(s_chat[0], "Udah ma", 1, "09:15");
    s_chat[1].name = "Rio Pratama";
    s_chat[1].color = 0xFFA8C7FAu;
    ui_copy(s_chat[1].time, 10, "08:32");
    add_msg(s_chat[1], "Besok futsal jam 4", 0, "08:30");
    s_chat[2].name = "Tim Kantor";
    s_chat[2].color = 0xFF8CE99Au;
    ui_copy(s_chat[2].time, 10, "Kemarin");
    s_chat[2].unread = 1;
    add_msg(s_chat[2], "Deploy jam 2 ya", 0, "Kemarin");
    s_chat[3].name = "Sinta Dewi";
    s_chat[3].color = 0xFFE599F7u;
    ui_copy(s_chat[3].time, 10, "Kemarin");
    add_msg(s_chat[3], "Makasih ya!", 0, "Kemarin");
    tf_init(&s_q, 60);
    tf_init(&s_inp, MAXTXT);
    scroller_init(&s_lsc);
    scroller_init(&s_msc);
    s_page = 0;
    s_cur = 0;
}

/* ---- conversation list ----------------------------------------------------------------------------------------------- */
constexpr int SEARCH_Y = 64;
constexpr int LIST_Y = 124;
constexpr int L12 = LH(12), L14 = LH(14), L15 = LH(15), L16 = LH(16), L22 = LH(22), L11 = LH(11);

int s_vis[NCHAT], s_nvis;

void refilter()
{
    s_nvis = 0;
    for (int i = 0; i < NCHAT; ++i)
        if (!s_q.text[0] || ui_contains_ci(s_chat[i].name, s_q.text)) s_vis[s_nvis++] = i;
}

int row_main_h(const Chat& c) { return 8 + (c.unread ? 22 : (L16 > L12 ? L16 : L12)) + 3 + L14 + 12 + 1; }
int row_h(const Chat& c)
{
    int mh = row_main_h(c);
    return 20 + (mh > 52 ? mh : 52);
}

/* top of visible row k in Q6, scroll applied */
int row_top(int k)
{
    int y = CSS(LIST_Y);
    for (int i = 0; i < k; ++i) y += CSS(row_h(s_chat[s_vis[i]]));
    return y - s_lsc.pos;
}

int list_content_h()
{
    int h = 0;
    for (int i = 0; i < s_nvis; ++i) h += CSS(row_h(s_chat[s_vis[i]]));
    return h + CSS(96);
}

void list_update_scroll() { scroller_set_max(&s_lsc, list_content_h() - (VHQ - CSS(LIST_Y))); }

void paint_badge(Surface& s, const Rect& c, int right, int top, int n)
{
    char buf[8];
    buf[0] = 0;
    ui_append_int(buf, 8, n, 0);
    int tw = ui_text_width(F700_11, buf, 0);
    int w = tw + CSS(12);
    if (w < CSS(22)) w = CSS(22);
    int x = right - w;
    ui_fill(s, &c, x, top, w, CSS(22), CSS(11), C_ACC);
    ui_text_center(s, &c, F700_11, FF_ROBOTO, x, w, top + (CSS(22) - CSS(L11)) / 2, CSS(L11), buf, C_ON_ACC, 0);
}

int badge_w(int n)
{
    char buf[8];
    buf[0] = 0;
    ui_append_int(buf, 8, n, 0);
    int w = ui_text_width(F700_11, buf, 0) + CSS(12);
    return w < CSS(22) ? CSS(22) : w;
}

void paint_avatar(Surface& s, const Rect& c, int cx, int cy, int d, Color col, int font, const char* name)
{
    int r = d / 2;
    ui_fill(s, &c, cx - r, cy - r, d, d, r, color_mix(C_WIN, col, 34));            /* colour + "22" (13 %) over the window */
    char ch[2] = {name[0], 0};
    int lh = ui_line_height(font, FF_ROBOTO);
    ui_text_center(s, &c, font, FF_ROBOTO, cx - r, d, cy - lh / 2, lh, ch, col, 0);
}

void paint_list(Surface& s, const Rect& c)
{
    int lh22 = CSS(L22);
    ui_text(s, &c, F400_22, FF_ROBOTO, CSS(16), CSS100(2150), lh22, "Pesan", C_WHITE, 0);
    if (s_press == H_SEARCHBTN && s_press_in) ui_fill(s, &c, CSS(620), CSS(12), CSS(44), CSS(44), CSS(22), C_CARD);
    if (s_press == H_MORE && s_press_in) ui_fill(s, &c, CSS(668), CSS(12), CSS(44), CSS(44), CSS(22), C_CARD);
    ui_icon_center(s, &c, I_MAGNIFY_24, CSS(642), CSS(34), C_HICON);
    ui_icon_center(s, &c, I_DOTS_VERTICAL_24, CSS(690), CSS(34), C_HICON);
    /* search bar */
    ui_fill(s, &c, CSS(16), CSS(SEARCH_Y), CSS(688), CSS(52), CSS(26), C_CARD);
    ui_icon_center(s, &c, I_MAGNIFY_24, CSS(46), CSS(SEARCH_Y + 26), C_MUTED);
    tf_paint(&s_q, s, &c, F400_15, FF_ROBOTO, CSS(70), CSS(SEARCH_Y + (52 - L15) / 2), CSS(L15), CSS(626), C_WHITE, C_MUTED, "Cari percakapan", s_focus == 1,
             s_caret_on);
    /* rows */
    Rect lc = rect_intersect(c, rect_make(0, q6_floor(CSS(LIST_Y)), 512, 768 - q6_floor(CSS(LIST_Y))));
    if (!rect_empty(lc))
    {
        for (int k = 0; k < s_nvis; ++k)
        {
            const Chat& ch = s_chat[s_vis[k]];
            int y = row_top(k), h = CSS(row_h(ch));
            if (y + h < q6(lc.y) || y > q6(lc.y + lc.h)) continue;
            if (s_press == H_ROW + k && s_press_in) ui_fill(s, &lc, 0, y, VWQ, h, 0, C_PRESS);
            int mh = CSS(row_main_h(ch));
            int mx = CSS(16 + 52 + 14), mw = CSS(704) - mx;
            int my = y + CSS(10) + ((mh > CSS(52) ? mh : CSS(52)) - mh) / 2;
            int acy = y + h / 2;
            paint_avatar(s, lc, CSS(16 + 26), acy, CSS(52), ch.color, F500_20, ch.name);
            int toph = CSS(ch.unread ? 22 : (L16 > L12 ? L16 : L12));
            int ty = my + CSS(8);
            /* right group: time, badge */
            int right = CSS(704);
            if (ch.unread)
            {
                paint_badge(s, lc, right, ty + (toph - CSS(22)) / 2, ch.unread);
                right -= badge_w(ch.unread) + CSS(8);
            }
            int tw = ui_text_width(F400_12, ch.time, 0);
            ui_text(s, &lc, F400_12, FF_ROBOTO, right - tw, ty + (toph - CSS(L12)) / 2, CSS(L12), ch.time, C_MUTED, 0);
            int nw = right - tw - CSS(8) - mx;
            ui_text_fit(s, &lc, F500_16, FF_ROBOTO, mx, ty + (toph - CSS(L16)) / 2, CSS(L16), nw, ch.name, C_WHITE);
            const Msg& last = ch.m[ch.n - 1];
            int msy = ty + toph + CSS(3);
            if (ch.unread)
                ui_text_fit(s, &lc, F500_14, FF_ROBOTO, mx, msy, CSS(L14), mw, last.t, C_WHITE);
            else
                ui_text_fit(s, &lc, F400_14, FF_ROBOTO, mx, msy, CSS(L14), mw, last.t, C_MUTED);
            fillr(s, lc, mx, my + mh - CSS(1), mw, CSS(1), C_CARD);
        }
    }
    /* floating action button */
    ui_shadow(s, &c, CSS(642), CSS(998), CSS(60), CSS(60), CSS(20), 0, CSS(8), CSS(24), rgbp(0, 0, 0, 45));
    ui_fill(s, &c, CSS(642), CSS(998), CSS(60), CSS(60), CSS(20), C_ACC);
    ui_icon_center(s, &c, I_PENCIL_28, CSS(672), CSS(1028), C_ON_ACC);
}

/* ---- chat view ------------------------------------------------------------------------------------------------------- */
constexpr int CHEAD_H = 6 + 44 + 6 + 1;
constexpr int BAR_H = 8 + 54 + 10;
constexpr int BAR_Y = 1080 - BAR_H;

struct Item
{
    int kind;        /* 0 chip, 1 bubble, 2 typing */
    int y, h, w;     /* Q6 in content space (relative to the top of the message area) */
    int lines;
    int msg;
};
Item s_item[MAXMSG + 3];
int s_nitem;
int s_content_h;
int s_typing_vis;

int msgs_top() { return CSS(CHEAD_H); }
int msgs_h() { return CSS(BAR_Y) - CSS(CHEAD_H); }
constexpr int LINE_H100 = 2175;                       /* 15px * 1.45 */

void layout()
{
    const Chat& c = s_chat[s_cur];
    s_nitem = 0;
    int y = CSS(14);
    int chipw = ui_text_width(F400_12, "Hari ini", 0) + CSS(28);
    Item it;
    it.kind = 0;
    it.y = y + CSS(6);
    it.h = CSS(L12 + 12);
    it.w = chipw;
    it.lines = 0;
    it.msg = -1;
    s_item[s_nitem++] = it;
    y = it.y + it.h + CSS(6) + CSS(6);
    int maxw = CSS100(55680);
    for (int i = 0; i < c.n; ++i)
    {
        const Msg& m = c.m[i];
        int tw = ui_text_width(F400_15, m.t, 0), mw = ui_text_width(F400_10, m.ti, 0);
        int cw = tw > mw ? tw : mw;
        int bw = cw + CSS(28);
        if (bw > maxw) bw = maxw;
        int wrapw = bw - CSS(28);
        int lines = ui_text_lines(F400_15, wrapw, m.t);
        if (lines < 1) lines = 1;
        it.kind = 1;
        it.y = y;
        it.w = bw;
        it.lines = lines;
        it.msg = i;
        it.h = CSS(20) + lines * CSS100(LINE_H100) + CSS(3) + CSS100(1450);
        s_item[s_nitem++] = it;
        y += it.h + CSS(6);
    }
    s_typing_vis = 0;
    for (int i = 0; i < 4; ++i)
        if (s_rep[i].used && s_rep[i].chat == s_cur && (int32_t)(gui_now() - s_rep[i].show_at) >= 0) s_typing_vis = 1;
    if (s_typing_vis)
    {
        it.kind = 2;
        it.y = y;
        it.w = CSS(67);
        it.h = CSS(35);
        it.lines = 0;
        it.msg = -1;
        s_item[s_nitem++] = it;
        y += it.h + CSS(6);
    }
    s_content_h = y - CSS(6) + CSS(14);
    scroller_set_max(&s_msc, s_content_h - msgs_h());
}

void scroll_bottom()
{
    layout();
    s_msc.pos = s_msc.max;
    s_msc.vel = 0;
}

/* the bubble with one corner sharper (the tail): the whole shape in two parts so no translucent edge is blended twice */
void bubble_fill(Surface& s, const Rect& c, int x, int y, int w, int h, int me, Color col)
{
    int R = CSS(22), r = CSS(6);
    Rect all = ui_rect_q6(x, y, w, h);
    int cx0 = me ? q6_floor(x + w - R) : q6_floor(x);
    int cx1 = me ? q6_ceil(x + w) : q6_ceil(x + R);
    int cy0 = q6_floor(y + h - R);
    Rect corner = rect_intersect(all, rect_make(cx0, cy0, cx1 - cx0, all.y + all.h - cy0));
    Rect top = rect_intersect(all, rect_make(all.x, all.y, all.w, cy0 - all.y));
    Rect side = me ? rect_make(all.x, cy0, cx0 - all.x, all.y + all.h - cy0) : rect_make(cx1, cy0, all.x + all.w - cx1, all.y + all.h - cy0);
    side = rect_intersect(side, all);
    Rect parts[2] = {top, side};
    for (int i = 0; i < 2; ++i)
    {
        Rect p = rect_intersect(parts[i], c);
        if (!rect_empty(p)) ui_fill(s, &p, x, y, w, h, R, col);
    }
    Rect cc = rect_intersect(corner, c);
    if (!rect_empty(cc)) ui_fill(s, &cc, x, y, w, h, r, col);
}

void paint_chat(Surface& s, const Rect& c)
{
    uint32_t now = gui_now();
    const Chat& ch = s_chat[s_cur];
    /* header */
    fillr(s, c, 0, 0, VWQ, CSS(CHEAD_H), C_BG);
    fillr(s, c, 0, CSS(CHEAD_H - 1), VWQ, CSS(1), C_CARD);
    if (s_press == H_BACK && s_press_in) ui_fill(s, &c, CSS(2), CSS(6), CSS(44), CSS(44), CSS(22), C_CARD);
    if (s_press == H_VIDEO && s_press_in) ui_fill(s, &c, CSS(624), CSS(6), CSS(44), CSS(44), CSS(22), C_CARD);
    if (s_press == H_CALL && s_press_in) ui_fill(s, &c, CSS(670), CSS(6), CSS(44), CSS(44), CSS(22), C_CARD);
    ui_icon_center(s, &c, I_ARROW_LEFT_24, CSS(24), CSS(28), C_HICON);
    paint_avatar(s, c, CSS(68), CSS(28), CSS(40), ch.color, F500_16, ch.name);
    int ny = CSS100(1150);
    ui_text_fit(s, &c, F500_16, FF_ROBOTO, CSS(96), ny, CSS(L16), CSS(624) - CSS(96) - CSS(2), ch.name, C_WHITE);
    ui_text(s, &c, F400_12, FF_ROBOTO, CSS(96), ny + CSS(L16), CSS(L12), "Online", C_ONLINE, 0);
    ui_icon_center(s, &c, I_VIDEO_24, CSS(646), CSS(28), C_HICON);
    ui_icon_center(s, &c, I_PHONE_24, CSS(692), CSS(28), C_HICON);

    /* messages */
    Rect mc = rect_intersect(c, rect_make(0, q6_floor(CSS(CHEAD_H)), 512, q6_ceil(CSS(BAR_Y)) - q6_floor(CSS(CHEAD_H))));
    if (!rect_empty(mc))
    {
        layout();
        int top = msgs_top() - s_msc.pos;
        int pop = (int)(now - s_pop_t0);
        int pa = 255;
        if (pop >= 0 && pop < 180) pa = ease_apply(EASE_CSS_EASE, pop * 65536 / 180) >> 8;
        for (int i = 0; i < s_nitem; ++i)
        {
            const Item& it = s_item[i];
            int y = top + it.y;
            if (y + it.h < q6(mc.y) || y > q6(mc.y + mc.h)) continue;
            if (it.kind == 0)
            {
                int x = CSS(360) - it.w / 2;
                ui_fill(s, &mc, x, y, it.w, it.h, it.h / 2, C_CARD2);
                ui_text_center(s, &mc, F400_12, FF_ROBOTO, x, it.w, y + CSS(6), CSS(L12), "Hari ini", C_CHIP, 0);
            }
            else if (it.kind == 1)
            {
                const Msg& m = ch.m[it.msg];
                int x = m.me ? CSS(708) - it.w : CSS(12);
                Color bg = m.me ? C_ACC : C_CARD2, fg = m.me ? C_ON_ACC : C_TEXT;
                if (pa < 255)
                {
                    bg = alpha(bg, pa);
                    fg = alpha(fg, pa);
                }
                bubble_fill(s, mc, x, y, it.w, it.h, m.me, bg);
                ui_text_wrap(s, &mc, F400_15, FF_ROBOTO, x + CSS(14), y + CSS(10), CSS100(LINE_H100), it.w - CSS(28), m.t, fg, 99);
                int tw = ui_text_width(F400_10, m.ti, 0);
                int ty = y + CSS(10) + it.lines * CSS100(LINE_H100) + CSS(3);
                Color tc = alpha(fg, pa < 255 ? pa * 166 / 255 : 166);                    /* opacity .65 */
                ui_text(s, &mc, F400_10, FF_ROBOTO, x + it.w - CSS(14) - tw, ty + (CSS100(1450) - CSS(LH(10))) / 2, CSS(LH(10)), m.ti, tc, 0);
            }
            else
            {
                ui_fill(s, &mc, CSS(12), y, it.w, it.h, CSS(20), C_CARD2);
                for (int d = 0; d < 3; ++d)
                {
                    /* opacity .3 -> 1 -> .3 every second, delayed by .2 s per dot (ease between the key frames) */
                    int ph = (int)((now + 1000u * 4u - (uint32_t)(d * 200)) % 1000u);
                    int f = ph < 500 ? ph * 65536 / 500 : (1000 - ph) * 65536 / 500;
                    int e = ease_apply(EASE_CSS_EASE, f);
                    int a = 77 + (int)(((long long)(255 - 77) * e) >> 16);
                    ui_circle(s, &mc, CSS(12 + 18 + 3 + 12 * d) + CSS(1) / 2, y + it.h / 2, CSS(7) / 2, alpha(C_MUTED, a));
                }
            }
        }
    }
    /* input bar */
    fillr(s, c, 0, CSS(BAR_Y), VWQ, CSS(BAR_H), C_BG);
    ui_fill(s, &c, CSS(8), CSS(BAR_Y + 8), CSS(642), CSS(54), CSS(28), C_CARD2);
    tf_paint(&s_inp, s, &c, F400_15, FF_ROBOTO, CSS(24), CSS(BAR_Y + 8 + (54 - L15) / 2), CSS(L15), CSS(578), C_WHITE, C_MUTED, "Kirim SMS", s_focus == 2, s_caret_on);
    ui_icon_center(s, &c, I_EMOTICON_HAPPY_OUTLINE_24, CSS(623), CSS(BAR_Y + 8 + 27), C_ACC);
    int sx = CSS(658), sy = CSS(BAR_Y + 8), sw = CSS(54);
    if (s_press == H_SEND && s_press_in)
    {
        int w2 = sw * 9 / 10;
        sx += (sw - w2) / 2;
        sy += (sw - w2) / 2;
        sw = w2;
    }
    ui_fill(s, &c, sx, sy, sw, sw, sw / 2, C_ACC);
    ui_icon_center(s, &c, I_ARROW_UP_24, sx + sw / 2, sy + sw / 2, C_ON_ACC);
}

void paint_alert(Surface& s, const Rect& c)
{
    uint32_t now = gui_now();
    int a = (int)(now - s_alert_t) >= 150 ? 255 : (int)(now - s_alert_t) * 255 / 150;
    ui_fill(s, &c, 0, 0, VWQ, VHQ, 0, alpha(rgbp(0, 0, 0, 55), a));
    int w = CSS(420), h = CSS(210), x = (VWQ - w) / 2, y = (VHQ - h) / 2 - CSS(40);
    ui_fill(s, &c, x, y, w, h, CSS(28), alpha(C_CARD, a));
    ui_text(s, &c, F500_16, FF_ROBOTO, x + CSS(28), y + CSS(30), CSS(L16), "Pesan baru", alpha(C_WHITE, a), 0);
    ui_text(s, &c, F400_14, FF_ROBOTO, x + CSS(28), y + CSS(30 + L16 + 10), CSS(L14), "Fitur ini belum tersedia di RioOS.", alpha(C_MUTED, a), 0);
    int bw = CSS(96), bh = CSS(44);
    int bx = x + w - CSS(24) - bw, by = y + h - CSS(24) - bh;
    ui_fill(s, &c, bx, by, bw, bh, bh / 2, alpha(s_press == H_ALERT_OK && s_press_in ? color_mix(C_ACC, C_ON_ACC, 40) : C_ACC, a));
    ui_text_center(s, &c, F500_14, FF_ROBOTO, bx, bw, by + (bh - CSS(L14)) / 2, CSS(L14), "OK", alpha(C_ON_ACC, a), 0);
}

void paint(Surface& win, const Rect& clip)
{
    Rect c = rect_intersect(clip, surface_bounds(win));
    if (rect_empty(c)) return;
    fill_rect(win, c, C_WIN, 0);
    if (s_page == 0)
        paint_list(win, c);
    else
        paint_chat(win, c);
    if (s_alert) paint_alert(win, c);
}

/* ---- controls --------------------------------------------------------------------------------------------------------- */
int hit_control(int px, int py)
{
    if (s_alert)
    {
        int w = CSS(420), h = CSS(210), x = (VWQ - w) / 2, y = (VHQ - h) / 2 - CSS(40);
        int bw = CSS(96), bh = CSS(44);
        if (hit_q6(x + w - CSS(24) - bw, y + h - CSS(24) - bh, bw, bh, px, py)) return H_ALERT_OK;
        return H_NONE;
    }
    if (s_page == 0)
    {
        if (hit_q6(CSS(620), CSS(12), CSS(44), CSS(44), px, py)) return H_SEARCHBTN;
        if (hit_q6(CSS(668), CSS(12), CSS(44), CSS(44), px, py)) return H_MORE;
        if (hit_q6(CSS(16), CSS(SEARCH_Y), CSS(688), CSS(52), px, py)) return H_SEARCHBAR;
        if (hit_q6(CSS(642), CSS(998), CSS(60), CSS(60), px, py)) return H_FAB;
        if (py * 64 >= CSS(LIST_Y))
        {
            for (int k = 0; k < s_nvis; ++k)
                if (hit_q6(0, row_top(k), VWQ, CSS(row_h(s_chat[s_vis[k]])), px, py)) return H_ROW + k;
            return H_LIST;
        }
        return H_NONE;
    }
    if (hit_q6(CSS(2), CSS(6), CSS(44), CSS(44), px, py)) return H_BACK;
    if (hit_q6(CSS(624), CSS(6), CSS(44), CSS(44), px, py)) return H_VIDEO;
    if (hit_q6(CSS(670), CSS(6), CSS(44), CSS(44), px, py)) return H_CALL;
    if (hit_q6(CSS(658), CSS(BAR_Y + 8), CSS(54), CSS(54), px, py)) return H_SEND;
    if (hit_q6(CSS(602), CSS(BAR_Y + 8 + 6), CSS(42), CSS(42), px, py)) return H_EMOJI;
    if (hit_q6(CSS(8), CSS(BAR_Y + 8), CSS(642), CSS(54), px, py)) return H_INPUT;
    if (py * 64 >= CSS(CHEAD_H) && py * 64 < CSS(BAR_Y)) return H_MSGS;
    return H_NONE;
}

void open_chat(int idx, uint32_t now)
{
    s_cur = idx;
    s_chat[idx].unread = 0;
    s_page = 1;
    s_focus = 2;
    app_keyboard_hide();                    /* the keyboard comes up when the message field is touched */
    s_caret_on = 1;
    s_caret_t = now;
    s_pop_t0 = now;
    scroll_bottom();
    app_invalidate_all();
}

void back_list(uint32_t now)
{
    s_page = 0;
    s_focus = 0;
    app_keyboard_hide();
    s_caret_t = now;
    refilter();
    list_update_scroll();
    app_invalidate_all();
}

void send_msg(uint32_t now)
{
    char t[MAXTXT + 4];
    int n = 0, len = s_inp.len;
    int a = 0;
    while (a < len && s_inp.text[a] == ' ') ++a;
    while (len > a && s_inp.text[len - 1] == ' ') --len;
    for (int i = a; i < len && n < MAXTXT; ++i) t[n++] = s_inp.text[i];
    t[n] = 0;
    if (!n) return;
    char ti[10];
    time_label(ti, 10);
    Chat& c = s_chat[s_cur];
    add_msg(c, t, 1, ti);
    ui_copy(c.time, 10, ti);
    tf_clear(&s_inp);
    s_pop_t0 = now;
    for (int i = 0; i < 4; ++i)
        if (!s_rep[i].used)
        {
            s_rep[i].used = 1;
            s_rep[i].chat = s_cur;
            s_rep[i].show_at = now + 400;
            s_rep[i].reply_at = now + 1500;
            ui_copy(s_rep[i].ti, 10, ti);
            break;
        }
    scroll_bottom();
    app_invalidate_all();
}

void activate(int id, uint32_t now)
{
    switch (id)
    {
    case H_SEARCHBTN:
    case H_SEARCHBAR:
        s_focus = 1;
        s_caret_on = 1;
        s_caret_t = now;
        app_invalidate_all();
        app_keyboard_show(KB_TEXT, ui_rect_q6(CSS(16), CSS(SEARCH_Y), CSS(688), CSS(52)));
        break;
    case H_FAB:
        s_alert = 1;
        s_alert_t = now;
        app_invalidate_all();
        break;
    case H_BACK:
        back_list(now);
        break;
    case H_INPUT:
    case H_EMOJI:
        s_focus = 2;
        s_caret_on = 1;
        s_caret_t = now;
        app_invalidate_all();
        app_keyboard_show(KB_TEXT, ui_rect_q6(CSS(8), CSS(BAR_Y + 8), CSS(642), CSS(54)));
        break;
    case H_SEND:
        send_msg(now);
        break;
    case H_ALERT_OK:
        s_alert = 0;
        app_invalidate_all();
        break;
    default:
        if (id >= H_ROW && id < H_ROW + s_nvis) open_chat(s_vis[id - H_ROW], now);
        break;
    }
}

int on_key(int key, uint32_t now)
{
    if (s_alert)
    {
        if (key == KEY_ENTER || key == KEY_ESC || key == ' ')
        {
            s_alert = 0;
            app_invalidate_all();
        }
        return 1;
    }
    if (key == KEY_ESC)
    {
        if (s_page == 1)
        {
            back_list(now);
            return 1;
        }
        if (s_focus)
        {
            s_focus = 0;
            app_keyboard_hide();
            app_invalidate_all();
            return 1;
        }
        return 0;
    }
    if (s_page == 1)
    {
        if (key == KEY_ENTER)
        {
            send_msg(now);
            return 1;
        }
        if (s_focus != 2) return 0;
        if (tf_key(&s_inp, key))
        {
            s_caret_on = 1;
            s_caret_t = now;
            app_invalidate_all();
        }
        return 1;
    }
    if (s_focus == 1)
    {
        if (tf_key(&s_q, key))
        {
            s_caret_on = 1;
            s_caret_t = now;
            refilter();
            list_update_scroll();
            app_invalidate_all();
        }
        return 1;
    }
    return 0;
}

int on_event(const Event& e)
{
    uint32_t now = e.time;
    switch (e.type)
    {
    case EV_KEY:
        return on_key(e.key, now);
    case EV_SCROLL:
        if (s_alert) return 1;
        if (s_page == 0)
        {
            if (scroller_wheel(&s_lsc, e.scroll)) app_invalidate_all();
        }
        else if (scroller_wheel(&s_msc, e.scroll))
            app_invalidate_all();
        return 1;
    case EV_POINTER_DOWN:
    {
        s_press = hit_control(e.x, e.y);
        s_press_in = 1;
        if (s_press == H_LIST || (s_press >= H_ROW) || s_press == H_MSGS) scroller_down(s_page == 0 ? &s_lsc : &s_msc, e.y, now);
        app_invalidate_all();
        return 1;
    }
    case EV_POINTER_MOVE:
    {
        if (s_press == H_NONE) return 1;
        Scroller* sc = s_page == 0 ? &s_lsc : &s_msc;
        if ((s_press == H_LIST || s_press >= H_ROW || s_press == H_MSGS) && sc->dragging)
        {
            if (scroller_move(sc, e.y, now)) app_invalidate_all();
            int in = !scroller_was_drag(sc);
            if (in != s_press_in)
            {
                s_press_in = in;
                app_invalidate_all();
            }
            return 1;
        }
        int in = hit_control(e.x, e.y) == s_press;
        if (in != s_press_in)
        {
            s_press_in = in;
            app_invalidate_all();
        }
        return 1;
    }
    case EV_POINTER_UP:
    {
        int id = s_press, in = s_press_in;
        s_press = H_NONE;
        s_press_in = 0;
        Scroller* sc = s_page == 0 ? &s_lsc : &s_msc;
        int drag = 0;
        if (sc->dragging)
        {
            drag = scroller_was_drag(sc);
            scroller_up(sc, now);
        }
        app_invalidate_all();
        if (id == H_NONE) return 1;
        if (drag) return 1;
        if (id >= H_ROW || id == H_LIST || id == H_MSGS)
        {
            if (id >= H_ROW && hit_control(e.x, e.y) == id) activate(id, now);
            else if (s_page == 0 && s_focus == 1 && id == H_LIST)
            {
                s_focus = 0;
                app_keyboard_hide();
            }
            return 1;
        }
        if (in && hit_control(e.x, e.y) == id) activate(id, now);
        return 1;
    }
    case EV_POINTER_CANCEL:
    {
        s_press = H_NONE;
        s_press_in = 0;
        Scroller* sc = s_page == 0 ? &s_lsc : &s_msc;
        sc->dragging = 0;
        app_invalidate_all();
        return 1;
    }
    default:
        return 0;
    }
}

void on_open()
{
    if (!s_inited) init_state();
    uint32_t now = gui_now();
    s_press = H_NONE;
    s_press_in = 0;
    s_alert = 0;
    s_focus = 0;
    app_keyboard_hide();
    s_caret_on = 1;
    s_caret_t = now;
    s_pop_t0 = now - 1000;
    s_pop_prev = s_dots_prev = 0;
    s_lsc.dragging = s_msc.dragging = 0;
    refilter();
    list_update_scroll();
    if (s_page == 1)
    {
        s_pop_t0 = now;
        scroll_bottom();
    }
    app_invalidate_all();
}

void on_close()
{
    s_press = H_NONE;
}

int on_tick(uint32_t now)
{
    int changed = 0;
    /* canned replies */
    for (int i = 0; i < 4; ++i)
    {
        Reply& r = s_rep[i];
        if (!r.used) continue;
        if ((int32_t)(now - r.reply_at) >= 0)
        {
            add_msg(s_chat[r.chat], "Oke siap!", 0, r.ti);
            ui_copy(s_chat[r.chat].time, 10, r.ti);
            r.used = 0;
            if (r.chat == s_cur && s_page == 1)
            {
                s_pop_t0 = now;
                scroll_bottom();
            }
            else
                layout();
            app_invalidate_all();
            changed = 1;
        }
        else if (!s_typing_vis && r.chat == s_cur && s_page == 1 && (int32_t)(now - r.show_at) >= 0)
        {
            scroll_bottom();
            app_invalidate_all();
            changed = 1;
        }
    }
    /* caret blink */
    if (s_focus && (int32_t)(now - s_caret_t) >= 530)
    {
        s_caret_t = now;
        s_caret_on = !s_caret_on;
        app_invalidate(s_page == 0 ? ui_rect_q6(CSS(16), CSS(SEARCH_Y), CSS(688), CSS(52)) : ui_rect_q6(CSS(8), CSS(BAR_Y + 8), CSS(642), CSS(54)));
        changed = 1;
    }
    /* fade in of the bubbles / dialog */
    int popping = (int)(now - s_pop_t0) >= 0 && (int)(now - s_pop_t0) < 200 && s_page == 1;
    if (popping || s_pop_prev)
    {
        app_invalidate(ui_rect_q6(0, CSS(CHEAD_H), VWQ, CSS(BAR_Y - CHEAD_H)));
        changed = 1;
    }
    s_pop_prev = popping;
    if (s_alert && (int)(now - s_alert_t) < 200)
    {
        app_invalidate_all();
        changed = 1;
    }
    /* typing dots */
    if (s_page == 1 && s_typing_vis)
    {
        for (int i = 0; i < s_nitem; ++i)
            if (s_item[i].kind == 2) inv_q6(CSS(12), CSS(CHEAD_H) + s_item[i].y - s_msc.pos, s_item[i].w, s_item[i].h);
        changed = 1;
    }
    /* fling */
    if (scroller_tick(s_page == 0 ? &s_lsc : &s_msc, now))
    {
        app_invalidate_all();
        changed = 1;
    }
    return changed;
}
}   // namespace

const App app_messages = {"Pesan", on_open, on_close, paint, on_event, on_tick};

}   // namespace gui
