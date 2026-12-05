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

/*
 * Input dispatch. The kernel's single input dispatcher queues raw pointer / key / wheel events here (gui_input_*); once per
 * frame they are turned into the gestures of the RioOS V3 reference (script.js): swipe up on the lock screen, pull the control
 * centre down from the top edge, double tap on the home screen to lock, tap an icon, drag the navigation pill. Every gesture
 * has one owner for its whole life (like the touch target of a touch event): the lock screen, the navigation bar, or a "surface"
 * (home screen, control centre or application window).
 *
 * Pointer positions are viewport pixels (0..511, 0..767) obtained from the raw 0..32767 tablet range through the physical frame
 * buffer and the letterbox offset of the compositor. Distances of the reference are css px, so thresholds convert with 45/32 and
 * velocities are css px per ms in Q10.
 */

namespace gui {

namespace
{
enum { QE_PTR = 0, QE_SCROLL, QE_KEY };
enum { PK_MOVE = 0, PK_DOWN, PK_UP };

struct QEv
{
    int type;
    int a, b, c;
    uint32_t t;
};

const int QN = 128;
QEv g_q[QN];
int g_qh, g_qn;
int g_enq_pressed;

enum Owner { OWN_NONE = 0, OWN_LOCK, OWN_NAV, OWN_SURF, OWN_OSK, OWN_RING };
enum SurfKind { SK_HOME = 0, SK_CC, SK_APP };

struct Gesture
{
    int owner;
    int kind;
    int x0, y0;
    int last_y;
    uint32_t last_t;
    int vel;                    /* css px per ms, Q10 (positive = moving down; for the navigation bar positive = up) */
    int moved, dragging, pinned, baked, fwd;
    int icon;
    int edge;                   /* css px */
    int press;                  /* lock screen button */
};
Gesture G;
int g_px, g_py;                 /* last pointer position (viewport px) */
uint32_t g_last_tap;

/* (1 - p)^1.7 for p = i / 64, Q16 */
const int k_pow17[65] = {65536, 63805, 62093, 60400, 58726, 57072, 55437, 53822, 52227, 50651, 49096, 47560, 46045, 44550, 43075, 41621, 40187,
                         38774, 37382, 36011, 34661, 33333, 32026, 30740, 29477, 28235, 27015, 25818, 24643, 23490, 22361, 21254, 20171, 19111,
                         18075, 17063, 16075, 15111, 14172, 13258, 12369, 11506, 10668, 9857,  9072,  8315,  7585,  6882,  6208,  5563,  4948,
                         4362,  3807,  3284,  2792,  2334,  1911,  1523,  1172,  859,   588,   361,   181,   56,    0};

int pow17(int p)
{
    p = clampi(p, 0, Q16_ONE);
    int i = p >> 10, f = p & 1023;
    int a = k_pow17[i], b = k_pow17[i < 64 ? i + 1 : 64];
    return a + (int)(((long long)(b - a) * f) >> 10);
}

int p2c(int v) { return v >= 0 ? GUI_P2L(v) : -GUI_P2L(-v); }          /* viewport px -> css px */

int vel_of(int dy_vp, uint32_t dt)
{
    if (dt < 1) dt = 1;
    return (int)(((long long)dy_vp * 1440) / (long long)dt);
}

int fresh_vel(uint32_t t)
{
    return (int)(t - G.last_t) > 120 ? 0 : G.vel;
}

void forward(int type, int x, int y, uint32_t t)
{
    Event e;
    e.type = type;
    e.x = x;
    e.y = y + osk_pan();                    /* the window is panned up while the keyboard is up: window coordinates */
    e.key = 0;
    e.scroll = 0;
    e.time = t;
    launcher_event(e);
}

int cc_hit(int vx, int vy)
{
    if (vx < 0 || vx >= GUI_VIEW_W) return 0;
    int p = manager_cc_progress();
    if (p <= 0) return 0;
    long long vis_q6 = ((long long)cc_height_q6() * p) >> 16;
    return (long long)vy * 64 < vis_q6;
}

int icon_at(int vx, int vy)
{
    int px = vx * 64 + 32, py = vy * 64 + 32;
    for (int i = 0; i < NUM_ICONS; ++i)
    {
        Rect b = icon_box_q6(i);
        if (px >= b.x && px < b.x + b.w && py >= b.y && py < b.y + b.h) return i;
    }
    return -1;
}

void push(int type, int a, int b, int c, uint32_t t)
{
    if (type == QE_PTR && c == PK_MOVE && g_qn > 0)
    {
        QEv& last = g_q[(g_qh + g_qn - 1) % QN];
        if (last.type == QE_PTR && last.c == PK_MOVE)
        {
            last.a = a;
            last.b = b;
            last.t = t;
            return;
        }
    }
    if (g_qn >= QN) return;
    QEv& e = g_q[(g_qh + g_qn) % QN];
    e.type = type;
    e.a = a;
    e.b = b;
    e.c = c;
    e.t = t;
    ++g_qn;
}

/* the part of the control centre drag shared by move and up */
void cc_pin(Gesture& g, uint32_t t)
{
    if (g.pinned) return;
    g.pinned = 1;
    manager_cc_pin();
    if (g.kind == SK_APP && g.fwd)
    {
        g.fwd = 0;
        forward(EV_POINTER_CANCEL, g_px, g_py, t);        /* the system took the gesture */
    }
}

/* ---- pointer down ------------------------------------------------------------------------------------------------------ */
void on_down(int vx, int vy, uint32_t t)
{
    G.owner = OWN_NONE;
    if (ringer_active())
    {
        /* the alarm screen is above everything and keeps the input to itself */
        if (vx < 0 || vx >= GUI_VIEW_W || vy < 0 || vy >= GUI_VIEW_H) return;
        G.owner = OWN_RING;
        G.press = ringer_button_at(vx, vy);
        ringer_press(G.press);
        return;
    }
    if (manager_loading()) return;
    if (vx < 0 || vx >= GUI_VIEW_W || vy < 0 || vy >= GUI_VIEW_H) return;      /* letterbox */
    G.x0 = vx;
    G.y0 = vy;
    G.last_y = vy;
    G.last_t = t;
    G.vel = 0;
    G.moved = G.dragging = G.pinned = G.baked = G.fwd = 0;
    G.icon = -1;
    G.press = 0;
    G.edge = launcher_app_open() ? EDGE_APP_CSS : EDGE_HOME_CSS;

    if (manager_phone_shown() && vy >= nav_hit_rect().y)
    {
        G.owner = OWN_NAV;
        manager_nav_press(1, t);
        if (launcher_app_open())
        {
            launcher_nav_begin(t);
            G.baked = 1;
        }
        return;
    }
    if (manager_lock_visible() && !manager_lock_busy())
    {
        G.owner = OWN_LOCK;
        manager_lock_grab(t);
        G.press = lock_button_at(vx, vy);
        manager_lock_press(G.press);
        return;
    }
    if (cc_hit(vx, vy))
    {
        G.owner = OWN_SURF;
        G.kind = SK_CC;
        return;
    }
    if (launcher_app_open() && osk_hit(vx, vy))
    {
        G.owner = OWN_OSK;
        osk_pointer(EV_POINTER_DOWN, vx, vy, t);
        return;
    }
    if (launcher_active() && rect_contains(launcher_window_rect(), vx, vy))
    {
        G.owner = OWN_SURF;
        G.kind = SK_APP;
        if (launcher_app_open())
        {
            G.fwd = 1;
            forward(EV_POINTER_DOWN, vx, vy, t);
        }
        return;
    }
    if (manager_phone_shown())
    {
        G.owner = OWN_SURF;
        G.kind = SK_HOME;
        manager_finish_entrance();
        if (!launcher_app_open())
        {
            G.icon = icon_at(vx, vy);
            if (G.icon >= 0) manager_icon_press(G.icon, 1, t);
        }
    }
}

/* ---- pointer move ------------------------------------------------------------------------------------------------------ */
void on_move(int vx, int vy, uint32_t t)
{
    if (G.owner == OWN_NONE) return;
    uint32_t dt = t - G.last_t;
    if (G.owner == OWN_RING)
    {
        ringer_press(ringer_button_at(vx, vy) == G.press ? G.press : 0);
        return;
    }
    if (G.owner == OWN_OSK)
    {
        osk_pointer(EV_POINTER_MOVE, vx, vy, t);
        return;
    }
    if (G.owner == OWN_LOCK)
    {
        G.vel = vel_of(vy - G.last_y, dt);
        G.last_y = vy;
        G.last_t = t;
        int dy = vy - G.y0, dyc = p2c(dy);
        if (!G.dragging && absi(dyc) > 6) G.dragging = 1;
        if (!G.dragging) return;
        if (!manager_peeking() && dyc < -24 && !manager_phone_shown()) manager_peek(t);
        int ty = dy < 0 ? dy : dy * 35 / 100;                  /* rubber band downwards */
        manager_lock_drag(q6(ty), clampi(255 + dyc * 255 / 800, 115, 255));
        return;
    }
    if (G.owner == OWN_NAV)
    {
        G.vel = vel_of(G.last_y - vy, dt);
        G.last_y = vy;
        G.last_t = t;
        if (!launcher_app_open()) return;
        int d = G.y0 - vy;
        if (d <= 0) return;
        if (p2c(d) > 4) G.moved = 1;
        launcher_nav_move(d * 90);                              /* css px in Q6: 45 / 32 * 64 */
        return;
    }
    /* surface */
    G.vel = vel_of(vy - G.last_y, dt);
    G.last_y = vy;
    G.last_t = t;
    int dy = vy - G.y0, dyc = p2c(dy), dxc = p2c(vx - G.x0);
    if (absi(dyc) > 8 || absi(dxc) > 8) G.moved = 1;
    if (!manager_phone_shown()) return;
    if (!manager_cc_open() && p2c(G.y0) < G.edge && dyc > 0)
    {
        cc_pin(G, t);
        int p = (int)(((long long)dyc * 65536) / 240);
        if (p > Q16_ONE) p = Q16_ONE;
        manager_cc_drag(Q16_ONE - pow17(p));                    /* origin like resistance: 1 - (1 - p)^1.7 */
    }
    else if (manager_cc_open() && dyc < 0)
    {
        cc_pin(G, t);
        manager_cc_drag(Q16_ONE + (int)(((long long)dyc * 65536) / 240));
    }
    if (G.kind == SK_APP && G.fwd && !G.pinned) forward(EV_POINTER_MOVE, vx, vy, t);
}

void release_icon(uint32_t t)
{
    if (G.icon >= 0)
    {
        manager_icon_press(G.icon, 0, t);
    }
}

/* ---- pointer up -------------------------------------------------------------------------------------------------------- */
void on_up(int vx, int vy, uint32_t t)
{
    int owner = G.owner;
    G.owner = OWN_NONE;
    if (owner == OWN_NONE) return;
    if (owner == OWN_RING)
    {
        int btn = ringer_button_at(vx, vy);
        ringer_press(0);
        if (btn && btn == G.press) ringer_release(btn, t);
        return;
    }
    if (owner == OWN_OSK)
    {
        osk_pointer(EV_POINTER_UP, vx, vy, t);
        return;
    }
    if (owner == OWN_LOCK)
    {
        int dyc = p2c(vy - G.y0);
        int vel = fresh_vel(t);
        manager_lock_press(0);
        if (dyc < -90 || (dyc < -30 && vel < -563))             /* velocity -.55 css px / ms */
            manager_unlock(t);
        else
            manager_lock_back(t);
        return;
    }
    if (owner == OWN_NAV)
    {
        manager_nav_press(0, t);
        if (!launcher_app_open()) return;
        int d = G.y0 - vy;
        int vel = fresh_vel(t);                                 /* positive = up */
        int closing = G.moved && (p2c(d) > 55 || vel > 512);
        launcher_nav_end(t, closing);
        return;
    }
    int dyc = p2c(vy - G.y0);
    int vel = fresh_vel(t);
    if (G.pinned)
    {
        release_icon(t);
        if (!manager_cc_open() && p2c(G.y0) < G.edge && dyc > 0)
            manager_cc_settle(dyc > 100 || vel > 614, 0, t);
        else if (manager_cc_open() && dyc < 0)
            manager_cc_settle(!(-dyc > 100 || vel < -614), 0, t);
        else
            manager_cc_settle(manager_cc_open(), 0, t);
        return;
    }
    if (G.kind == SK_APP && G.fwd) forward(EV_POINTER_UP, vx, vy, t);
    release_icon(t);
    if (G.moved) return;
    if (G.kind != SK_HOME || !manager_phone_shown() || launcher_app_open() || manager_cc_open()) return;
    if (G.icon >= 0)
    {
        launcher_open(G.icon, t);
        g_last_tap = 0;
        return;
    }
    /* double tap on an empty place locks the phone */
    if ((uint32_t)(t - g_last_tap) < 300u && g_last_tap != 0)
    {
        g_last_tap = 0;
        manager_lock_phone(t);
    }
    else
        g_last_tap = t ? t : 1;
}

void on_cancel(uint32_t t)
{
    int owner = G.owner;
    G.owner = OWN_NONE;
    if (owner == OWN_RING)
        ringer_press(0);
    else if (owner == OWN_OSK)
        osk_pointer(EV_POINTER_CANCEL, g_px, g_py, t);
    else if (owner == OWN_LOCK)
    {
        manager_lock_press(0);
        manager_lock_back(t);
    }
    else if (owner == OWN_NAV)
    {
        manager_nav_press(0, t);
        if (G.baked && launcher_app_open()) launcher_nav_end(t, 0);
    }
    else if (owner == OWN_SURF)
    {
        if (G.pinned) manager_cc_settle(manager_cc_open(), 0, t);
        if (G.kind == SK_APP && G.fwd) forward(EV_POINTER_CANCEL, g_px, g_py, t);
        release_icon(t);
    }
}

void on_key(int key, uint32_t t)
{
    if (ringer_active())
    {
        ringer_key(key, t);
        return;
    }
    if (manager_loading()) return;
    if (manager_lock_visible())
    {
        if (!manager_lock_busy() && (key == KEY_ENTER || key == ' ' || key == KEY_UP)) manager_unlock(t);
        return;
    }
    if (launcher_app_open())
    {
        Event e;
        e.type = EV_KEY;
        e.x = g_px;
        e.y = g_py + osk_pan();
        e.key = key;
        e.scroll = 0;
        e.time = t;
        int used = launcher_event(e);
        if (!used && key == KEY_ESC) launcher_close(t, CLOSE_DEFAULT_MS, EASE_IOS);
        return;
    }
    if (key == KEY_ESC && manager_cc_open()) manager_cc_settle(0, 0, t);
}

void on_scroll(int delta, uint32_t t)
{
    if (ringer_active()) return;
    if (manager_loading() || !launcher_app_open() || manager_lock_visible()) return;
    Event e;
    e.type = EV_SCROLL;
    e.x = g_px;
    e.y = g_py + osk_pan();
    e.key = 0;
    e.scroll = delta;
    e.time = t;
    launcher_event(e);
}
}   // namespace

void event_init()
{
    g_qh = g_qn = 0;
    g_enq_pressed = 0;
    char* p = (char*)&G;
    for (unsigned i = 0; i < sizeof(G); ++i) p[i] = 0;
    g_px = g_py = 0;
    g_last_tap = 0;
}

void event_push_pointer(int raw_x, int raw_y, int pressed, uint32_t now)
{
    pressed = pressed ? 1 : 0;
    int kind = PK_MOVE;
    if (pressed && !g_enq_pressed)
        kind = PK_DOWN;
    else if (!pressed && g_enq_pressed)
        kind = PK_UP;
    g_enq_pressed = pressed;
    push(QE_PTR, clampi(raw_x, 0, 32767), clampi(raw_y, 0, 32767), kind, now);
}

void event_push_scroll(int delta, uint32_t now) { push(QE_SCROLL, delta, 0, 0, now); }
void event_push_key(int key, uint32_t now) { push(QE_KEY, key, 0, 0, now); }

void event_frame(uint32_t now)
{
    manager_begin(now);
    int fw = 0, fh = 0;
    comp_phys_size(&fw, &fh);
    while (g_qn > 0)
    {
        QEv e = g_q[g_qh];
        g_qh = (g_qh + 1) % QN;
        --g_qn;
        if (e.type == QE_PTR)
        {
            int px = (int)(((long long)e.a * fw) >> 15), py = (int)(((long long)e.b * fh) >> 15);
            int vx, vy;
            comp_phys_to_view(px, py, &vx, &vy);
            g_px = vx;
            g_py = vy;
            if (e.c == PK_DOWN)
                on_down(vx, vy, e.t);
            else if (e.c == PK_UP)
                on_up(vx, vy, e.t);
            else if (G.owner != OWN_NONE)
                on_move(vx, vy, e.t);
        }
        else if (e.type == QE_SCROLL)
            on_scroll(e.a, e.t);
        else
            on_key(e.a, e.t);
    }
}

void events_reset()
{
    if (G.owner != OWN_NONE) on_cancel(gui_now());
    g_qh = g_qn = 0;
    g_enq_pressed = 0;
}

int event_busy() { return G.owner != OWN_NONE || g_qn > 0; }

}   // namespace gui
