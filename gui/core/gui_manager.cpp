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
 * Screen manager: the state machine of the RioOS V3 shell (loading -> lock screen -> home screen -> applications) and every
 * animation that is not the application window itself. All durations, delays and easing curves are the ones of the reference
 * script (script.js: homeEntrance, lockPhone, unlockPhone, lockBack, settleCC, ...). Each animated value is a Tween; the
 * manager evaluates them with the frame clock and writes the result into g_scene, the compositor does the drawing.
 */

namespace gui {

namespace
{
const int LOAD_SHOW_MS = 2500;
const int LOAD_FADE_MS = 650;

enum LockKind
{
    LK_NONE = 0,
    LK_DROP,                /* the lock screen falls back into place (lockPhone) */
    LK_BACK,                /* the lock screen springs back after an unfinished swipe */
    LK_LIFT                 /* the lock screen leaves upwards (unlockPhone) */
};

const int ICON_PRESS_Q16 = 58982;          /* .90 */
const int ENTRANCE_MS = 1135;              /* last icon: delay 110 + 45 * 9 + 620 ms */

struct Mgr
{
    uint32_t now;
    uint32_t boot_t0;
    int loading;
    Tween logo_s, logo_o, fade;
    /* lock screen */
    int lock_vis;
    int lock_kind;
    int lock_press;
    Tween lk_ty, lk_op;
    /* home screen */
    int phone_shown;
    int peeking;
    int hide_pending;
    uint32_t hide_at;
    Tween ph_scale, ph_op;         /* bloom / absorb of the whole home layer */
    int ent_active;
    uint32_t ent_t0;
    Tween grid_tw, dock_tw, dscale_tw;
    int back_icon;
    Tween back_tw;
    Tween press_tw[NUM_ICONS];
    /* control centre */
    int cc_open;
    Tween cc_tw;
    /* navigation bar */
    int nav_active;
    Tween nav_pill_tw;
    unsigned info_serial;
};

Mgr M;

void hold(Tween* t, int v)
{
    t->active = 0;
    t->t0 = 0;
    t->delay = 0;
    t->dur = 1;
    t->ease = EASE_LINEAR;
    t->from = t->to = v;
}

int val(const Tween& t) { return tween_value(&t, M.now); }
int run(const Tween& t) { return tween_running(&t, M.now); }

void hide_phone()
{
    M.phone_shown = 0;
    M.hide_pending = 0;
}

void home_fx_reset_values()
{
    hold(&M.ph_scale, Q16_ONE);
    hold(&M.ph_op, 255);
    int home_shown_value = launcher_app_open() ? 0 : 255;
    hold(&M.grid_tw, home_shown_value);
    hold(&M.dock_tw, home_shown_value);
    hold(&M.dscale_tw, Q16_ONE);
    M.back_icon = -1;
}

void home_entrance(int light, uint32_t now)
{
    manager_home_fx_clear();
    manager_finish_entrance();
    if (light)
    {
        /* the home screen is already visible behind the lock screen: a small settle only */
        tween_start(&M.ph_scale, now, 66847, Q16_ONE, 420, 0, EASE_IOS);       /* scale 1.02 -> 1 */
        tween_start(&M.ph_op, now, 240, 255, 420, 0, EASE_IOS);                /* opacity .94 -> 1 */
        return;
    }
    tween_start(&M.ph_scale, now, 69140, Q16_ONE, 580, 0, EASE_IOS);          /* scale 1.055 -> 1 */
    tween_start(&M.ph_op, now, 0, 255, 580, 0, EASE_IOS);
    M.ent_active = 1;
    M.ent_t0 = now;
}

int clamp255(int v) { return clampi(v, 0, 255); }
}   // namespace

/* ---- lifecycle --------------------------------------------------------------------------------------------------------- */
void manager_init(uint32_t now)
{
    char* p = (char*)&M;
    for (unsigned i = 0; i < sizeof(M); ++i) p[i] = 0;
    M.now = now;
    M.boot_t0 = now;
    M.loading = 1;
    tween_start(&M.logo_s, now, 55706, Q16_ONE, 900, 0, EASE_IOS);           /* fadeInScale .9s: scale .85 -> 1, opacity 0 -> 1 */
    tween_start(&M.logo_o, now, 0, Q16_ONE, 900, 0, EASE_IOS);
    tween_start(&M.fade, now, 255, 0, LOAD_FADE_MS, LOAD_SHOW_MS, EASE_OUT);    /* the page fades the loading screen out after 2.5 s */
    M.lock_vis = 1;
    hold(&M.lk_ty, 0);
    hold(&M.lk_op, 255);
    hold(&M.cc_tw, 0);
    hold(&M.nav_pill_tw, 0);
    for (int i = 0; i < NUM_ICONS; ++i) hold(&M.press_tw[i], Q16_ONE);
    hold(&M.back_tw, 0);
    home_fx_reset_values();
    scene_reset(&g_scene);
    g_scene.loading = 1;
    g_scene.loading_op = 255;
    g_scene.lock_on = 1;
}

void manager_begin(uint32_t now) { M.now = now; }

void manager_update(uint32_t now)
{
    M.now = now;
    Scene& s = g_scene;

    /* loading overlay */
    if (M.loading)
    {
        s.loading = 1;
        s.loading_op = clamp255(val(M.fade));
        s.logo_scale = val(M.logo_s);
        s.logo_op = clampi(val(M.logo_o), 0, Q16_ONE);
        s.spin = (int)((((now - M.boot_t0) % 1000u) * 65536u) / 1000u);
        if (tween_finished(&M.fade, now))
        {
            M.loading = 0;
            s.loading = 0;
            s.loading_op = 0;
            loading_free();
        }
    }

    /* lock screen */
    s.lock_on = M.lock_vis;
    s.lock_ty = val(M.lk_ty);
    s.lock_op = clamp255(val(M.lk_op));
    s.lock_press = M.lock_press;
    if (M.lock_kind != LK_NONE && tween_finished(&M.lk_ty, now))
    {
        tween_finished(&M.lk_op, now);
        int kind = M.lock_kind;
        M.lock_kind = LK_NONE;
        if (kind == LK_BACK)
        {
            if (M.peeking)
            {
                hide_phone();
                M.peeking = 0;
            }
        }
        else if (kind == LK_LIFT)
        {
            M.lock_vis = 0;
            hold(&M.lk_ty, 0);
            hold(&M.lk_op, 255);
            s.lock_on = 0;
            s.lock_ty = 0;
            s.lock_op = 255;
            M.lock_press = 0;
            s.lock_press = 0;
        }
        s.lock_ty = val(M.lk_ty);
        s.lock_op = clamp255(val(M.lk_op));
    }
    if (M.hide_pending && (int)(now - M.hide_at) >= 0) hide_phone();

    /* home screen */
    s.home_on = M.phone_shown;
    s.nav_on = M.phone_shown;
    s.home_scale = val(M.ph_scale);
    s.home_op = clamp255(val(M.ph_op));

    int ent_ty[NUM_ICONS], ent_sc[NUM_ICONS], ent_op[NUM_ICONS];
    int dock_ent_ty = 0, dock_ent_op = 255, nav_ent_op = 255;
    for (int i = 0; i < NUM_ICONS; ++i)
    {
        ent_ty[i] = 0;
        ent_sc[i] = Q16_ONE;
        ent_op[i] = 255;
    }
    if (M.ent_active)
    {
        int el0 = (int)(now - M.ent_t0);
        for (int i = 0; i < NUM_ICONS; ++i)
        {
            int el = el0 - (110 + 45 * i);
            if (el <= 0)
            {
                ent_ty[i] = C6(34);
                ent_sc[i] = 29491;                                              /* scale .45 */
                ent_op[i] = 0;
            }
            else if (el < 620)
            {
                int e = ease_apply(EASE_SPRING, (int)(((long long)el * 65536) / 620));
                ent_ty[i] = lerp_q16(C6(34), 0, e);
                ent_sc[i] = lerp_q16(29491, Q16_ONE, e);
                ent_op[i] = clamp255(lerp_q16(0, 255, e));
            }
        }
        int el = el0 - 300;
        if (el <= 0)
        {
            dock_ent_ty = C6(48);
            dock_ent_op = 0;
        }
        else if (el < 660)
        {
            int e = ease_apply(EASE_IOS, (int)(((long long)el * 65536) / 660));
            dock_ent_ty = lerp_q16(C6(48), 0, e);
            dock_ent_op = clamp255(lerp_q16(0, 255, e));
        }
        el = el0 - 240;
        if (el <= 0)
            nav_ent_op = 0;
        else if (el < 320)
            nav_ent_op = clamp255(lerp_q16(0, 255, ease_apply(EASE_CSS_OUT, (int)(((long long)el * 65536) / 320))));
        if (el0 >= ENTRANCE_MS) M.ent_active = 0;
    }
    int back_sc = Q16_ONE, back_op = 255;
    if (M.back_icon >= 0)
    {
        /* the icon the window returns to: invisible until 45 % of the eased progress, then it fades and grows back in */
        int e = val(M.back_tw);
        if (e < 29491)
        {
            back_op = 0;
            back_sc = ICON_PRESS_Q16;
        }
        else if (e < Q16_ONE)
        {
            int f = (int)(((long long)(e - 29491) * 65536) / (Q16_ONE - 29491));
            back_op = clamp255(lerp_q16(0, 255, f));
            back_sc = lerp_q16(ICON_PRESS_Q16, Q16_ONE, f);
        }
        if (tween_finished(&M.back_tw, now)) M.back_icon = -1;
    }
    for (int i = 0; i < NUM_ICONS; ++i)
    {
        int sc = (int)(((long long)ent_sc[i] * val(M.press_tw[i])) >> 16);
        int op = ent_op[i];
        if (i == M.back_icon)
        {
            sc = (int)(((long long)sc * back_sc) >> 16);
            op = op * back_op / 255;
        }
        s.icon_scale[i] = sc;
        s.icon_op[i] = op;
        s.icon_ty[i] = ent_ty[i];
    }
    s.grid_op = clamp255(val(M.grid_tw));
    s.dock_op = clamp255(val(M.dock_tw)) * dock_ent_op / 255;
    s.dock_scale = val(M.dscale_tw);
    s.dock_ty = dock_ent_ty;

    /* control centre */
    s.cc_p = clampi(val(M.cc_tw), 0, Q16_ONE);
    tween_finished(&M.cc_tw, now);

    /* navigation bar */
    s.nav_active = M.nav_active;
    s.nav_pill = clampi(val(M.nav_pill_tw), 0, Q16_ONE);
    s.nav_op = nav_ent_op;
}

int manager_busy(uint32_t now)
{
    (void)now;
    if (M.loading || M.ent_active || M.hide_pending || M.lock_kind != LK_NONE) return 1;
    if (run(M.ph_scale) || run(M.ph_op) || run(M.grid_tw) || run(M.dock_tw) || run(M.dscale_tw) || run(M.back_tw) || run(M.cc_tw) ||
        run(M.nav_pill_tw))
        return 1;
    for (int i = 0; i < NUM_ICONS; ++i)
        if (run(M.press_tw[i])) return 1;
    return 0;
}

int manager_screen()
{
    if (M.loading) return SCR_LOADING;
    switch (launcher_phase())
    {
    case LP_OPENING:
        return SCR_OPENING;
    case LP_OPEN:
        return SCR_APP;
    case LP_CLOSING:
        return SCR_CLOSING;
    default:
        break;
    }
    if (M.lock_vis && M.lock_kind != LK_LIFT) return SCR_LOCK;
    return SCR_HOME;
}

int manager_loading() { return M.loading; }
void manager_info_changed() { ++M.info_serial; }
unsigned manager_info_serial() { return M.info_serial; }

/* ---- lock screen ------------------------------------------------------------------------------------------------------ */
int manager_lock_visible() { return M.lock_vis; }
int manager_lock_busy() { return M.lock_vis && (M.lock_kind == LK_BACK || M.lock_kind == LK_LIFT); }

void manager_lock_grab(uint32_t now)
{
    M.now = now;
    int ty = val(M.lk_ty), op = val(M.lk_op);
    hold(&M.lk_ty, ty);
    hold(&M.lk_op, op);
    M.lock_kind = LK_NONE;
}

void manager_lock_drag(int ty_q6, int op255)
{
    hold(&M.lk_ty, ty_q6);
    hold(&M.lk_op, clamp255(op255));
}

void manager_lock_back(uint32_t now)
{
    M.now = now;
    int ty = val(M.lk_ty), op = val(M.lk_op);
    if (ty == 0 && op >= 255)
    {
        hold(&M.lk_ty, 0);
        hold(&M.lk_op, 255);
        M.lock_kind = LK_NONE;
        if (M.peeking)
        {
            hide_phone();
            M.peeking = 0;
        }
        return;
    }
    tween_start(&M.lk_ty, now, ty, 0, 430, 0, EASE_SPRING);
    tween_start(&M.lk_op, now, op, 255, 430, 0, EASE_SPRING);
    M.lock_kind = LK_BACK;
}

void manager_unlock(uint32_t now)
{
    M.now = now;
    if (!M.lock_vis || M.lock_kind == LK_LIFT) return;
    int was_peek = M.peeking;
    M.peeking = 0;
    M.hide_pending = 0;
    if (launcher_phase() == LP_CLOSING) launcher_force_close();
    if (!M.phone_shown) manager_show_phone(0, now);
    home_entrance(was_peek, now);
    int ty = val(M.lk_ty), op = val(M.lk_op);
    tween_start(&M.lk_ty, now, ty, -q6(GUI_VIEW_H), 450, 0, EASE_IOS);       /* translate3d(0, -100%, 0) */
    tween_start(&M.lk_op, now, op, 51, 450, 0, EASE_IOS);                    /* opacity .2 */
    M.lock_kind = LK_LIFT;
    M.lock_press = 0;
}

void manager_lock_phone(uint32_t now)
{
    M.now = now;
    if (!M.phone_shown || M.loading) return;
    M.peeking = 0;
    if (M.cc_open || val(M.cc_tw) > 0) manager_cc_settle(0, 0, now);
    int had_app = launcher_app_open();
    manager_finish_entrance();
    manager_home_fx_clear();
    if (had_app) launcher_close(now, 320, EASE_CLOSE);
    M.lock_vis = 1;
    M.lock_press = 0;
    tween_start(&M.lk_ty, now, -(q6(GUI_VIEW_H) * 6 / 100), 0, 380, 0, EASE_IOS);   /* from translate3d(0, -6%, 0) */
    tween_start(&M.lk_op, now, 0, 255, 380, 0, EASE_IOS);
    M.lock_kind = LK_DROP;
    /* the home screen is absorbed into the background */
    tween_start(&M.ph_scale, now, Q16_ONE, 57672, 430, 0, EASE_CLOSE);                 /* scale 1 -> .88 */
    tween_start(&M.ph_op, now, 255, 0, 430, 0, EASE_CLOSE);
    M.hide_pending = 1;
    M.hide_at = now + (uint32_t)(had_app ? 440 : 380);
}

void manager_lock_press(int which) { M.lock_press = which; }

/* ---- home screen ------------------------------------------------------------------------------------------------------ */
int manager_phone_shown() { return M.phone_shown; }
int manager_peeking() { return M.peeking; }

void manager_show_phone(int with_entrance, uint32_t now)
{
    M.now = now;
    M.phone_shown = 1;
    M.hide_pending = 0;
    M.back_icon = -1;
    for (int i = 0; i < NUM_ICONS; ++i) hold(&M.press_tw[i], Q16_ONE);
    if (with_entrance) home_entrance(0, now);
}

void manager_peek(uint32_t now)
{
    if (M.phone_shown) return;
    manager_show_phone(0, now);
    M.peeking = 1;
}

void manager_finish_entrance()
{
    M.ent_active = 0;
    if (M.ph_scale.active && M.ph_scale.to == Q16_ONE) hold(&M.ph_scale, Q16_ONE);
    if (M.ph_op.active && M.ph_op.to == 255) hold(&M.ph_op, 255);
}

void manager_icon_press(int idx, int pressed, uint32_t now)
{
    M.now = now;
    if (idx < 0 || idx >= NUM_ICONS) return;
    int cur = val(M.press_tw[idx]);
    tween_start(&M.press_tw[idx], now, cur, pressed ? ICON_PRESS_Q16 : Q16_ONE, 200, 0, EASE_IOS);
}

void manager_home_fx_clear() { home_fx_reset_values(); }

void manager_home_fx_open(uint32_t now)
{
    M.now = now;
    int g0 = clamp255(val(M.grid_tw)), d0 = clamp255(val(M.dock_tw));
    home_fx_reset_values();
    tween_start(&M.grid_tw, now, g0, 0, 420, 0, EASE_OUT);
    tween_start(&M.dock_tw, now, d0, 0, 420, 0, EASE_OUT);
    tween_start(&M.dscale_tw, now, Q16_ONE, 61604, 420, 0, EASE_OUT);          /* dock scale .94 */
}

void manager_home_fx_close(uint32_t now, int duration, int icon_idx)
{
    M.now = now;
    int g0 = clamp255(val(M.grid_tw)), d0 = clamp255(val(M.dock_tw));
    home_fx_reset_values();
    int dur = duration < 420 ? duration : 420;
    tween_start(&M.grid_tw, now, g0, 255, dur, 0, EASE_OUT);
    tween_start(&M.dock_tw, now, d0, 255, dur, 0, EASE_OUT);
    M.back_icon = icon_idx;
    tween_start(&M.back_tw, now, 0, Q16_ONE, duration, 0, EASE_OUT);
}

/* ---- control centre --------------------------------------------------------------------------------------------------- */
int manager_cc_open() { return M.cc_open; }
int manager_cc_progress() { return clampi(val(M.cc_tw), 0, Q16_ONE); }

void manager_cc_pin() { hold(&M.cc_tw, clampi(val(M.cc_tw), 0, Q16_ONE)); }

void manager_cc_drag(int p_q16) { hold(&M.cc_tw, clampi(p_q16, 0, Q16_ONE)); }

void manager_cc_settle(int open, int instant, uint32_t now)
{
    M.now = now;
    int p0 = clampi(val(M.cc_tw), 0, Q16_ONE);
    M.cc_open = open ? 1 : 0;
    int to = open ? Q16_ONE : 0;
    if (instant)
    {
        hold(&M.cc_tw, to);
        return;
    }
    if (p0 == to)
    {
        hold(&M.cc_tw, to);
        return;
    }
    tween_start(&M.cc_tw, now, p0, to, open ? 430 : 340, 0, open ? EASE_IOS : EASE_CLOSE);
}

/* ---- navigation bar --------------------------------------------------------------------------------------------------- */
void manager_nav_press(int on, uint32_t now)
{
    M.now = now;
    M.nav_active = on ? 1 : 0;
    int cur = clampi(val(M.nav_pill_tw), 0, Q16_ONE);
    tween_start(&M.nav_pill_tw, now, cur, on ? Q16_ONE : 0, 300, 0, EASE_IOS);
}

}   // namespace gui
