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
#include "gui_host.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace gui;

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
    const char* mode = argv[1];
    host::reset();
    if (host::load_assets(argv[2]) != 0) return 3;
    if (assets_init() != 0) { fprintf(stderr, "assets: %s\n", assets_error()); return 4; }
    if (comp_init() != 0) { fprintf(stderr, "comp_init failed\n"); return 5; }
    if (lock_prepare() != 0) return 6;
    state_init(host::now_ms);
    g_info.batt = 85;
    g_info.batt_draw = 85 * 256;
    ui_copy(g_info.pct, (int)sizeof(g_info.pct), "85%");
    scene_reset(&g_scene);
    if (!strcmp(mode, "loading"))
    {
        g_scene.loading = 1;
        g_scene.loading_op = 255;
        g_scene.logo_scale = 65536;
        g_scene.logo_op = 65536;
        g_scene.spin = argc > 4 ? atoi(argv[4]) : 0;
    }
    else if (!strcmp(mode, "lock"))
    {
        g_scene.lock_on = 1;
    }
    else if (!strcmp(mode, "home") || !strcmp(mode, "cc"))
    {
        g_scene.home_on = 1;
        g_scene.nav_on = 1;
        if (!strcmp(mode, "cc")) g_scene.cc_p = 65536;
    }
    comp_frame();
    dump(argv[3]);
    fprintf(stderr, "presents %u rows %llu\n", host::present_calls, host::present_rows);
    return 0;
}
