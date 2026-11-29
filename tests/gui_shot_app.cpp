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

/* usage: gui_shot_app assets.bin out.ppm icon_index [extra steps...]  -- unlocks, opens the app of an icon, optionally taps
   "t:x,y" (viewport px), waits "w:ms", then writes the frame buffer */
using namespace gui;

static int rawx(int vx) { return (vx + 256) * 32 + 16; }
static int rawy(int vy) { return vy * 128 / 3 + 21; }
static void ptr(int vx, int vy, int d) { gui_input_pointer(rawx(vx), rawy(vy), d); }
static void frames(int ms)
{
    for (int i = 0; i < ms / 16; ++i)
    {
        host::now_ms += 16;
        gui_frame();
    }
}
static void tap(int x, int y)
{
    ptr(x, y, 1);
    frames(48);
    ptr(x, y, 0);
    frames(16);
}
static void dump(const char* path)
{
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

int main(int argc, char** argv)
{
    if (argc < 4) return 2;
    host::reset();
    if (host::load_assets(argv[1]) != 0) return 3;
    if (gui_start() != 0)
    {
        fprintf(stderr, "gui_start: %s\n", gui_error());
        return 4;
    }
    frames(3400);
    ptr(256, 600, 1);
    frames(16);
    for (int i = 1; i <= 10; ++i)
    {
        ptr(256, 600 - 40 * i, 1);
        frames(16);
    }
    ptr(256, 200, 0);
    frames(1500);
    int idx = atoi(argv[3]);
    Rect b = icon_box_q6(idx);
    tap(q6_floor(b.x + b.w / 2), q6_floor(b.y + b.h / 2));
    frames(1500);
    for (int i = 4; i < argc; ++i)
    {
        int a, c;
        if (sscanf(argv[i], "t:%d,%d", &a, &c) == 2)
            tap(a, c);
        else if (sscanf(argv[i], "w:%d", &a) == 1)
            frames(a);
        else if (sscanf(argv[i], "k:%d", &a) == 1)
        {
            gui_input_key(a);
            frames(32);
        }
        else if (sscanf(argv[i], "d:%d,%d", &a, &c) == 2)
        {
            /* drag from a to c (viewport y) at x = 256 */
            ptr(256, a, 1);
            frames(16);
            int n = 12;
            for (int j = 1; j <= n; ++j)
            {
                ptr(256, a + (c - a) * j / n, 1);
                frames(16);
            }
            ptr(256, c, 0);
            frames(16);
        }
    }
    dump(argv[2]);
    fprintf(stderr, "screen=%d\n", gui_screen_state());
    gui_stop();
    return 0;
}
