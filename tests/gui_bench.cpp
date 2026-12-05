/*
 * MIT License
 *
 * Copyright (c) 2026 Rio okta kusuma
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation
 * files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy,
 * modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software
 * is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES
 * OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE
 * LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
 * CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */

/* GUI frame cost on the host: how long one GUI frame takes in a few typical situations (idle lock screen, home screen swipe,
   Settings scroll, Files scroll, light theme). Build with -O2 (see tests/gui_bench.sh); with -pg it gives a flat profile.
   Prints `bench <scenario> <us per frame> us` lines. */
#define main gui_host_test_main
#include "gui_host_test.cpp"
#undef main

static double now_us()
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e6 + t.tv_nsec / 1e3;
}

static void report(const char* name, double us0, int nframes)
{
    printf("bench %-34s %8.1f us/frame  (%d frames)\n", name, (now_us() - us0) / (nframes ? nframes : 1), nframes);
}

/* timed frames: the pointer moves every 16 ms frame; returns the number of frames */
static int timed_drag(int x0, int y0, int x1, int y1, int steps, int repeat)
{
    int n = 0;
    for (int r = 0; r < repeat; ++r)
    {
        ptr(x0, y0, 1);
        for (int i = 1; i <= steps; ++i)
        {
            ptr(x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps, 1);
            host::now_ms += 16;
            gui_frame();
            ++n;
        }
        ptr(x1, y1, 0);
        host::now_ms += 16;
        gui_frame();
        ++n;
        ptr(x0, y0, 1);
        for (int i = 1; i <= steps; ++i)
        {
            ptr(x1 + (x0 - x1) * i / steps, y1 + (y0 - y1) * i / steps, 1);
            host::now_ms += 16;
            gui_frame();
            ++n;
        }
        ptr(x0, y0, 0);
        host::now_ms += 16;
        gui_frame();
        ++n;
    }
    return n;
}

int main(int argc, char** argv)
{
    g_assets_path = argc > 1 ? argv[1] : "gui/assets/gui_assets.bin";
    int light = getenv("BENCH_LIGHT") != 0;
    if (start_gui() != 0)
    {
        printf("bench: no assets\n");
        return 1;
    }
    wait_ms(4000);
    double t = now_us();
    int n = 2000;
    for (int i = 0; i < n; ++i)
    {
        host::now_ms += 8;
        gui_frame();
    }
    report("lock screen idle", t, n);
    unlock();
    t = now_us();
    for (int i = 0; i < n; ++i)
    {
        host::now_ms += 8;
        gui_frame();
    }
    report("home idle", t, n);
    t = now_us();
    n = timed_drag(444, 400, 144, 400, 14, 40);
    report("home swipe", t, n);
    t = now_us();
    n = timed_drag(256, 765, 256, 300, 14, 1);          /* a few frames of the "home" gesture while on the home screen */
    report("home gesture", t, n);
    settle(1000);
    open_icon(ICON_SETTINGS);
    if (light)
    {
        tap(256, 212);
        settle(700);
        tap(479, 125);
        settle(700);
        tap(17, 20);
        settle(700);
    }
    t = now_us();
    n = timed_drag(256, 600, 256, 240, 10, 40);
    report(light ? "settings scroll (light)" : "settings scroll", t, n);
    go_home();
    open_icon(ICON_FILES);
    t = now_us();
    n = timed_drag(256, 600, 256, 240, 10, 40);
    report("files scroll", t, n);
    go_home();
    open_icon(ICON_CLOCK);
    t = now_us();
    for (int i = 0; i < 1000; ++i)
    {
        host::now_ms += 16;
        gui_frame();
    }
    report("clock idle", t, 1000);
    go_home();
    gui_stop();
    host::drop_assets();
    return 0;
}
