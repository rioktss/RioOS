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
#define NUM_ICONS 12         /* grid: 4 + Terminal + Files + Doom + Browser, dock: 4 */
#define NUM_GRID_ICONS 8
#define DOCK_FIRST 8

struct IconDef
{
    int image;               /* IMG_* or -1: procedural tile */
    unsigned tile;           /* tile colour 0xRRGGBB */
    const char* letter;      /* tile letter */
    const App* app;
    const char* name;
    int glyph1;              /* GuiIconId + 1 of an icon drawn instead of the tile letter, 0 = none */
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
    /* on-screen keyboard */
    int osk_p;               /* Q16: 0 hidden .. 65536 fully up */
    int osk_pan;             /* px the application window is shifted up so that the focused field stays visible */
    int osk_serial;          /* changes whenever the keys look different (pressed key, shift, page) */
    /* alarm / timer screen (above everything) */
    int ring_op;             /* 0..255: 0 = not shown */
    int ring_pulse;          /* 0..31: the pulsing circle */
    int ring_press;          /* 0 none, 1 / 2 the button being pressed */
    int ring_serial;         /* changes whenever the text or the buttons look different */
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

/* ---- settings and what they drive (core/prefs.cpp) ------------------------------------------------------------------------- */
#define PREF_MAX_ALARMS 20
#define PREF_LBL_MAX 40
struct AlarmRec
{
    int h, m, on;
    char label[PREF_LBL_MAX + 4];
};
#define WALL_COUNT 6
#define TZ_AUTO 0
#define TZ_FIXED 1
struct Prefs
{
    int dark;                                          /* 1 dark (default), 0 light application windows */
    int brightness;                                    /* 0..100: software dimming of the whole picture */
    int vol_media, vol_alarm, vol_ring;                /* 0..100 */
    int wifi, data, hotspot, bt, vib, saver;           /* switches that only record a choice (this machine has no radios) */
    int osk;                                           /* the on-screen keyboard appears when a text field is touched */
    int wallpaper;                                     /* 0 .. WALL_COUNT - 1 */
    int tz_mode;                                       /* TZ_AUTO: the machine's own zone, TZ_FIXED: tz_minutes */
    int tz_minutes;
    int nalarm;
    AlarmRec alarm[PREF_MAX_ALARMS];
};
extern Prefs g_prefs;
void prefs_defaults(Prefs* p);
int prefs_serialize(const Prefs& p, char* out, int cap);     /* the text of the settings file; its length */
void prefs_parse(const char* text, Prefs* p);                /* unknown / broken lines are ignored, values are clamped */
void prefs_load();                                           /* gui_start: defaults, then the file; applies the time zone */
void prefs_apply();                                          /* push dark mode, brightness and the wallpaper into the compositor */
void prefs_changed(uint32_t now);                            /* something changed: the file is rewritten a moment later */
void prefs_tick(uint32_t now);
void doom_app_shutdown();                                    /* gui_stop: end a Doom game that was left running (gui/apps/doom.cpp) */
void browser_app_shutdown();                                 /* gui_stop: drop the page and cancel a fetch (gui/apps/browser.cpp) */
void prefs_flush();                                          /* write now when something is pending (gui_stop) */
unsigned prefs_writes();                                     /* tests: files written / write attempts that failed */
unsigned prefs_write_failures();
int prefs_dirty();
/* time zones of the Settings page: index 0 is "follow the system" */
#define TZ_COUNT 17
int tz_zone_minutes(int idx);                                /* idx 1..TZ_COUNT-1 */
const char* tz_zone_name(int idx);
int tz_zone_index(int mode, int minutes);                    /* the entry that matches the settings (0 when automatic or unknown) */
void tz_apply();                                             /* plat_set_tz_minutes from the settings (no-op when automatic) */
int tz_system_minutes();                                     /* the zone the machine had before the GUI changed it */

/* ---- sound (core/sound.cpp): a little software synthesiser that feeds the platform's PCM stream, one period per frame ----------- */
enum SoundId { SOUND_NONE = 0, SOUND_DING = 1, SOUND_RINGBACK = 2, SOUND_TIMER = 3, SOUND_ALARM = 4 };    /* the value is also the priority */
void sound_init();                                           /* gui_start: looks for a sound device */
int sound_present();                                         /* the machine has a sound device */
/* starts a sound at volume 0..100 (the square of it is the gain). loop: repeat until sound_stop; otherwise it plays once. A sound of a lower
   priority than the one playing is refused (returns 0). */
int sound_play(int id, int volume, int loop);
void sound_stop(int id);                                     /* SOUND_NONE stops whatever plays */
int sound_playing();                                         /* the id that plays, SOUND_NONE when silent */
void sound_tick(uint32_t now);                               /* every frame: fills the free periods, closes the stream when it has been silent */
void sound_shutdown();
unsigned long long sound_frames_mixed();                     /* tests */
int sound_stream_open();                                     /* tests: the stream is open */

/* ---- alarm / timer screen (desktop/ringer.cpp) and the Clock service (apps/clock.cpp) ------------------------------------------- */
enum { RING_ALARM = 1, RING_TIMER = 2 };
void ringer_init();
void ringer_reset();                                         /* gui_stop: silences and hides */
/* shows the screen and starts the sound (volume of the alarm slider); 0 when another one is already ringing */
int ringer_start(int kind, const char* time_text, const char* label, uint32_t now);
int ringer_active();                                         /* shown or fading: it takes all the input */
void ringer_update(uint32_t now);                            /* writes g_scene.ring_*; times the ring out after a minute */
int ringer_busy();
int ringer_button_at(int vx, int vy);                        /* 0 none, 1 Tunda, 2 Berhenti */
void ringer_press(int btn);
void ringer_release(int btn, uint32_t now);                  /* the button was pressed and let go on itself */
void ringer_key(int key, uint32_t now);
void draw_ringer(Surface& d, const Rect& clip, const Scene& sc);
Rect ringer_pulse_rect();
unsigned ringer_starts();                                    /* tests */
void clock_service_init(uint32_t now);                       /* gui_start */
void clock_service_tick(uint32_t now);                       /* every frame: alarms, the timer, snoozing */
void clock_ring_closed(int kind, int snoozed, int timed_out);
unsigned clock_missed_rings();                               /* tests: alarms that came while another one rang */

/* ---- wallpaper and theme (graphics/wallpaper.cpp, compositor) ------------------------------------------------------------- */
const char* wallpaper_name(int idx);
/* the wallpaper in use as an opaque 512 x 768 surface (the picture of the asset blob for index 0); 0 when it can not be made */
const Surface* wallpaper_surface();
int wallpaper_select(int idx);                               /* makes it the current one; 0 on success (the old one stays on failure) */
/* a preview (Q6 box, any size; 208 x 312 css in Settings) of wallpaper idx painted into s at (x, y) with rounded corners r */
void wallpaper_draw_thumb(Surface& s, const Rect* clip, int idx, int x, int y, int w, int h, int r);
void wallpaper_free();
void comp_set_light(int light);                              /* application windows in light colours (the dark window is converted) */
int comp_light();
void comp_set_brightness(int level);                         /* 0..100 */
int comp_brightness();
void comp_wallpaper_changed();                               /* repaint with the new wallpaper (and rebuild the lock screen) */
int comp_light_window_up();                                  /* a light application window covers the screen (dark navigation pill) */
void comp_win_painted(const Rect& r);                        /* the application painted r of its window (feeds the light copy) */
unsigned comp_light_pixels();                                /* tests: pixels converted so far */
uint32_t comp_light_inverse_px(uint32_t wanted);             /* the opaque pixel to paint so that the light theme shows `wanted` (pictures) */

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
void home_cache_free();                                       /* the icon sprites of the home screen (desktop/home.cpp) */
unsigned home_icon_sprite_hits();                             /* blits of a finished icon sprite (tests) */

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

/* ---- on-screen keyboard (components/osk.cpp) --------------------------------------------------------------------------------- */
void osk_init();
void osk_reset();                                      /* hides it at once (an app opens or closes, the window is dragged) */
void osk_update(uint32_t now);                         /* slide animation, key repeat; fills the osk_* fields of the scene */
int osk_busy(uint32_t now);
int osk_hit(int vx, int vy);                           /* the point is on the keyboard panel (and the keyboard is up) */
void osk_pointer(int type, int vx, int vy, uint32_t t);  /* EV_POINTER_* of a gesture the keyboard owns */
int osk_pan();                                         /* what is drawn right now */
Rect osk_zone();                                       /* everything the keyboard (and a key preview) can touch */
void draw_osk(Surface& d, const Rect& clip, const Scene& sc);
/* tests: centre (viewport px) of a key of the current layout. what >= 0: the key that types that character or sends that key code;
   OSK_KEY_*: a function key. 1 when the key exists. */
enum { OSK_KEY_SHIFT = -1, OSK_KEY_BACK = -2, OSK_KEY_ENTER = -3, OSK_KEY_HANDLE = -4, OSK_KEY_CTRL = -5, OSK_KEY_PAGE0 = -10 /* - page */ };
int osk_key_center(int what, int* cx, int* cy);
int osk_state(int* mode, int* page, int* shift, int* ctrl);
/* tests: what the Files app shows (gui/apps/files.cpp) */
struct FilesTestInfo
{
    char path[192];
    int page, nvis, ntotal, overlay, dialog, sheet_n;
    int lscroll, lmax, vscroll, vmax;
    int dlg_x, dlg_y, dlg_w, dlg_h;         /* the dialog card, viewport px */
    char field[64], err[64], toast[64], dmsg[200];
    int toast_on, vlen, vrows, vhex, hidden, sort;
    int nin;
    char iv[8][100];
};
void files_test_info(FilesTestInfo* out);
int files_test_row(int k, char* name, int cap, int* type);   /* visible row k: 1 when it exists */
/* tests: what the Browser shows (gui/apps/browser.cpp) */
struct BrowserTestInfo
{
    char url[1024];
    char title[96];
    char toast[72];
    char field[160];
    char status[64];
    int loading, layout, hist_n, hist_i, scroll, scroll_max, lines, links, height;
    int editing, sel_all, toast_on, job_owned, want, progress, refresh_pending, done, limit_hit;
};
void browser_test_info(BrowserTestInfo* out);
int browser_test_line(int i, char* out, int cap);            /* text of layout line i: 1 when it exists */
int browser_test_find(const char* text, int* x, int* y);     /* window position (px) of the first run holding the text; 1 when found */
int settings_test_page();                                    /* the open Settings page (-1 = the list); it is kept while the app is closed */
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
