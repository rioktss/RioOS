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
 * Launcher: hosts the application window and animates it like openApp / closeApp / the navigation gesture of the reference
 * script: the window zooms out of its icon (520 ms), shrinks back into it (470 ms), follows the finger while the navigation bar
 * is dragged up and springs back (400 ms). The key frame offsets of the reference apply to the eased progress (that is how the
 * Web Animations API treats an effect level easing), so the same is done here.
 */

namespace gui {

namespace
{
struct Launcher
{
    int phase;
    int icon;
    const App* app;
    Tween tw;                   /* eased progress of the running transition */
    int tw_kind;                /* 0 none, 1 open, 2 close, 3 spring back */
    AppVis k[3];
    int off1;                   /* Q16 offset of the middle key frame */
    AppVis cur;
    int baked;                  /* the navigation gesture owns the window */
    int blur_on;
    int blur_timer;
    uint32_t blur_off_at;
    unsigned snap_serial;
    Rect dirty;
    int dirty_any;
    int close_req;
    int tick_changed;
};
Launcher L;

AppVis identity_vis()
{
    AppVis v;
    v.tx = v.ty = 0;
    v.sx = v.sy = Q16_ONE;
    v.rad = 0;
    v.op = Q16_ONE;
    return v;
}

/* the window squeezed into the 55 x 55 css px box of an icon (transform: translate3d(left, top, 0) scale(sx, sy)) */
AppVis icon_vis(int idx, int op)
{
    Rect b = icon_box_q6(idx);
    AppVis v;
    v.tx = b.x;
    v.ty = b.y;
    int sx = (int)(((long long)b.w << 16) / q6(GUI_VIEW_W));
    int sy = (int)(((long long)b.h << 16) / q6(GUI_VIEW_H));
    if (sx < 1311) sx = 1311;                    /* Math.max(.., .02) */
    if (sy < 1311) sy = 1311;
    v.sx = sx;
    v.sy = sy;
    int m = sx < sy ? sx : sy;
    v.rad = (int)(((long long)C6(14) << 16) / m);   /* the icon's border-radius 14px, in window space */
    v.op = op;
    return v;
}

AppVis lerp_vis(const AppVis& a, const AppVis& b, int f)
{
    AppVis v;
    v.tx = lerp_q16(a.tx, b.tx, f);
    v.ty = lerp_q16(a.ty, b.ty, f);
    v.sx = lerp_q16(a.sx, b.sx, f);
    v.sy = lerp_q16(a.sy, b.sy, f);
    v.rad = lerp_q16(a.rad, b.rad, f);
    v.op = lerp_q16(a.op, b.op, f);
    return v;
}

AppVis vis_eval(int e)
{
    AppVis v;
    if (L.off1 <= 0)
    {
        v = e <= 0 ? L.k[0] : lerp_vis(L.k[1], L.k[2], e);
    }
    else if (e <= L.off1)
        v = lerp_vis(L.k[0], L.k[1], (int)(((long long)e * 65536) / L.off1));
    else
        v = lerp_vis(L.k[1], L.k[2], (int)(((long long)(e - L.off1) * 65536) / (65536 - L.off1)));
    if (v.rad < 0) v.rad = 0;
    if (v.sx < 0) v.sx = 0;
    if (v.sy < 0) v.sy = 0;
    return v;
}

AppVis vis_now(uint32_t now)
{
    if (L.tw_kind) return vis_eval(tween_value(&L.tw, now));
    return L.cur;
}

Rect window_rect(const AppVis& v, int pad)
{
    int w = (int)(((long long)q6(GUI_VIEW_W) * v.sx) >> 16);
    int h = (int)(((long long)q6(GUI_VIEW_H) * v.sy) >> 16);
    int x0 = q6_floor(v.tx) - pad, y0 = q6_floor(v.ty) - pad;
    int x1 = q6_ceil(v.tx + w) + pad, y1 = q6_ceil(v.ty + h) + pad;
    return rect_make(x0, y0, x1 - x0, y1 - y0);
}

int vis_is_identity(const AppVis& v) { return v.tx == 0 && v.ty == 0 && v.sx == Q16_ONE && v.sy == Q16_ONE && v.rad == 0 && v.op >= Q16_ONE; }

void cleanup()
{
    const App* app = L.app;
    L.phase = LP_CLOSED;
    L.icon = -1;
    L.app = 0;
    L.tw_kind = 0;
    tween_stop(&L.tw);
    L.baked = 0;
    L.blur_on = 0;
    L.blur_timer = 0;
    L.dirty_any = 0;
    L.close_req = 0;
    L.tick_changed = 0;
    L.cur = identity_vis();
    g_scene.app_on = 0;
    g_scene.home_blur = 0;
    if (app && app->close) app->close();
    comp_home_snapshot_free();
}

void take_snapshot()
{
    comp_home_snapshot();
    L.snap_serial = manager_info_serial();
}

void start_tween(uint32_t now, int kind, int dur, int ease)
{
    tween_start(&L.tw, now, 0, Q16_ONE, dur, 0, ease);
    L.tw_kind = kind;
}

void spring_back(uint32_t now)
{
    L.k[0] = L.cur;
    L.k[1] = L.cur;
    L.k[2] = identity_vis();
    L.off1 = 0;
    start_tween(now, 3, 400, EASE_SPRING);
}
}   // namespace

void launcher_init()
{
    char* p = (char*)&L;
    for (unsigned i = 0; i < sizeof(L); ++i) p[i] = 0;
    L.icon = -1;
    L.cur = identity_vis();
    tween_stop(&L.tw);
}

int launcher_phase() { return L.phase; }
int launcher_active() { return L.phase != LP_CLOSED; }
int launcher_app_open() { return L.phase == LP_OPENING || L.phase == LP_OPEN; }
const App* launcher_app() { return L.app; }
int launcher_icon() { return L.icon; }
int launcher_blur_active() { return L.blur_on; }

Rect launcher_window_rect()
{
    if (L.phase == LP_CLOSED) return rect_make(0, 0, 0, 0);
    return rect_intersect(window_rect(L.cur, 0), VIEW_RECT);
}

int launcher_open(int icon_idx, uint32_t now)
{
    if (icon_idx < 0 || icon_idx >= NUM_ICONS) return 0;
    const App* app = k_icons[icon_idx].app;
    if (!app || !manager_phone_shown() || manager_loading()) return 0;
    if (L.phase == LP_OPENING || L.phase == LP_OPEN) return 0;
    int reversing = L.phase == LP_CLOSING && L.app == app;
    AppVis from;
    if (reversing)
        from = vis_now(now);
    else
    {
        if (L.phase == LP_CLOSING) cleanup();
        from = icon_vis(icon_idx, 0);
    }
    manager_finish_entrance();
    if (manager_cc_open() || manager_cc_progress() > 0) manager_cc_settle(0, 0, now);
    manager_home_fx_open(now);
    osk_reset();

    L.phase = LP_OPENING;
    L.icon = icon_idx;
    L.app = app;
    L.baked = 0;
    L.blur_on = 1;
    L.blur_timer = 0;
    if (!reversing)
    {
        take_snapshot();
        L.dirty_any = 0;
        if (app->open) app->open();
        if (app->paint)
        {
            Rect all = VIEW_RECT;
            app->paint(comp_win(), all);
            comp_win_painted(all);
        }
        L.dirty_any = 0;
    }
    L.close_req = 0;

    /* zoom from the icon to the full screen: opacity 0 -> .5 (at 18 %) -> 1 */
    AppVis mid = from;
    int half = Q16_ONE / 2;
    if (mid.op < half) mid.op = half;
    L.k[0] = from;
    L.k[1] = from;
    L.k[1].op = mid.op;
    L.k[2] = identity_vis();
    L.off1 = 11796;                                  /* .18 */
    L.cur = from;
    start_tween(now, 1, 520, EASE_IOS);
    g_scene.app_on = 1;
    g_scene.app = L.cur;
    g_scene.home_blur = 1;
    return 1;
}

void launcher_close(uint32_t now, int duration, int ease)
{
    if (!launcher_app_open() || L.icon < 0) return;
    AppVis from = vis_now(now);
    osk_reset();
    manager_home_fx_close(now, duration, L.icon);
    if (manager_info_serial() != L.snap_serial) take_snapshot();
    L.phase = LP_CLOSING;
    L.baked = 0;
    AppVis to = icon_vis(L.icon, 0);
    L.k[0] = from;
    L.k[1] = from;
    L.k[1].sx = (int)(((long long)from.sx * 62915) >> 16);       /* ... scale(.96) */
    L.k[1].sy = (int)(((long long)from.sy * 62915) >> 16);
    L.k[2] = to;
    L.off1 = 7864;                                               /* .12 */
    L.k[1].rad = lerp_q16(from.rad, to.rad, L.off1);             /* the border radius has no key frame at 12 % */
    L.cur = from;
    start_tween(now, 2, duration < 1 ? 1 : duration, ease);
    L.blur_on = 1;
    L.blur_timer = 1;
    L.blur_off_at = now + (uint32_t)((duration * 30) / 100);
}

void launcher_force_close()
{
    if (L.phase == LP_CLOSED) return;
    osk_reset();
    cleanup();
    manager_home_fx_clear();
}

void launcher_update(uint32_t now)
{
    Scene& s = g_scene;
    if (L.phase != LP_CLOSED && L.tw_kind)
    {
        L.cur = vis_eval(tween_value(&L.tw, now));
        if (tween_finished(&L.tw, now))
        {
            int kind = L.tw_kind;
            L.tw_kind = 0;
            if (kind == 1)
            {
                L.phase = LP_OPEN;
                L.cur = identity_vis();
            }
            else if (kind == 2)
                cleanup();
            else
                L.cur = identity_vis();
        }
    }
    if (L.blur_timer && (int)(now - L.blur_off_at) >= 0)
    {
        L.blur_on = 0;
        L.blur_timer = 0;
    }
    s.app_on = L.phase != LP_CLOSED;
    s.app = L.cur;
    s.home_blur = (L.blur_on && L.phase != LP_CLOSED) ? 1 : 0;
}

int launcher_tick(uint32_t now)
{
    L.tick_changed = 0;
    if (L.phase == LP_CLOSED || !L.app)
    {
        L.dirty_any = 0;        /* a repaint request that arrives after the app is gone must not keep the frame loop busy */
        L.close_req = 0;
        return 0;
    }
    if (L.close_req)
    {
        L.close_req = 0;
        if (launcher_app_open()) launcher_close(now, CLOSE_DEFAULT_MS, EASE_IOS);
    }
    const App* app = L.app;
    if (app->tick && app->tick(now)) L.tick_changed = 1;
    int painted = 0;
    if (L.dirty_any && L.phase != LP_CLOSED && L.app)
    {
        Rect r = L.dirty;
        L.dirty_any = 0;
        if (L.app->paint)
        {
            L.app->paint(comp_win(), r);
            comp_win_painted(r);
        }
        if (vis_is_identity(L.cur) && L.tw_kind == 0)
        {
            Rect sr = r;
            sr.y -= osk_pan();                          /* the window is panned up while the keyboard is up */
            comp_invalidate(sr);
        }
        else
            comp_invalidate(window_rect(L.cur, 1));
        painted = 1;
    }
    return painted;
}

void launcher_nav_begin(uint32_t now)
{
    if (!launcher_app_open()) return;
    L.cur = vis_now(now);
    L.tw_kind = 0;
    tween_stop(&L.tw);
    L.baked = 1;
    if (L.phase == LP_OPENING) L.phase = LP_OPEN;
}

void launcher_nav_move(int d_css_q6)
{
    if (!L.baked || !launcher_app_open() || d_css_q6 <= 0) return;
    osk_reset();                                        /* the window is being dragged away: no keyboard under it */
    /* p = min(d / 300, 1); ez = 1 - (1 - p)^2; scale = 1 - .22 ez */
    long long pq = ((long long)d_css_q6 * 65536) / (300 * 64);
    if (pq > Q16_ONE) pq = Q16_ONE;
    int p = (int)pq;
    int q = Q16_ONE - p;
    int ez = Q16_ONE - (int)(((long long)q * q) >> 16);
    int s = Q16_ONE - (int)(((long long)14418 * ez) >> 16);
    int one_minus_s = Q16_ONE - s;
    AppVis v;
    v.sx = v.sy = s;
    v.tx = (int)(((long long)q6(GUI_VIEW_W / 2) * one_minus_s) >> 16);
    v.ty = (int)(((long long)q6(GUI_VIEW_H / 2) * one_minus_s) >> 16) - (int)(((long long)C6(64) * ez) >> 16);
    v.rad = (int)(((long long)C6(40) * ez) >> 16);
    v.op = Q16_ONE - (int)(((long long)6554 * ez) >> 16);
    L.cur = v;
}

void launcher_nav_end(uint32_t now, int closing)
{
    if (!launcher_app_open()) return;
    if (closing)
        launcher_close(now, CLOSE_DEFAULT_MS, EASE_IOS);
    else if (L.baked)
        spring_back(now);
    L.baked = 0;
}

int launcher_event(const Event& e)
{
    if (!L.app || !L.app->event) return 0;
    return L.app->event(e);
}

int launcher_busy(uint32_t now)
{
    (void)now;
    return L.tw_kind != 0 || L.dirty_any || L.close_req || L.tick_changed;
}

/* ---- services for applications --------------------------------------------------------------------------------------------- */
void app_invalidate(const Rect& r)
{
    Rect c = rect_intersect(r, VIEW_RECT);
    if (rect_empty(c)) return;
    L.dirty = L.dirty_any ? rect_union(L.dirty, c) : c;
    L.dirty_any = 1;
}

void app_invalidate_all() { app_invalidate(VIEW_RECT); }

void app_request_close() { L.close_req = 1; }

}   // namespace gui
