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

#ifndef RIOOS_GUI_PLATFORM_H
#define RIOOS_GUI_PLATFORM_H

#include "types.h"

/*
 * Everything the GUI needs from the machine it runs on. The kernel implements this in gui/core/platform_kernel.cpp,
 * the host tests (tests/gui_host_platform.cpp) provide a fake machine, so the whole GUI can be exercised off target.
 */

namespace gui {

/* zero filled, 16 byte aligned; 0 on failure */
void* plat_alloc(unsigned long bytes);
void plat_free(void* p);

/* monotonic milliseconds */
uint32_t plat_millis();
/* pseudo random number (battery simulation, ...) */
uint32_t plat_random();

struct PlatTime
{
    int year, month, day;       /* month 1..12 */
    int weekday;                /* 0 = Sunday */
    int hour, minute, second;   /* local time (kernel time zone offset applied) */
};
void plat_time(PlatTime* t);

/* the asset blob (tools/gen_gui_assets.py): linked into the kernel, loaded from disk by the host tests; 0 when there is none */
int plat_assets(const void** blob, unsigned long* size);

/* the physical frame buffer: XRGB8888, `stride` in pixels; false when there is no display */
int plat_fb(uint32_t** px, int* w, int* h, int* stride);
/* make physical rows [y0, y1) visible (cache maintenance + device flush) */
void plat_present(int y0, int y1);

/* ---- the RioOS shell terminal (console cells), used by the Terminal app ---- */
struct PlatTermInfo
{
    int cols, rows;
    int cursor_row, cursor_col, cursor_visible;
    int scroll_offset;          /* lines scrolled back from the live screen */
    int scrollback_lines;
    uint32_t generation;        /* changes whenever a cell, the cursor or the scroll position changed */
};
/* 0 on success, -1 when the console is not available (the app then says so) */
int plat_term_info(PlatTermInfo* info);
/* console cell: (bg << 4 | fg) << 8 | character; row/col are screen positions (scrollback already applied) */
uint16_t plat_term_cell(int row, int col);
/* type a key into the shell exactly as if it came from the keyboard */
void plat_term_key(int key);
void plat_term_scroll(int lines);                  /* > 0 = back into history */
void plat_term_resize(int cols, int rows);         /* geometry of the Terminal app window */

/* ---- facts for the Settings app ---- */
struct PlatSysInfo
{
    char kernel[48];
    char cpu[48];
    char gpu[40];
    char net[40];
    int cpus;
    unsigned ram_total_kb, ram_free_kb;
    unsigned uptime_s;
    int fb_w, fb_h;
    int tz_minutes;
    int has_sound;
};
void plat_sysinfo(PlatSysInfo* info);
/* leave GUI mode (back to the text console) */
void plat_request_terminal_mode();

}   /* namespace gui */

#endif
