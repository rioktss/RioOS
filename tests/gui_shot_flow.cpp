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
#include "gui/internal.h"
#include "gui_host.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace gui;

static const char* g_dir = "/tmp/flow";

static void dump(const char* name)
{
    char path[256];
    snprintf(path, sizeof path, "%s/%s.ppm", g_dir, name);
    FILE* f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", host::fb_w, host::fb_h);
    uint32_t* fb = host::frame_buffer();
    for (int i = 0; i < host::fb_w * host::fb_h; ++i)
    {
        uint32_t p = fb[i];
        fputc((p >> 16) & 255, f);
        fputc((p >> 8) & 255, f);
        fputc(p & 255, f);
    }
    fclose(f);
}

static unsigned long long g_rows_prev;
static void frames(int ms, const char* tag = 0)
{
    int n = ms / 16;
    for (int i = 0; i < n; ++i)
    {
        host::now_ms += 16;
        gui_frame();
    }
    if (tag)
    {
        dump(tag);
        fprintf(stderr, "[%6u] %-22s screen=%d presents=%u rows=%llu\n", host::now_ms, tag, gui_screen_state(), host::present_calls,
                host::present_rows - g_rows_prev);
        g_rows_prev = host::present_rows;
    }
}

static int rawx(int vx) { return (vx + 256) * 32 + 16; }
static int rawy(int vy) { return vy * 128 / 3 + 21; }
static void ptr(int vx, int vy, int down) { gui_input_pointer(rawx(vx), rawy(vy), down); }

static void drag(int x0, int y0, int x1, int y1, int ms, int release = 1)
{
    ptr(x0, y0, 1);
    frames(16);
    int n = ms / 16;
    for (int i = 1; i <= n; ++i)
    {
        ptr(x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n, 1);
        frames(16);
    }
    if (release) ptr(x1, y1, 0);
}

static void tap(int x, int y)
{
    ptr(x, y, 1);
    frames(48);
    ptr(x, y, 0);
    frames(16);
}

int main(int argc, char** argv)
{
    if (argc < 2) return 2;
    if (argc > 2) g_dir = argv[2];
    host::reset();
    if (host::load_assets(argv[1]) != 0) return 3;
    if (gui_start() != 0)
    {
        fprintf(stderr, "gui_start: %s\n", gui_error());
        return 4;
    }
    frames(16, "01_first");
    frames(400, "02_loading_400");
    frames(2300, "03_fade_start");
    frames(300, "04_fade_mid");
    frames(600, "05_lock");
    drag(256, 600, 256, 450, 160, 0);
    frames(0, "06_peek_drag");
    drag(256, 450, 256, 200, 160, 1);
    frames(80, "07_unlock_start");
    frames(200, "08_unlock_mid");
    frames(1200, "09_home");
    /* open Phone (dock icon 5) */
    {
        Rect b = icon_box_q6(5);
        tap(q6_floor(b.x + b.w / 2), q6_floor(b.y + b.h / 2));
    }
    frames(48, "10_open_a");
    frames(96, "11_open_b");
    frames(200, "12_open_c");
    frames(600, "13_open_done");
    /* nav drag, then release (close) */
    drag(256, 765, 256, 640, 160, 0);
    frames(0, "14_nav_drag");
    ptr(256, 640, 0);
    frames(100, "15_closing_a");
    frames(150, "16_closing_b");
    frames(600, "17_home_again");
    /* open Calc (grid 0) and spring back */
    {
        Rect b = icon_box_q6(0);
        tap(q6_floor(b.x + b.w / 2), q6_floor(b.y + b.h / 2));
    }
    frames(800, "18_calc_open");
    drag(256, 765, 256, 735, 64, 1);
    frames(200, "19_spring");
    frames(600, "20_after_spring");
    /* CC */
    ptr(256, 700, 0);
    frames(16);
    drag(256, 765, 256, 600, 160, 1);
    frames(800, "21_home_after_close");
    drag(256, 10, 256, 130, 160, 0);
    frames(0, "22_cc_drag");
    ptr(256, 130, 0);
    frames(100, "23_cc_settle");
    frames(600, "24_cc_open");
    drag(256, 300, 256, 100, 160, 1);
    frames(600, "25_cc_closed");
    /* double tap = lock */
    tap(256, 300);
    frames(100);
    tap(256, 300);
    frames(100, "26_lock_drop_a");
    frames(300, "27_lock_drop_b");
    frames(600, "28_locked");
    frames(1600, "29_idle");
    fprintf(stderr, "total presents=%u\n", host::present_calls);
    gui_stop();
    fprintf(stderr, "live allocs after stop: %ld\n", host::live_allocs);
    return 0;
}
