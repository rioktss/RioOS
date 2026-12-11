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

#ifndef RIOOS_DISPLAY_MODE_H
#define RIOOS_DISPLAY_MODE_H

#include "types.h"

/*
 * Display modes. Exactly one thing owns the frame buffer at a time:
 *
 *   DISPLAY_MODE_SERIAL    no pixels are drawn (no display, or `display serial`); the UART shell always works
 *   DISPLAY_MODE_TERMINAL  the text console (drivers/console.cpp) draws on the frame buffer
 *   DISPLAY_MODE_GUI       the native GUI (gui/) draws on the frame buffer; the console keeps running headless so the
 *                          Terminal app can show it
 *
 * Switching: shell command `display terminal|gui|serial` (aliases startgui / stopgui), Ctrl+Alt+F1 (text) and
 * Ctrl+Alt+F2 (GUI) on a virtio or USB keyboard, and, at boot, the fw_cfg item opt/rioos/display (run-gui.sh).
 */
enum
{
    DISPLAY_MODE_SERIAL = 0,
    DISPLAY_MODE_TERMINAL = 1,
    DISPLAY_MODE_GUI = 2
};

int display_mode();
const char* display_mode_name(int mode);          /* "serial" | "terminal" | "gui" */
int display_mode_from_name(const char* name);     /* -1 when unknown */

/* boot, after fb_init(): start the text console when there is a display, otherwise stay serial only */
void display_boot();
/* boot, just before the shell starts (timer and interrupts are running): apply opt/rioos/display and opt/rioos/tz */
void display_boot_finish();

/* switch now; 0 on success, -1 on failure (display_error() says why, the previous mode stays active) */
int display_set_mode(int mode);
/* switch at the next display_idle() (safe from input handlers and other contexts) */
void display_request(int mode);
const char* display_error();

/* Called from every wait loop of the shell thread (interrupt_idle, foreground job wait, sleep): polls input, performs
   requested switches and runs one GUI frame. Does nothing on other threads and in serial-only mode. */
void display_idle();

/* Work that must not run inside a GUI frame (it blocks and pumps the GUI while it waits, e.g. a page fetch of the Browser app).
   display_defer() queues fn (queued twice, it runs once); the shell runs the queue from display_run_deferred() at its prompt, where no
   GUI frame and no other network operation is in progress. -1 when the queue is full. Jobs run on the shell thread only. */
typedef void (*display_job_fn)();
int display_defer(display_job_fn fn);
void display_run_deferred();

/* the same step for loops that are not idle waits (a long listing, network polls): runs through pump_hook_run() (idle_hook.h) */
void display_pump();

/* time zone used by the GUI clock, minutes east of UTC (fw_cfg opt/rioos/tz or the `tz` command) */
int display_tz_minutes();
void display_set_tz_minutes(int minutes);

/* shell commands: display [status|terminal|gui|serial], tz [offset] */
void command_display(const char* argument);
void command_tz(const char* argument);

struct DisplayStats
{
    uint32_t switches, frames, busy_frames;
    uint32_t last_frame_ms, max_frame_ms;
    uint32_t max_gap_ms;        /* longest time between two GUI frames since the last reset (a command that never pumps shows up here) */
};
void display_get_stats(DisplayStats* out);

#endif
