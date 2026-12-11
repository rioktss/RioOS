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

#ifndef RIOOS_GUI_H
#define RIOOS_GUI_H

#include "gui/gfx.h"
#include "gui/platform.h"

/*
 * RioOS native GUI: public API.
 *
 * The kernel (display mode manager) calls gui_start / gui_frame / gui_stop and feeds input through gui_input_*.
 * Applications implement `App` and live in gui/apps/. Everything runs in the kernel's main loop: gui_frame() paints
 * only what changed, never blocks and never busy-waits.
 */

namespace gui {

/* ---- input events ----------------------------------------------------------------------------------------------- */
enum EventType
{
    EV_NONE = 0,
    EV_POINTER_DOWN,
    EV_POINTER_MOVE,        /* while the button is held */
    EV_POINTER_UP,
    EV_POINTER_CANCEL,      /* the system took over the gesture (swipe from the top edge, ...) */
    EV_SCROLL,
    EV_KEY
};

/* key codes of EV_KEY: ASCII as typed, plus */
enum
{
    KEY_BACKSPACE = 8,
    KEY_TAB = 9,
    KEY_ENTER = 10,
    KEY_ESC = 27,
    KEY_UP = 0x80,
    KEY_DOWN = 0x81,
    KEY_LEFT = 0x82,
    KEY_RIGHT = 0x83,
    KEY_PGUP = 0x84,
    KEY_PGDN = 0x85,
    KEY_HOME = 0x86,
    KEY_END = 0x87,
    KEY_DELETE = 0x88
};

struct Event
{
    int type;
    int x, y;               /* pointer position in viewport pixels (0..511, 0..767; may lie outside over the letterbox) */
    int key;                /* EV_KEY */
    int scroll;             /* EV_SCROLL: > 0 wheel up (towards older content), per notch */
    uint32_t time;          /* ms */
};

/* ---- applications ----------------------------------------------------------------------------------------------- */
struct App
{
    const char* title;
    /* the window opened: reset state; the surface `win` is fully repainted afterwards */
    void (*open)();
    void (*close)();
    /* draw the part of the window inside clip into win (viewport coordinates, 512x768, opaque) */
    void (*paint)(Surface& win, const Rect& clip);
    /* returns 1 when the event was used */
    int (*event)(const Event& e);
    /* about 10 times a second while the window is open; return 1 when something changed (call app_invalidate for the area) */
    int (*tick)(uint32_t now);
};

/* services for apps */
void app_invalidate(const Rect& r);          /* viewport coordinates */
void app_invalidate_all();
void app_request_close();                    /* ask the system to close this app (like the navigation gesture) */
uint32_t gui_now();                          /* frame time, ms */
/* a modal backdrop covers the window (css dialog::backdrop): dims the navigation pill like the page does; 0 = none, 255 = fully on.
   Reset by the system when the app closes. */
void app_set_backdrop(int level);
int app_battery_percent();                   /* the (simulated) battery level the status bar shows, 0..100 */

/* On-screen keyboard (gui/components/osk.cpp). An app shows it when one of its text fields gets the focus (a touch or a click) and hides
   it when the focus goes away. The keys arrive as ordinary EV_KEY events. `focus` is the focused field in window coordinates (viewport
   pixels): the system pans the window up so that the field stays above the keyboard; the app keeps working in window coordinates.
   The keyboard hides by itself when the window closes or is dragged away. */
enum { KB_TEXT = 1, KB_NUMBER = 2, KB_TERMINAL = 3 };
void app_keyboard_show(int mode, const Rect& focus);    /* no effect while the keyboard is switched off in Settings */
void app_keyboard_hide();
int app_keyboard_visible();
int app_keyboard_enabled();                  /* the Settings switch (on by default) */
void app_keyboard_set_enabled(int on);

/* the applications (the files under gui/apps) */
extern const App app_phone;
extern const App app_messages;
extern const App app_clock;
extern const App app_settings;
extern const App app_terminal;
extern const App app_files;
extern const App app_doom;
extern const App app_browser;
extern const App app_placeholder_calc;
extern const App app_placeholder_music;
extern const App app_placeholder_gallery;
extern const App app_placeholder_setting;

/* ---- lifecycle (kernel side) -------------------------------------------------------------------------------------- */
/* Take the frame buffer, load assets and show the loading screen. 0 on success; on failure the frame buffer is untouched
   and gui_error() says why. */
int gui_start();
void gui_stop();
int gui_active();
const char* gui_error();
/* One iteration: advance animations, paint changed regions, present. Never blocks. Returns 1 while animations run
   (the caller should come back soon), 0 when idle. */
int gui_frame();

/* input from the kernel's single input dispatcher */
void gui_input_pointer(int raw_x, int raw_y, int pressed);   /* raw 0..32767 */
void gui_input_scroll(int delta);
void gui_input_key(int key);
/* hotkeys / gesture-less testing helpers */
void gui_lock();                                             /* like double tap on the home screen */
int gui_screen_state();                                      /* 0 loading, 1 lock, 2 home, 3 app opening, 4 app open, 5 app closing */
/* One line of text about the Browser app (page, history, loading state) for `display browser`; returns its length, 0 when the
   app has not been opened yet. */
int gui_browser_info(char* out, int cap);
int gui_browser_text_line(int i, char* out, int cap);        /* text of layout line i of the open page (`display browser text`); 0 past the end */
int gui_browser_find(const char* text, int* x, int* y);   /* window position (px) of the first text run holding `text`, 1 when found (`display browser find`) */

}   /* namespace gui */

#endif
