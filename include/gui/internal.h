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

#ifndef RIOOS_GUI_INTERNAL_H
#define RIOOS_GUI_INTERNAL_H

#include "gui/gui.h"
#include "gui/ui.h"
#include "gui/animation.h"

/*
 * Shared definitions of the GUI modules (core, compositor, desktop screens, components). Applications only use gui/gui.h and
 * gui/ui.h. Everything here is plain data plus a few functions; nothing blocks.
 *
 * Geometry: all positions are Q6 viewport pixels (the 512 x 768 phone viewport); C6(css) converts RioOS V3 css pixels, C6T(tenths)
 * css pixels given in tenths (3.5 css px = 35).
 */

namespace gui {

#define C6(v) GUI_L6(v)
static inline int c6t(int tenths) { return (int)(((long long)tenths * 2048 + 225) / 450); }
#define VIEW_RECT rect_make(0, 0, GUI_VIEW_W, GUI_VIEW_H)

/* screens (gui_screen_state) */
enum Screen
{
    SCR_LOADING = 0,
    SCR_LOCK,
    SCR_HOME,
    SCR_OPENING,
    SCR_APP,
    SCR_CLOSING
};

/* ---- the home screen icons ------------------------------------------------------------------------------------------ */
#define NUM_ICONS 9          /* grid: 4 + Terminal, dock: 4 */
#define NUM_GRID_ICONS 5
#define DOCK_FIRST 5

struct IconDef
{
    int image;               /* IMG_* or -1: procedural tile */
    unsigned tile;           /* tile colour 0xRRGGBB */
    const char* letter;      /* tile letter */
    const App* app;
    const char* name;
};
extern const IconDef k_icons[NUM_ICONS];
/* the 55 x 55 css px box of an icon at rest (Q6) */
Rect icon_box_q6(int idx);                           /* x/y/w/h in Q6 (not whole pixels) */
void icon_rest_pos(int idx, int* x, int* y);

/* ---- what the compositor shows ------------------------------------------------------------------------------------------ */
struct AppVis
{
    int tx, ty;              /* Q6 viewport px: top-left of the scaled window */
    int sx, sy;              /* Q16 scale */
    int rad;                 /* Q6 corner radius in window space */
    int op;                  /* Q16 opacity */
};

struct Scene
{
    /* loading */
    int loading;             /* 1 while the loading overlay is shown */
    int loading_op;          /* 0..255 */
    int logo_scale, logo_op; /* Q16 */
    int spin;                /* Q16 turns */
    /* lock screen */
    int lock_on;
    int lock_ty;             /* Q6 translation */
    int lock_op;             /* 0..255 */
    int lock_press;          /* 0 none, 1 flash, 2 camera */
    /* home */
    int home_on;
    int home_scale, home_op; /* Q16 / 0..255, phone level (bloom / absorb) */
    int home_blur;           /* snapshots instead of live drawing */
    int grid_op, dock_op;    /* 0..255 */
    int dock_ty;             /* Q6 */
    int dock_scale;          /* Q16 (the dock shrinks a little while it fades out) */
    int icon_op[NUM_ICONS];      /* 0..255 */
    int icon_ty[NUM_ICONS];      /* Q6 */
    int icon_scale[NUM_ICONS];   /* Q16 */
    /* application window */
    int app_on;
    AppVis app;
    /* control centre */
    int cc_p;                /* Q16, 0 closed .. 65536 open */
    /* navigation bar */
    int nav_on, nav_op;      /* 0..255 */
    int nav_pill;            /* Q16: 0 resting, 65536 pressed (size animation) */
    int nav_active;          /* the pill is pressed (css .active: white background at once) */
    int nav_dim;             /* 0..255: an app shows a modal backdrop (css top layer) that dims the pill */
};

/* the persistent facts shown on screen */
struct Info
{
    char time[8];            /* "13:00" */
    char date[40];           /* "Jumat, 11 Sep 2026" */
    char pct[8];             /* "77%" */
    int batt;                /* target level */
    int batt_draw;           /* animated level, Q8 percent */
};
extern Info g_info;
extern Scene g_scene;

/* ---- state / clock / battery (core/gui_state.cpp) ------------------------------------------------------------------------ */
void state_init(uint32_t now);
/* refreshes time / date / battery; returns a bit mask: 1 = time or date text changed, 2 = battery changed (or still animating) */
int state_update(uint32_t now);
void scene_reset(Scene* s);

/* ---- compositor (graphics/compositor.cpp) --------------------------------------------------------------------------------- */
int comp_init();                                       /* allocates the surfaces; 0 on success */
void comp_shutdown();
int comp_ready();
Surface& comp_win();                                   /* the application window surface (512 x 768) */
Surface& comp_tmp();                                   /* scratch layer (512 x 768, not opaque) */
Surface& comp_back();
void comp_invalidate(const Rect& r);
void comp_invalidate_all();
/* compares the scene with the previous frame, invalidates what changed, paints the dirty rectangles and presents them */
void comp_frame();
void comp_force_full();                                /* repaint everything and push the whole frame buffer (also the letterbox) */
int comp_dirty();                                      /* 1 when something is waiting to be painted */
const Rect& comp_last_present();                       /* rectangle (viewport coordinates) of the latest present, for tests */
unsigned comp_present_count();
unsigned long long comp_present_pixels();
void comp_view_to_phys(int vx, int vy, int* px, int* py);
void comp_phys_to_view(int px, int py, int* vx, int* vy);   /* may lie outside the viewport (letterbox) */
void comp_phys_size(int* w, int* h);
void comp_text_cache_reset();                          /* the lock date shadow has to be rendered again */
/* blurred copies of the home screen taken when an application starts to open / close */
void comp_home_snapshot();
void comp_home_snapshot_free();

/* ---- desktop drawing (all draw into any surface, clipped to `clip`) ----------------------------------------------------------- */
void draw_loading(Surface& d, const Rect& clip, const Scene& sc);
void draw_lock(Surface& d, const Rect& clip, const Scene& sc);
int lock_prepare();                                    /* darkened wallpaper + blurred button backdrops; 0 = ok */
void lock_free();
void loading_free();
int lock_ready();
Surface& lock_wall();
/* row_top / row_h in Q6 (the lock screen moves its bar with the lock layer) */
void draw_status_row(Surface& d, const Rect& clip, int row_top_q6, int row_h_q6, int opacity255);
Rect status_row_rect(int row_top_q6, int row_h_q6);
void draw_home_status(Surface& d, const Rect& clip);
void draw_home_grid(Surface& d, const Rect& clip, const Scene& sc);
void draw_dock(Surface& d, const Rect& clip, const Scene& sc);
void draw_home_icon(Surface& d, const Rect& clip, int idx, int x, int y, int scale_q16, int opacity255);
void draw_control_center(Surface& d, const Rect& clip, const Scene& sc);   /* backdrop = what is already in d */
Rect cc_rect(int p_q16);                               /* visible part of the control centre */
int cc_height_q6();
void draw_navbar(Surface& d, const Rect& clip, const Scene& sc);
Rect navbar_rect();
Rect nav_hit_rect();

/* ---- app host / transitions (desktop/launcher.cpp) ------------------------------------------------------------------------ */
enum LauncherPhase
{
    LP_CLOSED = 0,
    LP_OPENING,
    LP_OPEN,
    LP_CLOSING
};
#define CLOSE_DEFAULT_MS 470
void launcher_init();
int launcher_phase();
int launcher_active();                                 /* an app is opening / open / closing (its window is shown) */
int launcher_app_open();                               /* opening or open (appIsOpen in the reference) */
const App* launcher_app();
int launcher_icon();                                   /* icon the window came from, -1 */
/* start opening the app of icon `icon_idx`; 0 when it can not be opened now */
int launcher_open(int icon_idx, uint32_t now);
void launcher_close(uint32_t now, int duration, int ease);
void launcher_force_close();                           /* instant: the home screen is shown again */
void launcher_update(uint32_t now);                    /* advances the transition, fills scene.app / app_on / home_blur */
int launcher_tick(uint32_t now);                       /* app tick, repaints what apps invalidated; 1 when something was painted */
void launcher_nav_begin(uint32_t now);                 /* the navigation gesture takes the window over */
void launcher_nav_move(int d_css_q6);                  /* finger moved up by d (css px, Q6) */
void launcher_nav_end(uint32_t now, int closing);
int launcher_event(const Event& e);                    /* to the app; 1 when used */
Rect launcher_window_rect();                           /* where the window is on screen right now */
int launcher_busy(uint32_t now);                       /* a transition runs or the app asked for a repaint */
int launcher_blur_active();

/* ---- gestures (core/gui_event.cpp) ---------------------------------------------------------------------------------------- */
void event_init();
void event_push_pointer(int raw_x, int raw_y, int pressed, uint32_t now);
void event_push_scroll(int delta, uint32_t now);
void event_push_key(int key, uint32_t now);
void event_frame(uint32_t now);                        /* queued input -> gestures */
void events_reset();                                   /* cancel a gesture in progress, drop queued input */
int event_busy();                                      /* a finger is down or input is queued */

/* ---- screens (core/gui_manager.cpp) ----------------------------------------------------------------------------------------- */
void manager_init(uint32_t now);
void manager_begin(uint32_t now);                      /* the frame clock for the queries below */
void manager_update(uint32_t now);                     /* every tween -> g_scene (everything but the application window) */
int manager_busy(uint32_t now);                        /* 1 while something animates */
int manager_screen();
int manager_loading();
void manager_info_changed();                           /* clock / battery text changed (the blurred home snapshot is stale) */
unsigned manager_info_serial();
/* lock screen */
int manager_lock_visible();
int manager_lock_busy();                               /* settling / lifting: it does not take touches */
void manager_lock_grab(uint32_t now);                  /* a finger took the lock layer: freeze its current position */
void manager_lock_drag(int ty_q6, int op255);
void manager_lock_back(uint32_t now);
void manager_unlock(uint32_t now);
void manager_lock_phone(uint32_t now);                 /* the double tap on the home screen */
void manager_lock_press(int which);                    /* 0 none, 1 flash, 2 camera */
/* home */
int manager_phone_shown();
void manager_show_phone(int with_entrance, uint32_t now);
void manager_peek(uint32_t now);                       /* the home screen appears behind the dragged lock screen */
int manager_peeking();
void manager_finish_entrance();
void manager_icon_press(int idx, int pressed, uint32_t now);
void manager_home_fx_clear();
void manager_home_fx_open(uint32_t now);
void manager_home_fx_close(uint32_t now, int duration, int icon_idx);
/* control centre */
int manager_cc_open();
int manager_cc_progress();                             /* Q16 */
void manager_cc_pin();
void manager_cc_drag(int p_q16);
void manager_cc_settle(int open, int instant, uint32_t now);
/* navigation bar */
void manager_nav_press(int on, uint32_t now);
int lock_button_at(int vx, int vy);                    /* 0 none, 1 flash, 2 camera (viewport px) */

#define EDGE_HOME_CSS 80
#define EDGE_APP_CSS 52

}   /* namespace gui */

#endif
