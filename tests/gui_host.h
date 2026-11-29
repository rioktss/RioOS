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

#ifndef RIOOS_GUI_HOST_H
#define RIOOS_GUI_HOST_H

#include "gui/platform.h"

/* controls of the fake machine (tests/gui_host_platform.cpp) */
namespace gui
{
namespace host
{
extern uint32_t now_ms;
extern int fb_w, fb_h;
extern unsigned present_calls;
extern int last_y0, last_y1;
extern unsigned long long present_rows;
extern int fail_alloc_after, alloc_calls;
extern long live_allocs;
extern long long live_bytes, peak_bytes;     /* heap the GUI holds right now / at most since the last reset */
extern PlatTime time_now;
extern int term_ok, term_cols, term_rows;
extern uint32_t term_gen;
extern int terminal_requested, last_term_key, no_display;
void set_frame_buffer(int w, int h);
uint32_t* frame_buffer();
void reset();
int load_assets(const char* path);
unsigned char* blob_data();
unsigned long blob_len();
void drop_assets();
}
}

#endif
