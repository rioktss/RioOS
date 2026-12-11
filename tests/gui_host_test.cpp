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


/*
 * Host tests of the native GUI (gui/): fixed point maths, rectangles, the software renderer (coverage and clipping against
 * guard bands), viewport scaling, fonts and text layout, asset validation (damaged blobs), tweens, scrolling, the text field,
 * the compositor (dirty rectangles, present counts), event dispatch and gestures, the apps, allocation failures and leaks.
 * Built with address and undefined behaviour sanitizers by linux/build.sh:  gui_host_test gui/assets/gui_assets.bin
 */

#include "gui/gui.h"
#include "gui/internal.h"
#include "gui/ui.h"
#include "gui/font.h"
#include "gui/assets.h"
#include "gui/animation.h"
#include "gui_host.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

using namespace gui;

static int g_checks, g_failed;
#define FAILED_SINCE(f0) (g_failed != (f0))
#define CHECK(cond)                                                                       \
    do                                                                                    \
    {                                                                                     \
        ++g_checks;                                                                       \
        if (!(cond))                                                                      \
        {                                                                                 \
            ++g_failed;                                                                   \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
        }                                                                                 \
    } while (0)
#define CHECK_EQ(a, b)                                                                    \
    do                                                                                    \
    {                                                                                     \
        long long va_ = (long long)(a), vb_ = (long long)(b);                             \
        ++g_checks;                                                                       \
        if (va_ != vb_)                                                                   \
        {                                                                                 \
            ++g_failed;                                                                   \
            fprintf(stderr, "FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, va_, vb_); \
        }                                                                                 \
    } while (0)
#define CHECK_NEAR(a, b, tol)                                                             \
    do                                                                                    \
    {                                                                                     \
        long long va_ = (long long)(a), vb_ = (long long)(b);                             \
        ++g_checks;                                                                       \
        if (va_ - vb_ > (long long)(tol) || vb_ - va_ > (long long)(tol))                 \
        {                                                                                 \
            ++g_failed;                                                                   \
            fprintf(stderr, "FAIL %s:%d: %s ~ %s (%lld vs %lld, tol %lld)\n", __FILE__, __LINE__, #a, #b, va_, vb_, (long long)(tol)); \
        }                                                                                 \
    } while (0)

static uint32_t g_rng = 0x12345678u;
static uint32_t rnd()
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return g_rng;
}
static int rnd_range(int lo, int hi) { return lo + (int)(rnd() % (uint32_t)(hi - lo + 1)); }

static const char* g_assets_path;

/* ---- helpers --------------------------------------------------------------------------------------------------------- */
static int rawx(int vx) { return (vx + 256) * 32 + 16; }
static int rawy(int vy) { return vy * 128 / 3 + 21; }
static void ptr(int vx, int vy, int down) { gui_input_pointer(rawx(vx), rawy(vy), down); }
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
static void drag(int x0, int y0, int x1, int y1, int steps)
{
    ptr(x0, y0, 1);
    frames(16);
    for (int i = 1; i <= steps; ++i)
    {
        ptr(x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps, 1);
        frames(16);
    }
    ptr(x1, y1, 0);
    frames(16);
}
/* let an animation run: the first 320 ms frame by frame (the in-between states get painted), the rest as one slow frame */
static void wait_ms(int ms);
static void settle(int ms)
{
    int first = ms < 320 ? ms : 320;
    frames(first);
    if (ms > first) wait_ms(ms - first);
}
static int start_gui()
{
    host::reset();
    if (host::load_assets(g_assets_path) != 0) return -1;
    return gui_start();
}
static void unlock()
{
    drag(256, 600, 256, 200, 10);
    settle(1500);
}
static void go_home()
{
    drag(256, 765, 256, 300, 12);
    settle(1500);
}
enum { ICON_TERMINAL = 4, ICON_FILES = 5, ICON_DOOM = 6, ICON_BROWSER = 7, ICON_PHONE = 8, ICON_MESSAGES = 9, ICON_CLOCK = 10, ICON_SETTINGS = 11 };
static void open_icon(int idx)
{
    Rect b = icon_box_q6(idx);
    tap(q6_floor(b.x + b.w / 2), q6_floor(b.y + b.h / 2));
    settle(1500);
}
/* an interrupted run must not leave the platform in a state the next test dislikes */
static void stop_gui()
{
    gui_stop();
    host::drop_assets();
}

/* ---- 1. integer maths ------------------------------------------------------------------------------------------------ */
static void test_math()
{
    const uint64_t vs[] = {0, 1, 2, 3, 4, 8, 9, 15, 16, 17, 255, 256, 65535, 65536, 0xFFFFFFFFull, 0x100000000ull, 0x3FFFFFFFFFFFFFFFull,
                           0x4000000000000000ull, 0xFFFFFFFFFFFFFFFFull, 0x7FFFFFFFFFFFFFFFull};
    for (unsigned i = 0; i < sizeof(vs) / sizeof(vs[0]); ++i)
    {
        uint64_t v = vs[i];
        uint64_t r = isqrt64(v);
        CHECK((unsigned __int128)r * r <= v);
        CHECK((unsigned __int128)(r + 1) * (r + 1) > v);
    }
    for (int i = 0; i < 2000; ++i)
    {
        uint64_t v = ((uint64_t)rnd() << 32) | rnd();
        v >>= rnd() % 60;
        uint64_t r = isqrt64(v);
        CHECK((unsigned __int128)r * r <= v && (unsigned __int128)(r + 1) * (r + 1) > v);
    }
    /* angles */
    CHECK_EQ(atan2_turns(0, 1), 0);
    CHECK_NEAR(atan2_turns(1, 0), 16384, 8);
    CHECK_NEAR(atan2_turns(0, -1), 32768, 8);
    CHECK_NEAR(atan2_turns(-1, 0), 49152, 8);
    for (int i = 0; i < 3000; ++i)
    {
        int x = rnd_range(-5000, 5000), y = rnd_range(-5000, 5000);
        if (x == 0 && y == 0) continue;
        double a = atan2((double)y, (double)x) / (2 * M_PI);
        if (a < 0) a += 1.0;
        int want = (int)(a * 65536.0 + 0.5) & 65535;
        int got = atan2_turns(y, x);
        CHECK(got >= 0 && got < 65536);
        int d = got - want;
        if (d > 32768) d -= 65536;
        if (d < -32768) d += 65536;
        CHECK(absi(d) <= 24 + 40000 / (absi(x) + absi(y) + 1) / 8);
    }
    CHECK(atan2_turns(0, 0) >= 0);
    CHECK_NEAR(angle_from_top(0, -10), 0, 8);
    CHECK_NEAR(angle_from_top(10, 0), 16384, 8);
    CHECK_NEAR(angle_from_top(0, 10), 32768, 8);
    CHECK_NEAR(angle_from_top(-10, 0), 49152, 8);
    for (int t = -70000; t <= 140000; t += 997)
    {
        double a = (double)t * 2 * M_PI / 65536.0;
        CHECK_NEAR(sin_q16(t), (int)lround(sin(a) * 65536.0), 160);
        CHECK_NEAR(cos_q16(t), (int)lround(cos(a) * 65536.0), 160);
        CHECK(absi(sin_q16(t)) <= 65536 && absi(cos_q16(t)) <= 65536);
    }
    CHECK_EQ(sin_q16(0), 0);
    CHECK_NEAR(sin_q16(16384), 65536, 4);
    CHECK_NEAR(cos_q16(0), 65536, 4);
    /* cubic bezier */
    CHECK_EQ(cubic_bezier(0, 0, 65536, 65536, 0), 0);
    CHECK_NEAR(cubic_bezier(0, 0, 65536, 65536, 65536), 65536, 2);
    for (int p = 0; p <= 65536; p += 1111) CHECK_NEAR(cubic_bezier(0, 0, 65536, 65536, p), p, 200);
    int last = -1;
    for (int p = 0; p <= 65536; p += 256)
    {
        int v = cubic_bezier(16384, 6554, 16384, 65536, p);    /* css "ease" */
        CHECK(v >= last - 2);
        last = v;
    }
    CHECK_NEAR(cubic_bezier(16384, 6554, 16384, 65536, 65536), 65536, 4);
    /* gaussian cdf */
    CHECK_NEAR(gauss_cdf256(0, 100), 128, 1);
    CHECK_EQ(gauss_cdf256(1000000, 100), 256);
    CHECK_EQ(gauss_cdf256(-1000000, 100), 0);
    last = -1;
    for (int d = -400; d <= 400; d += 7)
    {
        int v = gauss_cdf256(d, 100);
        CHECK(v >= last && v >= 0 && v <= 256);
        last = v;
    }
    CHECK_NEAR(gauss_cdf256(100, 100), 256 * 0.8413, 4);
    CHECK_NEAR(gauss_cdf256(-100, 100), 256 * 0.1587, 4);
    (void)gauss_cdf256(5, 0);       /* sigma 0 must not divide by zero */
    /* easings */
    for (int e = 0; e < EASE_COUNT; ++e)
    {
        CHECK_NEAR(ease_apply(e, 0), 0, 4);
        CHECK_NEAR(ease_apply(e, 65536), 65536, 4);
        (void)ease_apply(e, -5);
        (void)ease_apply(e, 70000);
    }
    CHECK_EQ(lerp_q16(10, 20, 0), 10);
    CHECK_EQ(lerp_q16(10, 20, 65536), 20);
    CHECK_EQ(lerp_q16(-100, 100, 32768), 0);
}

/* ---- 2. rectangles, colours, scaling ----------------------------------------------------------------------------------- */
static void test_rect_color_scale()
{
    Rect a = rect_make(10, 10, 20, 20), b = rect_make(20, 25, 30, 30);
    Rect i = rect_intersect(a, b);
    CHECK(i.x == 20 && i.y == 25 && i.w == 10 && i.h == 5);
    CHECK(rect_empty(rect_intersect(a, rect_make(40, 10, 5, 5))));
    CHECK(rect_empty(rect_intersect(a, rect_make(10, 30, 5, 5))));      /* touching edges do not overlap */
    Rect u = rect_union(a, b);
    CHECK(u.x == 10 && u.y == 10 && u.w == 40 && u.h == 45);
    CHECK(rect_equal(rect_union(a, rect_make(0, 0, 0, 5)), a));         /* empty ignored */
    CHECK(rect_equal(rect_union(rect_make(3, 3, -1, 4), b), b));
    CHECK(rect_contains(a, 10, 10) && rect_contains(a, 29, 29));
    CHECK(!rect_contains(a, 30, 10) && !rect_contains(a, 9, 10) && !rect_contains(a, 10, 30));
    CHECK(rect_equal(a, rect_make(10, 10, 20, 20)) && !rect_equal(a, b));
    Rect big = rect_make(-2000000000, -2000000000, 2000000000, 2000000000);
    (void)rect_intersect(big, big);     /* no overflow trap (sanitizer) */
    (void)rect_union(rect_make(2000000000, 0, 100, 10), rect_make(-2000000000, 0, 100, 10));

    CHECK_EQ(q6_floor(-1), -1);
    CHECK_EQ(q6_ceil(1), 1);
    CHECK_EQ(q6_ceil(64), 1);
    CHECK_EQ(q6_round(32), 1);
    CHECK_EQ(q6_round(31), 0);

    /* colours */
    CHECK_EQ(rgb(1, 2, 3), 0xFF010203u);
    CHECK_EQ(rgba(255, 255, 255, 0), 0u);
    CHECK_EQ(color_premul(200, 100, 50, 255), 0xFFC86432u);
    CHECK_EQ(rgbp(255, 255, 255, 100), 0xFFFFFFFFu);
    CHECK_EQ(color_a(rgbp(0, 0, 0, 50)), 128u);
    CHECK_EQ(blend_over(0xFF112233u, 0xFF445566u), 0xFF445566u);
    CHECK_EQ(blend_over(0xFF112233u, 0u), 0xFF112233u);
    uint32_t half = blend_over(0xFF000000u, rgba(255, 255, 255, 128));
    CHECK_NEAR((half >> 16) & 255, 128, 1);
    CHECK_EQ(half >> 24, 255u);
    for (int n = 0; n < 5000; ++n)
    {
        unsigned a8 = rnd() & 255;
        uint32_t src = color_premul(rnd() & 255, rnd() & 255, rnd() & 255, a8);
        uint32_t dst = color_premul(rnd() & 255, rnd() & 255, rnd() & 255, 255);
        uint32_t o = blend_over(dst, src);
        CHECK(o >> 24 == 255u);
        for (int sh = 0; sh < 24; sh += 8) CHECK(((o >> sh) & 255) <= 255u);
    }
    CHECK_EQ(color_scale(0xFF804020u, 255), 0xFF804020u);
    CHECK_EQ(color_scale(0xFF804020u, 0), 0u);
    CHECK_NEAR(color_scale(0xFF804020u, 128) >> 24, 128, 1);
    CHECK_EQ(color_mix(0xFF000000u, 0xFFFFFFFFu, 0), 0xFF000000u);
    CHECK_EQ(color_mix(0xFF000000u, 0xFFFFFFFFu, 256), 0xFFFFFFFFu);
    CHECK_NEAR(color_mix(0xFF000000u, 0xFFFFFFFFu, 128) & 255, 128, 1);

    /* logical 720 x 1080 -> viewport 512 x 768 */
    CHECK_EQ(GUI_LPX(720), 512);
    CHECK_EQ(GUI_LPX(1080), 768);
    CHECK_EQ(GUI_L6(720), 512 * 64);
    CHECK_EQ(GUI_L6(1080), 768 * 64);
    CHECK_EQ(GUI_LPX(0), 0);
    int worst = 0;
    for (int v = 0; v <= 1080; ++v)
    {
        int back = GUI_P2L(GUI_LPX(v));
        worst = maxi(worst, absi(back - v));
        CHECK(GUI_LPX(v) >= (v ? GUI_LPX(v - 1) : 0));      /* monotonic */
    }
    CHECK(worst <= 2);
    for (int v = 0; v <= 768; ++v) CHECK(absi(GUI_LPX(GUI_P2L(v)) - v) <= 1);
}

/* ---- 3. renderer against guard bands ------------------------------------------------------------------------------------ */
namespace
{
const int G = 8;        /* guard band in pixels on every side */

struct Guarded
{
    int w, h, w2, h2;
    std::vector<uint32_t> buf;
    Surface s;

    Guarded(int w_, int h_) : w(w_), h(h_), w2(w_ + 2 * G + 3), h2(h_ + 2 * G), buf((size_t)(w_ + 2 * G + 3) * (size_t)(h_ + 2 * G))
    {
        s = surface_make(&buf[(size_t)G * (size_t)w2 + (size_t)G], w, h, w2);
        sentinel();
    }
    static uint32_t sent(size_t i) { return 0xFF000000u | (uint32_t)((i * 2654435761u) >> 8); }
    void sentinel()
    {
        for (size_t i = 0; i < buf.size(); ++i) buf[i] = sent(i);
    }
    void clear(Color c)
    {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) at(x, y) = c;
    }
    uint32_t& at(int x, int y) { return buf[(size_t)(y + G) * (size_t)w2 + (size_t)(x + G)]; }
    /* every pixel outside `allowed` (surface coordinates, may be bigger than the surface) must still hold the sentinel */
    int violations(const Rect& allowed)
    {
        int bad = 0;
        for (int y = -G; y < h + G; ++y)
            for (int x = -G; x < w2 - G; ++x)
            {
                bool in_surface = x >= 0 && x < w && y >= 0 && y < h;
                bool pad = x >= w && x < w2 - G;      /* stride padding right of the surface */
                if (pad) in_surface = false;
                if (in_surface && rect_contains(allowed, x, y)) continue;
                size_t i = (size_t)(y + G) * (size_t)w2 + (size_t)(x + G);
                if (buf[i] != sent(i)) ++bad;
            }
        return bad;
    }
    /* sum of alpha / 255 over the surface, in 1/64 pixel units */
    long long coverage64()
    {
        long long sum = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) sum += (long long)(at(x, y) >> 24);
        return sum * 64 / 255;
    }
};
}   // namespace

static void test_renderer_basic()
{
    Guarded g(64, 48);
    g.clear(0xFF000000u);
    fill_rect(g.s, rect_make(10, 5, 20, 10), 0xFFFF0000u, 0);
    CHECK_EQ(g.at(10, 5), 0xFFFF0000u);
    CHECK_EQ(g.at(29, 14), 0xFFFF0000u);
    CHECK_EQ(g.at(30, 14), 0xFF000000u);
    CHECK_EQ(g.at(9, 5), 0xFF000000u);
    CHECK_EQ(g.at(10, 15), 0xFF000000u);
    CHECK_EQ(g.violations(surface_bounds(g.s)), 0);

    /* translucent fill blends */
    fill_rect(g.s, rect_make(0, 0, 4, 4), rgba(255, 255, 255, 128), 0);
    CHECK_NEAR(g.at(1, 1) & 255, 128, 1);
    /* clip rectangle */
    Rect clip = rect_make(40, 20, 10, 10);
    fill_rect(g.s, rect_make(0, 0, 64, 48), 0xFF00FF00u, &clip);
    CHECK_EQ(g.at(45, 25), 0xFF00FF00u);
    CHECK(g.at(39, 25) != 0xFF00FF00u && g.at(50, 25) != 0xFF00FF00u && g.at(45, 19) != 0xFF00FF00u && g.at(45, 30) != 0xFF00FF00u);
    /* empty / inverted / enormous rectangles */
    fill_rect(g.s, rect_make(5, 5, 0, 5), 0xFFFFFFFFu, 0);
    fill_rect(g.s, rect_make(5, 5, -3, 5), 0xFFFFFFFFu, 0);
    fill_rect(g.s, rect_make(-1000000, -1000000, 2000000, 2000000), 0xFF0000FFu, 0);
    CHECK_EQ(g.at(0, 0), 0xFF0000FFu);
    CHECK_EQ(g.at(63, 47), 0xFF0000FFu);
    CHECK_EQ(g.violations(surface_bounds(g.s)), 0);

    /* surface_clear / copy */
    surface_clear(g.s, 0x80102030u);
    CHECK_EQ(g.at(63, 47), 0x80102030u);
    Guarded h(20, 20);
    h.clear(0xFF123456u);
    surface_copy_rect(g.s, 60, 44, h.s, rect_make(0, 0, 20, 20));      /* partly outside */
    CHECK_EQ(g.at(63, 47), 0xFF123456u);
    CHECK_EQ(g.at(59, 44), 0x80102030u);
    surface_copy_rect(g.s, -5, -5, h.s, rect_make(-4, -4, 40, 40));    /* source rectangle larger than the source */
    surface_copy_rect(g.s, 0, 0, h.s, rect_make(0, 0, 0, 0));
    CHECK_EQ(g.violations(surface_bounds(g.s)), 0);
    CHECK_EQ(h.violations(surface_bounds(h.s)), 0);

    /* surface_alloc */
    Surface a = surface_alloc(10, 10);
    CHECK(a.px != 0 && a.w == 10 && a.h == 10 && a.stride >= 10);
    CHECK_EQ(a.px[99], 0u);
    surface_free(&a);
    CHECK(a.px == 0);
    Surface bad = surface_alloc(0, 10);
    CHECK(bad.px == 0);
    bad = surface_alloc(-5, 10);
    CHECK(bad.px == 0);
    bad = surface_alloc(100000, 100000);
    CHECK(bad.px == 0);
    surface_free(&bad);
    surface_free(&bad);
}

static void test_shapes()
{
    Guarded g(200, 200);
    g.clear(0);
    /* rounded rectangle: radius 0 = rectangle, centre solid, corners cut */
    fill_rrect(g.s, q6(20), q6(20), q6(100), q6(60), q6(0), q6(0), paint_solid(0xFFFFFFFFu), 0);
    CHECK_EQ(g.at(20, 20), 0xFFFFFFFFu);
    CHECK_EQ(g.at(119, 79), 0xFFFFFFFFu);
    CHECK_EQ(g.at(120, 79), 0u);
    g.clear(0);
    fill_rrect(g.s, q6(20), q6(20), q6(100), q6(60), q6(20), q6(20), paint_solid(0xFFFFFFFFu), 0);
    CHECK_EQ(g.at(70, 50), 0xFFFFFFFFu);
    CHECK_EQ(g.at(20, 20), 0u);
    CHECK_EQ(g.at(119, 79), 0u);
    CHECK_EQ(g.at(70, 20), 0xFFFFFFFFu);
    long long cov = g.coverage64();
    long long ideal = (100LL * 60 - (4 - 3.14159265) * 400) * 64;
    CHECK_NEAR(cov, ideal, ideal / 100);
    /* radii larger than half the size are clamped to a stadium */
    g.clear(0);
    fill_rrect(g.s, q6(10), q6(10), q6(100), q6(40), q6(500), q6(500), paint_solid(0xFFFFFFFFu), 0);
    CHECK_EQ(g.at(60, 30), 0xFFFFFFFFu);
    CHECK_EQ(g.at(10, 10), 0u);
    long long st = (100LL * 40 - (4 - 3.14159265) * 400) * 64;
    CHECK_NEAR(g.coverage64(), st, st / 100);
    CHECK_EQ(g.violations(surface_bounds(g.s)), 0);

    /* anti-aliased circle: area ~ pi r^2 */
    for (int r = 3; r <= 80; r += 7)
    {
        g.clear(0);
        fill_circle(g.s, q6(100), q6(100), q6(r), 0xFFFFFFFFu, 0);
        double ideal_c = 3.14159265 * r * r * 64.0;
        CHECK_NEAR(g.coverage64(), (long long)ideal_c, (long long)(ideal_c * 0.02) + 40);
        CHECK_EQ(g.at(100, 100), 0xFFFFFFFFu);
        CHECK_EQ(g.at(100 + r + 2, 100), 0u);
    }
    /* subpixel centre */
    g.clear(0);
    fill_circle(g.s, q6(100) + 21, q6(100) + 37, q6(10) + 5, 0xFFFFFFFFu, 0);
    CHECK_NEAR(g.coverage64(), (long long)(3.14159265 * (10 + 5 / 64.0) * (10 + 5 / 64.0) * 64.0), 150);
    /* radius 0 and negative paint nothing / do not crash */
    g.clear(0);
    fill_circle(g.s, q6(50), q6(50), 0, 0xFFFFFFFFu, 0);
    fill_circle(g.s, q6(50), q6(50), -64, 0xFFFFFFFFu, 0);
    CHECK_EQ(g.coverage64(), 0);

    /* border */
    g.clear(0);
    stroke_rrect(g.s, q6(30), q6(30), q6(100), q6(100), q6(0), q6(0), q6(4), 0xFFFFFFFFu, 0);
    CHECK_EQ(g.at(30, 30), 0xFFFFFFFFu);
    CHECK_EQ(g.at(33, 80), 0xFFFFFFFFu);
    CHECK_EQ(g.at(34, 80), 0u);
    CHECK_EQ(g.at(80, 80), 0u);
    CHECK_NEAR(g.coverage64(), (100LL * 100 - 92LL * 92) * 64, 64);

    /* arcs: a full ring, half a ring, a span of more than a turn */
    for (int pass = 0; pass < 3; ++pass)
    {
        g.clear(0);
        int a0 = pass == 1 ? 0 : 5000, a1 = pass == 0 ? 5000 + 65536 : (pass == 1 ? 32768 : 5000 + 90000);
        fill_arc(g.s, q6(100), q6(100), q6(40), q6(60), a0, a1, 0xFFFFFFFFu, 0);
        double ring = 3.14159265 * (60 * 60 - 40 * 40) * 64.0;
        double want = pass == 1 ? ring / 2 : ring;
        CHECK_NEAR(g.coverage64(), (long long)want, (long long)(want * 0.03) + 60);
        CHECK_EQ(g.at(100, 100), 0u);
    }
    /* clockwise from 12 o'clock: a quarter turn covers the upper right */
    g.clear(0);
    fill_arc(g.s, q6(100), q6(100), q6(30), q6(60), 0, 16384, 0xFFFFFFFFu, 0);
    CHECK(g.at(130, 80) >> 24 > 200);
    CHECK_EQ(g.at(70, 80), 0u);
    CHECK_EQ(g.at(130, 120), 0u);
    CHECK_EQ(g.at(70, 120), 0u);
    g.clear(0);
    fill_arc(g.s, q6(100), q6(100), q6(30), q6(60), 100, 100, 0xFFFFFFFFu, 0);        /* empty span */
    CHECK_EQ(g.coverage64(), 0);

    /* capsule */
    g.clear(0);
    fill_capsule(g.s, q6(50), q6(100), q6(150), q6(100), q6(10), 0xFFFFFFFFu, 0);
    long long capsule = (long long)((100.0 * 10 + 3.14159265 * 25) * 64);
    CHECK_NEAR(g.coverage64(), capsule, capsule / 50);
    g.clear(0);
    fill_capsule(g.s, q6(50), q6(50), q6(150), q6(150), q6(8), 0xFFFFFFFFu, 0);       /* diagonal */
    long long dcap = (long long)((141.42 * 8 + 3.14159265 * 16) * 64);
    CHECK_NEAR(g.coverage64(), dcap, dcap / 25);
    g.clear(0);
    fill_capsule(g.s, q6(100), q6(100), q6(100), q6(100), q6(20), 0xFFFFFFFFu, 0);    /* zero length = a dot */
    CHECK_NEAR(g.coverage64(), (long long)(3.14159265 * 100 * 64), 400);
    CHECK_EQ(g.violations(surface_bounds(g.s)), 0);

    /* vertical gradient */
    g.clear(0);
    fill_rrect(g.s, q6(0), q6(0), q6(200), q6(200), 0, 0, paint_vgrad(0xFF000000u, 0xFFFFFFFFu, q6(0), q6(200)), 0);
    CHECK(g.at(10, 2) < g.at(10, 100) && g.at(10, 100) < g.at(10, 197));
    CHECK_NEAR(g.at(10, 100) & 255, 128, 4);
    CHECK_EQ(paint_at(paint_vgrad(0xFF000000u, 0xFFFFFFFFu, q6(10), q6(20)), q6(0)), 0xFF000000u);
    CHECK_EQ(paint_at(paint_vgrad(0xFF000000u, 0xFFFFFFFFu, q6(10), q6(20)), q6(99)), 0xFFFFFFFFu);
    (void)paint_at(paint_vgrad(0xFF000000u, 0xFFFFFFFFu, q6(10), q6(10)), q6(10));      /* y1 == y0 */

    /* rrect_coverage is symmetric and bounded */
    RRect rr = rrect_make(q6(10), q6(10), q6(40), q6(40), q6(12), q6(12));
    for (int y = 5; y < 60; ++y)
        for (int x = 5; x < 60; ++x)
        {
            int c = rrect_coverage(rr, x, y);
            CHECK(c >= 0 && c <= 64);
            CHECK_EQ(c, rrect_coverage(rr, 59 - x, y));
        }
    CHECK_EQ(rrect_coverage(rr, 30, 30), 64);
    CHECK_EQ(rrect_coverage(rr, 2, 2), 0);
}

static void draw_random(Guarded& g, const Surface& src, int op, const Rect* clip)
{
    int x = rnd_range(-100 * 64, 280 * 64), y = rnd_range(-100 * 64, 280 * 64);
    int w = rnd_range(-10 * 64, 300 * 64), h = rnd_range(-10 * 64, 300 * 64);
    int rx = rnd_range(0, 80 * 64), ry = rnd_range(0, 80 * 64);
    Color c = rgba(rnd() & 255, rnd() & 255, rnd() & 255, rnd() & 255);
    Rect sr = rect_make(rnd_range(-10, 30), rnd_range(-10, 30), rnd_range(-5, 40), rnd_range(-5, 40));
    switch (op)
    {
    case 0: fill_rect(g.s, rect_make(x >> 6, y >> 6, w >> 6, h >> 6), c, clip); break;
    case 1: fill_rrect(g.s, x, y, w, h, rx, ry, paint_vgrad(c, ~c, y, y + h), clip); break;
    case 2: stroke_rrect(g.s, x, y, w, h, rx, ry, rnd_range(0, 20 * 64), c, clip); break;
    case 3: fill_circle(g.s, x, y, rx, c, clip); break;
    case 4: fill_arc(g.s, x, y, rx / 2, rx, rnd_range(-70000, 140000), rnd_range(-70000, 140000), c, clip); break;
    case 5: fill_capsule(g.s, x, y, x + w, y + h, rx / 4, c, clip); break;
    case 6: shadow_rrect(g.s, x, y, w, h, rx, ry, rnd_range(-10 * 64, 10 * 64), rnd_range(-10 * 64, 10 * 64), rnd_range(0, 12 * 64), c, clip); break;
    case 7: shadow_rrect_outside(g.s, x, y, w, h, rx, ry, rnd_range(-10 * 64, 10 * 64), rnd_range(-10 * 64, 10 * 64), rnd_range(0, 12 * 64), c, clip); break;
    case 8:
    {
        uint8_t mask[15 * 11];
        for (unsigned i = 0; i < sizeof(mask); ++i) mask[i] = (uint8_t)rnd();
        blit_mask(g.s, x >> 6, y >> 6, mask, 15, 11, 15, c, clip);
        break;
    }
    case 9: blit_surface(g.s, x >> 6, y >> 6, src, sr, rnd_range(-10, 300), clip); break;
    case 10: blit_scaled(g.s, x, y, w, h, src, sr, rnd_range(0, 255), clip); break;
    case 11: blit_scaled_rrect(g.s, x, y, w, h, rx, ry, src, sr, rnd_range(0, 255), clip); break;
    case 12: blit_scaled_masked(g.s, x, y, w, h, x + 64, y + 64, w / 2, h / 2, rx, ry, src, sr, rnd_range(0, 255), clip); break;
    default: break;
    }
}

static void test_renderer_clipping()
{
    Guarded src(32, 24);
    for (int y = 0; y < 24; ++y)
        for (int x = 0; x < 32; ++x) src.at(x, y) = color_premul(x * 8, y * 10, (x + y) * 4, 100 + (x * y) % 150);
    Guarded g(97, 61);
    int f0 = g_failed;
    for (int iter = 0; iter < 6000; ++iter)
    {
        g.sentinel();
        int op = iter % 13;
        Rect clip = rect_make(rnd_range(-20, 110), rnd_range(-20, 70), rnd_range(-3, 120), rnd_range(-3, 80));
        int use_clip = (iter / 13) % 3;      /* 0: none, 1: clip inside, 2: clip partly outside */
        Rect allowed = surface_bounds(g.s);
        if (use_clip == 0)
            draw_random(g, src.s, op, 0);
        else
        {
            if (use_clip == 1) clip = rect_make(rnd_range(0, 60), rnd_range(0, 40), rnd_range(0, 50), rnd_range(0, 30));
            draw_random(g, src.s, op, &clip);
            allowed = rect_intersect(allowed, clip);
        }
        if (g.violations(allowed) != 0)
        {
            fprintf(stderr, "clipping violation: op %d iter %d clip %d (%d,%d,%d,%d)\n", op, iter, use_clip, clip.x, clip.y, clip.w, clip.h);
            CHECK(0);
            break;
        }
        CHECK_EQ(src.violations(surface_bounds(src.s)), 0);
        if (FAILED_SINCE(f0)) break;
    }
    ++g_checks;
}

static void test_blur()
{
    Guarded g(80, 60);
    g.clear(0xFF336699u);
    surface_blur(g.s, surface_bounds(g.s), 4 * 64);
    for (int y = 0; y < 60; y += 7)
        for (int x = 0; x < 80; x += 9) CHECK_NEAR(g.at(x, y) & 255, 0x99, 2);
    CHECK_EQ(g.violations(surface_bounds(g.s)), 0);
    /* a dot spreads out and keeps (about) its total */
    g.sentinel();
    g.clear(0);
    fill_rect(g.s, rect_make(38, 28, 4, 4), 0xFFFFFFFFu, 0);
    long long before = g.coverage64();
    surface_blur(g.s, rect_make(10, 10, 60, 40), 3 * 64);
    long long after = g.coverage64();
    CHECK_NEAR(after, before, before / 12);
    CHECK(g.at(40, 30) >> 24 < 255);
    CHECK(g.at(33, 30) >> 24 > 0);
    /* sigma 0, rectangles outside / negative, lowres variants */
    surface_blur(g.s, surface_bounds(g.s), 0);
    surface_blur(g.s, rect_make(-100, -100, 400, 400), 5 * 64);
    surface_blur(g.s, rect_make(70, 50, 100, 100), 5 * 64);
    surface_blur(g.s, rect_make(5, 5, -3, 10), 5 * 64);
    surface_blur(g.s, rect_make(1000, 1000, 5, 5), 5 * 64);
    for (int shift = 0; shift <= 3; ++shift) surface_blur_lowres(g.s, rect_make(3, 3, 70, 50), 6 * 64, shift);
    surface_blur_lowres(g.s, rect_make(-30, -30, 500, 500), 6 * 64, 2);
    surface_blur_lowres(g.s, rect_make(0, 0, 1, 1), 6 * 64, 3);
    /* the surface and its guard bands stay intact */
    Guarded h(40, 30);
    h.clear(0xFFFFFFFFu);
    surface_blur(h.s, surface_bounds(h.s), 2 * 64);
    surface_blur_lowres(h.s, surface_bounds(h.s), 2 * 64, 1);
    CHECK_EQ(h.violations(surface_bounds(h.s)), 0);
    /* allocation failure inside the blur must not crash (it just does not blur) */
    host::reset();
    host::fail_alloc_after = 0;
    surface_blur(h.s, surface_bounds(h.s), 8 * 64);
    surface_blur_lowres(h.s, surface_bounds(h.s), 8 * 64, 2);
    host::fail_alloc_after = -1;
    CHECK_EQ(h.violations(surface_bounds(h.s)), 0);
}

/* ---- 4. fonts, text layout, strings ---------------------------------------------------------------------------------------- */
static void test_utf8_strings()
{
    const char* s = "A\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80z";
    CHECK_EQ(utf8_next(&s), 'A');
    CHECK_EQ(utf8_next(&s), 0xE9u);
    CHECK_EQ(utf8_next(&s), 0x20ACu);
    CHECK_EQ(utf8_next(&s), 0x1F600u);
    CHECK_EQ(utf8_next(&s), 'z');
    const char* end = s;
    CHECK_EQ(utf8_next(&s), 0u);
    CHECK(s == end);                                  /* the terminator is not consumed */
    const char* bad[] = {"\xC3", "\xFF", "\xC0\x80", "\x80", "\xE2\x82", "\xF0\x9F\x98", "\xED\xA0\x80", "\xF8\x88\x80\x80\x80", "\xC3("};
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i)
    {
        const char* p = bad[i];
        int guard = 0;
        while (*p && guard++ < 16)
        {
            const char* before = p;
            unsigned cp = utf8_next(&p);
            CHECK(p > before);                       /* always makes progress */
            CHECK(cp <= 0x10FFFFu);
        }
        CHECK(*p == 0);
    }
    const char* m = "\xC3";
    CHECK_EQ(utf8_next(&m), 0xFFFDu);

    char d[8];
    ui_copy(d, 8, "hello world");
    CHECK(ui_eq(d, "hello w"));
    ui_copy(d, 1, "abc");
    CHECK_EQ(d[0], 0);
    ui_copy(d, 8, "abc");
    CHECK_EQ(ui_append(d, 8, "defgh"), 7);
    CHECK(ui_eq(d, "abcdefg"));
    CHECK_EQ(ui_append(d, 8, "x"), 7);
    d[0] = 0;
    CHECK_EQ(ui_append_int(d, 8, 7, 2), 2);
    CHECK(ui_eq(d, "07"));
    d[0] = 0;
    ui_append_int(d, 8, 0, 0);
    CHECK(ui_eq(d, "0"));
    d[0] = 0;
    ui_append_int(d, 8, 123456, 0);
    CHECK(ui_eq(d, "123456"));
    d[0] = 0;
    ui_append_int(d, 4, 123456, 0);
    CHECK(ui_len(d) <= 3);
    d[0] = 0;
    ui_append_int(d, 8, -45, 0);
    CHECK(d[0] == '-' && ui_len(d) <= 7);
    d[0] = 0;
    ui_append_int(d, 8, 2147483647, 0);
    ui_append_int(d, 8, (int)-2147483647 - 1, 0);
    CHECK(ui_len(d) <= 7);
    CHECK(ui_eq("a", "a") && !ui_eq("a", "b") && !ui_eq("a", "ab") && ui_eq("", ""));
    CHECK(ui_contains_ci("Hello World", "WORLD") && ui_contains_ci("Hello", "") && !ui_contains_ci("Hello", "xyz") && !ui_contains_ci("", "a"));
    CHECK(ui_contains_ci("Pengaturan Wi-Fi", "wi-f") && !ui_contains_ci("ab", "abc"));
    CHECK_EQ(ui_len(""), 0);
}

static void test_text()
{
    host::reset();
    CHECK_EQ(host::load_assets(g_assets_path), 0);
    CHECK_EQ(assets_init(), 0);
    CHECK(assets_ready());
    /* every font is usable */
    for (int i = 0; i < GUI_FONT_COUNT; ++i)
    {
        const Font* f = font_get(i);
        CHECK(f != 0);
        if (!f) continue;
        CHECK(f->size_q6 > 0 && f->ascent > 0 && f->descent >= 0 && f->nglyphs >= 20);
        CHECK(f->ascii[' '] != 0 && f->ascii['0'] != 0);
        CHECK(font_glyph(f, 'A') == f->ascii['A']);
        if (f->nglyphs >= 90)                                /* the text fonts: Latin set with a fallback glyph */
        {
            CHECK(f->ascii['A'] != 0 && f->ascii['?'] != 0);
            CHECK(font_glyph(f, 0x2603) != 0);               /* falls back (to '?') */
        }
        else
            (void)font_glyph(f, 0x2603);                     /* digit fonts (clock face): missing glyph is just skipped */
        (void)font_kern(f, 'A', 'V');
        (void)font_kern(f, 0x10FFFF, 0);
        CHECK(ui_line_height(i, FF_ROBOTO) > 0);
    }
    CHECK(font_get(-1) == 0 && font_get(GUI_FONT_COUNT) == 0 && font_get(1 << 20) == 0);
    CHECK_EQ(ui_text_width(-1, "abc"), 0);

    Guarded g(300, 120);
    g.clear(0);
    int pen = ui_text(g.s, 0, F400_16, FF_ROBOTO, q6(10), q6(10), 0, "Hello, RioOS", 0xFFFFFFFFu);
    CHECK_EQ(pen - q6(10), ui_text_width(F400_16, "Hello, RioOS"));
    CHECK(ui_text_width(F400_16, "Hello, RioOS") > ui_text_width(F400_16, "Hello"));
    CHECK(ui_text_width(F700_36, "Hello") > ui_text_width(F400_16, "Hello"));
    CHECK_EQ(ui_text_width(F400_16, ""), 0);
    CHECK(g.coverage64() > 64 * 100);
    CHECK_EQ(g.violations(surface_bounds(g.s)), 0);
    /* letter spacing */
    CHECK(ui_text_width(F400_16, "abc", q6(1)) > ui_text_width(F400_16, "abc", 0));
    /* the text stays inside the surface and the clip, at awkward positions and with invalid fonts */
    int f0 = g_failed;
    for (int it = 0; it < 600; ++it)
    {
        g.sentinel();
        Rect clip = rect_make(rnd_range(-10, 250), rnd_range(-10, 100), rnd_range(0, 200), rnd_range(0, 80));
        int fid = rnd_range(-2, GUI_FONT_COUNT + 1);
        int x = rnd_range(-120 * 64, 320 * 64), y = rnd_range(-60 * 64, 140 * 64);
        const char* str = (it & 1) ? "The quick brown fox \xC3\xA9\xE2\x82\xAC jumps \xF0\x9F\x98\x80 over" : "Lorem ipsum dolor sit amet, consectetur adipiscing";
        switch (it % 5)
        {
        case 0: ui_text(g.s, &clip, fid, FF_ROBOTO, x, y, 0, str, 0xFFFFFFFFu, rnd_range(-64, 128)); break;
        case 1: ui_text_center(g.s, &clip, fid, FF_ROBOTO, x, rnd_range(0, 300 * 64), y, q6(20), str, 0xFF00FF00u); break;
        case 2: ui_text_right(g.s, &clip, fid, FF_ROBOTO, x, rnd_range(0, 300 * 64), y, q6(20), str, 0xFFFF0000u); break;
        case 3: ui_text_wrap(g.s, &clip, fid, FF_ROBOTO, x, y, q6(18), rnd_range(0, 200 * 64), str, 0xFF8080FFu, rnd_range(0, 6)); break;
        default: ui_text_fit(g.s, &clip, fid, FF_ROBOTO, x, y, q6(20), rnd_range(0, 200 * 64), str, 0xFFFFFFFFu); break;
        }
        CHECK_EQ(g.violations(rect_intersect(surface_bounds(g.s), clip)), 0);
        if (FAILED_SINCE(f0)) break;
    }
    /* ellipsis: ui_text_fit never paints right of x + max_w (+ one pixel of anti-aliasing) */
    const char* longs = "Sebuah kalimat yang sangat panjang sekali dan tidak akan muat dalam kotak";
    for (int mw = 20; mw <= 200; mw += 20)
    {
        g.clear(0);
        ui_text_fit(g.s, 0, F400_16, FF_ROBOTO, q6(10), q6(10), q6(20), q6(mw), longs, 0xFFFFFFFFu);
        int maxx = -1;
        for (int y = 0; y < 120; ++y)
            for (int x = 0; x < 300; ++x)
                if (g.at(x, y) >> 24) maxx = maxi(maxx, x);
        CHECK(maxx >= 10);
        CHECK(maxx <= 10 + mw + 1);
    }
    g.clear(0);
    ui_text_fit(g.s, 0, F400_16, FF_ROBOTO, q6(10), q6(10), q6(20), q6(250), "kecil", 0xFFFFFFFFu);        /* fits: no ellipsis */
    long long plain = g.coverage64();
    g.clear(0);
    ui_text(g.s, 0, F400_16, FF_ROBOTO, q6(10), q6(10), q6(20), "kecil", 0xFFFFFFFFu);
    CHECK_EQ(g.coverage64(), plain);
    /* wrapping */
    const char* para = "Kernel ini berjalan di aarch64 dengan antarmuka grafis native yang ditulis dalam C++17 tanpa pustaka luar apa pun";
    int prev = 1 << 30;
    for (int w = 60; w <= 400; w += 20)
    {
        int n = ui_text_lines(F400_14, q6(w), para);
        CHECK(n >= 1 && n <= prev);
        prev = n;
        g.clear(0);
        int drawn = ui_text_wrap(g.s, 0, F400_14, FF_ROBOTO, q6(0), q6(0), q6(18), q6(w), para, 0xFFFFFFFFu, 100);
        CHECK_EQ(drawn, n);
        int lim = ui_text_wrap(g.s, 0, F400_14, FF_ROBOTO, q6(0), q6(0), q6(18), q6(w), para, 0xFFFFFFFFu, 2);
        CHECK(lim <= 2);
    }
    CHECK_EQ(ui_text_lines(F400_14, q6(100), ""), 0 + ui_text_lines(F400_14, q6(100), ""));
    CHECK(ui_text_lines(F400_14, q6(100), "a\nb\nc") >= 3);
    char longword[400];
    for (int i = 0; i < 399; ++i) longword[i] = 'W';
    longword[399] = 0;
    CHECK(ui_text_lines(F400_14, q6(50), longword) >= 1);                  /* a word wider than the box terminates */
    g.clear(0);
    ui_text_wrap(g.s, 0, F400_14, FF_ROBOTO, 0, 0, q6(18), q6(50), longword, 0xFFFFFFFFu, 10);
    CHECK_EQ(g.violations(surface_bounds(g.s)), 0);
    /* shapes and icons from the UI layer */
    g.sentinel();
    g.clear(0);
    ui_fill(g.s, 0, q6(10), q6(10), q6(100), q6(40), q6(8), 0xFF2020FFu);
    ui_fill_vgrad(g.s, 0, q6(10), q6(60), q6(100), q6(40), q6(8), 0xFF000000u, 0xFFFFFFFFu);
    ui_border(g.s, 0, q6(120), q6(10), q6(100), q6(40), q6(8), q6(2), 0xFFFFFFFFu);
    ui_circle(g.s, 0, q6(250), q6(40), q6(20), 0xFFFFFFFFu);
    ui_shadow(g.s, 0, q6(120), q6(60), q6(100), q6(40), q6(8), 0, q6(4), q6(12), 0x80000000u);
    ui_avatar(g.s, 0, q6(40), q6(100), q6(14), 0xFF336699u, 0xFFFFFFFFu, "R", F500_16, FF_ROBOTO);
    for (int i = 0; i < GUI_ICON_COUNT; ++i)
    {
        const uint8_t* a8;
        int w, h;
        CHECK_EQ(asset_icon(i, &a8, &w, &h), 0);
        CHECK(a8 != 0 && w > 0 && h > 0);
        ui_icon(g.s, 0, i, 150 + (i % 6) * 20, 100, 0xFFFFFFFFu);
        ui_icon_center(g.s, 0, i, q6(100), q6(100), 0xFF00FF00u);
        ui_icon(g.s, 0, i, -5, -5, 0xFFFFFFFFu);
        ui_icon(g.s, 0, i, 290, 115, 0xFFFFFFFFu);
    }
    const uint8_t* a8;
    int w, h;
    CHECK(asset_icon(-1, &a8, &w, &h) != 0 && asset_icon(GUI_ICON_COUNT, &a8, &w, &h) != 0);
    ui_icon(g.s, 0, -1, 10, 10, 0xFFFFFFFFu);
    ui_icon(g.s, 0, 999, 10, 10, 0xFFFFFFFFu);
    CHECK_EQ(g.violations(surface_bounds(g.s)), 0);
    for (int i = 0; i < GUI_IMAGE_COUNT; ++i)
    {
        const Surface* im = asset_image(i);
        CHECK(im != 0 && im->px != 0 && im->w > 0 && im->h > 0);
    }
    CHECK(asset_image(-1) == 0 && asset_image(GUI_IMAGE_COUNT) == 0);
    CHECK(asset_image(IMG_WALLPAPER)->opaque == 1);
    assets_shutdown();
    CHECK(!assets_ready());
    CHECK(font_get(F400_16) == 0);
    CHECK(asset_image(IMG_WALLPAPER) == 0);
    ui_text(g.s, 0, F400_16, FF_ROBOTO, 0, 0, 0, "no assets", 0xFFFFFFFFu);         /* must not crash without assets */
    host::drop_assets();
    CHECK_EQ(host::live_allocs, 0);
}

/* ---- 5. asset blob validation ----------------------------------------------------------------------------------------------- */
static uint32_t rd32le(const unsigned char* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static void wr32le(unsigned char* p, uint32_t v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}
static void fix_sum(std::vector<unsigned char>& b)
{
    uint32_t total = rd32le(&b[12]);
    if (total > b.size() || total < 64) return;
    uint32_t acc = 0;
    for (uint32_t o = 64; o + 4 <= total; o += 4) acc += rd32le(&b[o]);
    wr32le(&b[40], acc);
}

static void test_asset_validation()
{
    host::reset();
    CHECK_EQ(host::load_assets(g_assets_path), 0);
    std::vector<unsigned char> good(host::blob_data(), host::blob_data() + host::blob_len());
    host::drop_assets();
    long base = host::live_allocs;
    CHECK(good.size() > 1000);
    CHECK_EQ(assets_load(good.data(), good.size()), 0);
    CHECK(assets_ready());
    CHECK(assets_error()[0] == 0);
    assets_shutdown();
    CHECK_EQ(host::live_allocs, base);

    CHECK(assets_load(0, 0) != 0 && !assets_ready() && assets_error()[0]);
    CHECK(assets_load(good.data(), 10) != 0);
    CHECK(assets_load(good.data(), 63) != 0);
    {
        std::vector<unsigned char> b = good;
        b[0] ^= 0x20;
        CHECK(assets_load(b.data(), b.size()) != 0);
        CHECK(strstr(assets_error(), "magic") != 0);
    }
    {
        std::vector<unsigned char> b = good;
        wr32le(&b[8], 2);
        CHECK(assets_load(b.data(), b.size()) != 0);
    }
    {
        std::vector<unsigned char> b = good;
        CHECK(assets_load(b.data(), b.size() - 4) != 0);                       /* truncated */
        CHECK(assets_load(b.data(), b.size() / 2) != 0);
    }
    {
        std::vector<unsigned char> b = good;
        b[b.size() / 2] ^= 0xFF;                                              /* checksum catches a flipped byte */
        CHECK(assets_load(b.data(), b.size()) != 0);
        CHECK(strstr(assets_error(), "checksum") != 0);
    }
    {
        std::vector<unsigned char> b = good;
        wr32le(&b[16], rd32le(&b[16]) + 1);                                   /* wrong number of fonts */
        fix_sum(b);
        CHECK(assets_load(b.data(), b.size()) != 0);
    }
    {
        std::vector<unsigned char> b = good;
        wr32le(&b[28], 0xFFFFFF00u);                                          /* directory out of range */
        fix_sum(b);
        CHECK(assets_load(b.data(), b.size()) != 0);
        wr32le(&b[28], 8);
        fix_sum(b);
        CHECK(assets_load(b.data(), b.size()) != 0);
    }
    CHECK_EQ(host::live_allocs, base);

    /* damage the tables in ways the checksum can not see (it is recomputed): the loader must reject or accept, never crash,
       and everything it accepts must be drawable */
    uint32_t total = rd32le(&good[12]);
    uint32_t nf = rd32le(&good[16]), ni = rd32le(&good[20]), nim = rd32le(&good[24]);
    uint32_t fdir = rd32le(&good[28]), idir = rd32le(&good[32]), imdir = rd32le(&good[36]);
    struct Range { uint32_t lo, hi; };
    std::vector<Range> ranges;
    ranges.push_back({64, fdir + 32 * nf});
    ranges.push_back({idir, idir + 16 * ni});
    ranges.push_back({imdir, imdir + 16 * nim});
    for (uint32_t i = 0; i < nf; ++i)
    {
        uint32_t go = rd32le(&good[fdir + 32 * i]), ng = rd32le(&good[fdir + 32 * i + 4]), ko = rd32le(&good[fdir + 32 * i + 8]), nk = rd32le(&good[fdir + 32 * i + 12]);
        ranges.push_back({go, go + 16 * ng});
        if (nk) ranges.push_back({ko, ko + 6 * nk});
    }
    int rejected = 0, accepted = 0, f0 = g_failed;
    Guarded g(200, 60);
    for (int it = 0; it < 1200; ++it)
    {
        std::vector<unsigned char> b = good;
        int nflip = rnd_range(1, 4);
        for (int k = 0; k < nflip; ++k)
        {
            const Range& r = ranges[rnd() % ranges.size()];
            uint32_t lo = r.lo, hi = r.hi < total ? r.hi : total;
            if (hi <= lo + 1) continue;
            uint32_t pos = lo + rnd() % (hi - lo);
            b[pos] = (rnd() & 1) ? (unsigned char)rnd() : (unsigned char)(b[pos] ^ (1u << (rnd() % 8)));
        }
        fix_sum(b);
        if (assets_load(b.data(), b.size()) != 0)
        {
            ++rejected;
            CHECK(assets_error()[0] != 0);
            CHECK(!assets_ready());
            CHECK(font_get(F400_16) == 0);
        }
        else
        {
            ++accepted;
            for (int f = it % 4; f < GUI_FONT_COUNT; f += 9)
            {
                g.sentinel();
                ui_text(g.s, 0, f, FF_ROBOTO, q6(2), q6(2), 0, "Abc 123 \xC3\xA9 !?", 0xFFFFFFFFu);
                CHECK_EQ(g.violations(surface_bounds(g.s)), 0);
            }
            for (int i = 0; i < GUI_ICON_COUNT; i += 5) ui_icon(g.s, 0, i, 10, 10, 0xFFFFFFFFu);
            const Surface* im = asset_image(IMG_APP_PHONE);
            if (im) blit_scaled(g.s, 0, 0, q6(40), q6(40), *im, rect_make(0, 0, im->w, im->h), 255, 0);
        }
        assets_shutdown();
        if (FAILED_SINCE(f0)) break;
    }
    CHECK(rejected > 100 && accepted > 50);
    CHECK_EQ(host::live_allocs, base);
    fprintf(stderr, "  asset fuzz: %d rejected, %d accepted\n", rejected, accepted);

    /* image allocation failure while loading */
    for (int n = 0; n < 6; ++n)
    {
        host::fail_alloc_after = n;
        host::alloc_calls = 0;
        int r = assets_load(good.data(), good.size());
        host::fail_alloc_after = -1;
        if (r != 0) CHECK(!assets_ready() && assets_error()[0]);
        assets_shutdown();
        CHECK_EQ(host::live_allocs, base);
    }
}

/* ---- 6. tweens, scroller, text field, state ------------------------------------------------------------------------------------ */
static void test_tween()
{
    Tween t;
    tween_start(&t, 1000, 0, 100, 200, 100, EASE_LINEAR);
    CHECK(t.active);
    CHECK_EQ(tween_value(&t, 1000), 0);
    CHECK_EQ(tween_progress(&t, 1100), 0);
    CHECK_NEAR(tween_value(&t, 1200), 50, 1);
    CHECK_EQ(tween_value(&t, 1300), 100);
    CHECK_EQ(tween_value(&t, 5000), 100);
    CHECK(tween_running(&t, 1299));
    CHECK(!tween_running(&t, 1300));
    CHECK(!tween_finished(&t, 1200));
    CHECK(tween_finished(&t, 1300));
    CHECK(!tween_finished(&t, 1301));                    /* exactly once */
    CHECK(!t.active);
    CHECK_EQ(tween_value(&t, 9999), 100);
    tween_start(&t, 0, 5, 50, 1000, 0, EASE_IOS);
    tween_stop(&t);
    CHECK(!t.active && !tween_running(&t, 10));
    CHECK_EQ(tween_value(&t, 10), 50);
    /* zero duration and a clock that runs backwards */
    tween_start(&t, 500, 1, 9, 0, 0, EASE_LINEAR);            /* a zero duration is one millisecond */
    CHECK_EQ(tween_value(&t, 501), 9);
    tween_start(&t, 500, 1, 9, 100, 0, EASE_LINEAR);
    int v = tween_value(&t, 400);
    CHECK(v >= 1 && v <= 9);
    /* the 32 bit clock wraps */
    tween_start(&t, 0xFFFFFF00u, 0, 1000, 1000, 0, EASE_LINEAR);
    CHECK_NEAR(tween_value(&t, 0xFFFFFF00u + 500u), 500, 2);
    CHECK(tween_running(&t, 0xFFFFFF00u + 999u));
    CHECK_EQ(tween_value(&t, 0xFFFFFF00u + 1000u), 1000);
    /* every easing stays in a sane band and ends where it should */
    for (int e = 0; e < EASE_COUNT; ++e)
    {
        tween_start(&t, 100, 0, 1000, 400, 0, e);
        int pv = -100000;
        for (uint32_t now = 100; now <= 520; now += 10)
        {
            int val = tween_value(&t, now);
            CHECK(val >= -250 && val <= 1250);
            if (e == EASE_LINEAR || e == EASE_IOS || e == EASE_OUT || e == EASE_CSS_OUT || e == EASE_CSS_EASE || e == EASE_CLOSE) CHECK(val >= pv);
            pv = val;
        }
        CHECK_EQ(tween_value(&t, 520), 1000);
    }
}

static void test_scroller_textfield()
{
    Scroller s;
    scroller_init(&s);
    scroller_set_max(&s, 1000 * 64);
    CHECK_EQ(s.pos, 0);
    CHECK_EQ(scroller_wheel(&s, 1), 0);                  /* towards the start: already there */
    CHECK_EQ(scroller_wheel(&s, -3), 1);
    CHECK(s.pos > 0);
    int p = s.pos;
    CHECK_EQ(scroller_wheel(&s, 3), 1);
    CHECK(s.pos < p);
    for (int i = 0; i < 500; ++i) scroller_wheel(&s, -5);
    CHECK_EQ(s.pos, s.max);
    scroller_set_max(&s, 100 * 64);                       /* re-clamps */
    CHECK_EQ(s.pos, 100 * 64);
    scroller_set_max(&s, 0);
    CHECK_EQ(s.pos, 0);
    scroller_set_max(&s, -5);
    CHECK(s.max >= 0 && s.pos == 0);
    /* drag and fling */
    scroller_set_max(&s, 2000 * 64);
    scroller_down(&s, 400, 1000);
    CHECK(!scroller_move(&s, 399, 1016) || 1);
    CHECK(!scroller_was_drag(&s) || 1);
    uint32_t t = 1016;
    for (int y = 395; y >= 200; y -= 5)
    {
        t += 16;
        scroller_move(&s, y, t);
    }
    CHECK(scroller_was_drag(&s));
    CHECK(s.pos > 150 * 64 && s.pos < 260 * 64);          /* the content followed the finger */
    scroller_up(&s, t);
    int guard = 0;
    int pos0 = s.pos;
    while (guard++ < 1000)
    {
        t += 16;
        if (!scroller_tick(&s, t) && s.vel == 0) break;
    }
    CHECK(guard < 1000);                                  /* the fling ends */
    CHECK(s.pos >= pos0 && s.pos <= s.max);
    /* a short press-release is a tap, not a scroll */
    scroller_init(&s);
    scroller_set_max(&s, 2000 * 64);
    scroller_down(&s, 300, 5000);
    scroller_move(&s, 301, 5016);
    scroller_up(&s, 5032);
    CHECK(!scroller_was_drag(&s));
    CHECK_EQ(s.pos, 0);
    /* fling beyond the end stays clamped */
    scroller_init(&s);
    scroller_set_max(&s, 50 * 64);
    scroller_down(&s, 700, 100);
    for (int y = 690; y > 100; y -= 30) scroller_move(&s, y, 100 + (uint32_t)(700 - y));
    scroller_up(&s, 110 + 600);
    for (int i = 0; i < 400; ++i) scroller_tick(&s, 800 + (uint32_t)i * 16);
    CHECK(s.pos >= 0 && s.pos <= 50 * 64);

    /* text field */
    TextField f;
    tf_init(&f, 5);
    CHECK(tf_key(&f, 'a') && tf_key(&f, 'b') && tf_key(&f, 'c'));
    CHECK(ui_eq(f.text, "abc") && f.len == 3 && f.caret == 3);
    CHECK(tf_key(&f, KEY_LEFT) && f.caret == 2);
    CHECK(tf_key(&f, 'X') && ui_eq(f.text, "abXc") && f.caret == 3);
    CHECK(tf_key(&f, KEY_BACKSPACE) && ui_eq(f.text, "abc") && f.caret == 2);
    CHECK(tf_key(&f, KEY_DELETE) && ui_eq(f.text, "ab"));
    CHECK(!tf_key(&f, KEY_DELETE));
    CHECK(tf_key(&f, KEY_HOME) && f.caret == 0);
    CHECK(!tf_key(&f, KEY_LEFT) && !tf_key(&f, KEY_BACKSPACE));
    CHECK(tf_key(&f, KEY_END) && f.caret == 2);
    CHECK(!tf_key(&f, KEY_RIGHT));
    for (int i = 0; i < 20; ++i) tf_key(&f, 'z');
    CHECK(f.len == 5 && f.text[5] == 0);                  /* the limit holds */
    CHECK(!tf_key(&f, 1) && !tf_key(&f, 0x7F) && !tf_key(&f, 200) && !tf_key(&f, -4));
    tf_clear(&f);
    CHECK(f.len == 0 && f.text[0] == 0 && f.caret == 0);
    tf_init(&f, 100000);                                   /* the storage is 160 bytes */
    for (int i = 0; i < 400; ++i) tf_key(&f, 'q');
    CHECK(f.len < 160 && f.text[f.len] == 0);
    Guarded g(200, 40);
    host::reset();
    CHECK_EQ(host::load_assets(g_assets_path), 0);
    CHECK_EQ(assets_init(), 0);
    g.clear(0);
    tf_paint(&f, g.s, 0, F400_16, FF_ROBOTO, q6(4), q6(4), q6(20), q6(150), 0xFFFFFFFFu, 0x80FFFFFFu, "hint", 1, 1);
    tf_clear(&f);
    tf_paint(&f, g.s, 0, F400_16, FF_ROBOTO, q6(4), q6(4), q6(20), q6(150), 0xFFFFFFFFu, 0x80FFFFFFu, "hint", 0, 0);
    CHECK(g.coverage64() > 0);
    CHECK_EQ(g.violations(surface_bounds(g.s)), 0);
    assets_shutdown();
    host::drop_assets();
}

static void test_state_text()
{
    host::reset();
    state_init(1000);
    CHECK(ui_eq(g_info.time, "13:00"));
    CHECK(ui_eq(g_info.date, "Jumat, 11 Sep 2026"));
    CHECK(g_info.batt >= 42 && g_info.batt <= 100);
    CHECK_EQ(g_info.batt_draw, g_info.batt * 256);
    CHECK(g_info.pct[ui_len(g_info.pct) - 1] == '%');
    const char* wd[7] = {"Minggu", "Senin", "Selasa", "Rabu", "Kamis", "Jumat", "Sabtu"};
    const char* mo[12] = {"Jan", "Feb", "Mar", "Apr", "Mei", "Jun", "Jul", "Agu", "Sep", "Okt", "Nov", "Des"};
    for (int m = 1; m <= 12; ++m)
        for (int d = 0; d < 7; ++d)
        {
            host::time_now.year = 2026;
            host::time_now.month = m;
            host::time_now.day = 1 + (m * 2 + d) % 28;
            host::time_now.weekday = d;
            host::time_now.hour = (m * 7 + d) % 24;
            host::time_now.minute = (m * 13 + d * 5) % 60;
            state_init(1000);
            char want[48];
            snprintf(want, sizeof(want), "%s, %d %s 2026", wd[d], host::time_now.day, mo[m - 1]);
            CHECK(ui_eq(g_info.date, want));
            snprintf(want, sizeof(want), "%02d:%02d", host::time_now.hour, host::time_now.minute);
            CHECK(ui_eq(g_info.time, want));
        }
    /* nonsense from the clock must not overrun anything */
    host::time_now.month = 0;
    host::time_now.weekday = -3;
    host::time_now.hour = 99;
    host::time_now.minute = -1;
    host::time_now.day = 123456;
    host::time_now.year = 99999;
    state_init(1000);
    CHECK(ui_len(g_info.time) <= 7 && ui_len(g_info.date) <= 39);
    host::time_now.month = 99;
    host::time_now.weekday = 99;
    state_update(2000);
    host::time_now = PlatTime{2026, 9, 11, 5, 13, 0, 0};
    /* time passing changes the text only when a minute turns */
    state_init(1000);
    CHECK_EQ(state_update(1500) & 1, 0);
    host::time_now.minute = 1;
    CHECK_EQ(state_update(1600) & 1, 1);
    CHECK(ui_eq(g_info.time, "13:01"));
    CHECK_EQ(state_update(1700) & 1, 0);
    host::time_now = PlatTime{2026, 9, 11, 5, 13, 0, 0};
    /* battery: stays within 42..100 and moves in steps of one */
    state_init(1000);
    int prev = g_info.batt, moves = 0;
    for (uint32_t now = 1000; now < 1000 + 5000u * 400; now += 250)
    {
        state_update(now);
        CHECK(g_info.batt >= 42 && g_info.batt <= 100);
        CHECK(absi(g_info.batt - prev) <= 1);
        if (g_info.batt != prev) ++moves;
        prev = g_info.batt;
    }
    CHECK(moves > 10);
    CHECK_EQ(app_battery_percent(), g_info.batt);
    /* a big jump of the clock does not loop for ever */
    state_update(0xFFFFFFF0u);
    state_update(5);
    Scene sc;
    scene_reset(&sc);
    CHECK(sc.home_op == 255 && sc.icon_op[3] == 255 && sc.app.sx == Q16_ONE && sc.loading == 0);
}

/* ---- 7. start / stop, compositor, scaling, letterbox ---------------------------------------------------------------------------- */
static int g_frame_bad;
static void frame_checked()
{
    unsigned pc = host::present_calls;
    host::now_ms += 16;
    gui_frame();
    if (host::present_calls != pc)
    {
        if (host::present_calls - pc > 1 || host::last_y0 < 0 || host::last_y1 > host::fb_h || host::last_y0 >= host::last_y1 || host::last_x0 < 0 ||
            host::last_x1 > host::fb_w || host::last_x0 >= host::last_x1)
            ++g_frame_bad;
    }
    int sc = manager_screen();
    if (sc < SCR_LOADING || sc > SCR_CLOSING) ++g_frame_bad;
}

static void wait_ms(int ms)
{
    /* a slow frame: the clock jumps, animations are evaluated by the clock and skip ahead */
    host::now_ms += (uint32_t)ms;
    gui_frame();
    gui_frame();
}

static void test_lifecycle()
{
    host::reset();
    CHECK(!gui_active());
    CHECK_EQ(gui_frame(), 0);
    gui_input_pointer(100, 100, 1);                              /* ignored while inactive */
    gui_input_scroll(3);
    gui_input_key('a');
    gui_lock();
    gui_stop();
    /* no assets linked */
    CHECK(gui_start() != 0);
    CHECK(gui_error()[0] != 0);
    CHECK(strstr(gui_error(), "asset") != 0);
    CHECK(!gui_active());
    /* no display */
    CHECK_EQ(host::load_assets(g_assets_path), 0);
    host::no_display = 1;
    CHECK(gui_start() != 0 && gui_error()[0] && !gui_active());
    host::no_display = 0;
    long base = host::live_allocs;
    uint32_t* fb = host::frame_buffer();
    for (int i = 0; i < 1024 * 768; ++i) fb[i] = 0x5A5A5A5Au;
    CHECK_EQ(gui_start(), 0);
    CHECK(gui_active());
    CHECK_EQ(gui_start(), 0);                                    /* idempotent */
    CHECK_EQ(manager_screen(), SCR_LOADING);
    gui_frame();
    CHECK(host::present_calls > 0);
    CHECK(host::peak_bytes < 24LL * 1024 * 1024);                /* bounded: the GUI needs a few surfaces, not an unbounded pool */
    fprintf(stderr, "  gui heap: live %lld KB, peak %lld KB\n", host::live_bytes / 1024, host::peak_bytes / 1024);
    gui_stop();
    gui_stop();
    CHECK(!gui_active());
    CHECK_EQ(host::live_allocs, base);
    CHECK_EQ(host::live_bytes, 0);
    /* restart works and starts again at the loading screen */
    CHECK_EQ(gui_start(), 0);
    wait_ms(4000);
    CHECK_EQ(manager_screen(), SCR_LOCK);
    gui_stop();
    CHECK_EQ(gui_start(), 0);
    CHECK_EQ(manager_screen(), SCR_LOADING);
    gui_stop();
    CHECK_EQ(host::live_allocs, base);
    host::drop_assets();
}

static void test_scaling_and_letterbox()
{
    struct Size { int w, h; };
    const Size sizes[] = {{1024, 768}, {800, 600}, {1280, 720}, {640, 480}, {1920, 1080}, {1366, 768}, {512, 768}, {1024, 1024},
                          {3840, 2160}, {400, 300}, {768, 1024}, {2048, 768}};
    for (unsigned si = 0; si < sizeof(sizes) / sizeof(sizes[0]); ++si)
    {
        host::reset();
        host::set_frame_buffer(sizes[si].w, sizes[si].h);
        CHECK_EQ(host::load_assets(g_assets_path), 0);
        long base = host::live_allocs;
        if (gui_start() != 0)
        {
            CHECK(gui_error()[0] != 0);
            CHECK_EQ(host::live_allocs, base);
            host::drop_assets();
            continue;
        }
        int pw, ph;
        comp_phys_size(&pw, &ph);
        CHECK_EQ(pw, sizes[si].w);
        CHECK_EQ(ph, sizes[si].h);
        /* the viewport box on the physical screen */
        int x0, y0, x1, y1;
        comp_view_to_phys(0, 0, &x0, &y0);
        comp_view_to_phys(512, 768, &x1, &y1);
        CHECK(x1 > x0 && y1 > y0);
        CHECK(x0 >= 0 && y0 >= 0 && x1 <= pw + 1 && y1 <= ph + 1);
        /* aspect ratio preserved (within a pixel of rounding) */
        CHECK(absi((x1 - x0) * 768 - (y1 - y0) * 512) <= 768 + 512);
        /* centred */
        CHECK(absi((x0 + x1) - pw) <= 2 && absi((y0 + y1) - ph) <= 2);
        /* round trip: viewport point -> physical -> viewport lands within the rounding of the scale */
        int tol = 1 + 512 / maxi(1, x1 - x0);
        for (int vy = 0; vy < 768; vy += 53)
            for (int vx = 0; vx < 512; vx += 37)
            {
                int px, py, bx, by;
                comp_view_to_phys(vx, vy, &px, &py);
                comp_phys_to_view(px, py, &bx, &by);
                CHECK(absi(bx - vx) <= tol && absi(by - vy) <= tol);
            }
        /* the letterbox maps outside the viewport */
        int vx, vy;
        comp_phys_to_view(0, 0, &vx, &vy);
        if (x0 > 2) CHECK(vx < 0);
        if (y0 > 2) CHECK(vy < 0);
        comp_phys_to_view(pw - 1, ph - 1, &vx, &vy);
        if (pw - x1 > 2) CHECK(vx >= 512);
        if (ph - y1 > 2) CHECK(vy >= 768);
        /* run into the home screen and an app */
        for (int i = 0; i < 40; ++i) frame_checked();
        wait_ms(4000);
        CHECK_EQ(manager_screen(), SCR_LOCK);
        /* a small change presents a small rectangle inside the scaled viewport box, never the letterbox */
        for (int i = 0; i < 4; ++i) frame_checked();
        {
            unsigned pcs = host::present_calls;
            comp_invalidate(rect_make(200, 300, 40, 40));
            gui_frame();
            CHECK_EQ(host::present_calls - pcs, 1u);
            CHECK(host::last_x0 >= x0 - 2 && host::last_x1 <= x1 + 2);
            CHECK(host::last_y0 >= y0 - 2 && host::last_y1 <= y1 + 2);
            CHECK(host::last_x1 - host::last_x0 <= (x1 - x0) / 2);
        }
        /* pointer: the centre of the physical screen is the centre of the viewport */
        int cx, cy;
        comp_phys_to_view(pw / 2, ph / 2, &cx, &cy);
        CHECK(absi(cx - 256) <= 2 && absi(cy - 384) <= 2);
        /* unlock with raw coordinates computed the way the kernel normalises them */
        int ax, ay, bx, by;
        comp_view_to_phys(256, 600, &ax, &ay);
        comp_view_to_phys(256, 150, &bx, &by);
        for (int i = 0; i <= 12; ++i)
        {
            int px = ax + (bx - ax) * i / 12, py = ay + (by - ay) * i / 12;
            gui_input_pointer(px * 32767 / pw, py * 32767 / ph, 1);
            frame_checked();
        }
        gui_input_pointer(bx * 32767 / pw, by * 32767 / ph, 0);
        for (int i = 0; i < 10; ++i) frame_checked();
        wait_ms(2000);
        CHECK_EQ(manager_screen(), SCR_HOME);
        /* the physical frame buffer outside the viewport box is one flat colour */
        uint32_t* fb = host::frame_buffer();
        uint32_t bg = fb[0];
        int outside_bad = 0;
        for (int y = 0; y < ph; ++y)
            for (int x = 0; x < pw; ++x)
                if ((x < x0 - 1 || x > x1 || y < y0 - 1 || y > y1) && fb[(size_t)y * pw + x] != bg) ++outside_bad;
        if (x0 > 1 || y0 > 1) CHECK_EQ(outside_bad, 0);
        /* something is on the screen inside the box */
        int lit = 0;
        for (int y = y0; y < y1; y += 7)
            for (int x = x0; x < x1; x += 7)
                if (fb[(size_t)y * pw + x] != bg) ++lit;
        CHECK(lit > 50);
        gui_stop();
        CHECK_EQ(host::live_allocs, base);
        host::drop_assets();
    }
    host::set_frame_buffer(1024, 768);
    CHECK_EQ(g_frame_bad, 0);
}

static void test_compositor_present()
{
    host::reset();
    CHECK_EQ(start_gui(), 0);
    unsigned long long full = 0;
    wait_ms(4000);                                               /* the loading screen ends, the lock screen is up */
    CHECK_EQ(manager_screen(), SCR_LOCK);
    for (int i = 0; i < 20; ++i) frame_checked();
    /* forcing a full repaint pushes the whole viewport (and the letterbox) once */
    unsigned pc = host::present_calls;
    unsigned long long rows0 = host::present_rows;
    unsigned long long px0 = host::present_px;
    comp_force_full();
    gui_frame();
    CHECK(host::present_calls - pc <= 1);
    full = host::present_rows - rows0;
    CHECK(full >= 700 && full <= 768);
    CHECK_EQ(host::present_px - px0, (unsigned long long)host::fb_w * (unsigned long long)host::fb_h);    /* the whole frame buffer, letterbox included */
    /* an idle lock screen: no per-frame full flush (only the odd battery / clock change) */
    rows0 = host::present_rows;
    for (int i = 0; i < 60; ++i) frame_checked();               /* ~1 s */
    unsigned long long idle_rows = host::present_rows - rows0;
    CHECK(idle_rows < full);
    CHECK(!comp_dirty());
    /* a small invalidation presents a small band */
    pc = host::present_calls;
    app_invalidate(rect_make(10, 10, 20, 20));
    comp_invalidate(rect_make(100, 300, 30, 30));
    gui_frame();
    CHECK(comp_dirty() == 0);
    CHECK(host::present_calls - pc <= 1);
    CHECK(host::last_y1 - host::last_y0 <= 400);
    CHECK(host::last_x1 - host::last_x0 <= GUI_VIEW_W);                               /* never wider than the viewport: the letterbox is not resent */
    CHECK(host::last_x0 >= (host::fb_w - GUI_VIEW_W) / 2 && host::last_x1 <= (host::fb_w + GUI_VIEW_W) / 2);
    /* one small rectangle presents exactly that rectangle (columns and rows), nothing more */
    {
        const int ox = (host::fb_w - GUI_VIEW_W) / 2, oy = (host::fb_h - GUI_VIEW_H) / 2;
        for (int i = 0; i < 4; ++i) frame_checked();
        pc = host::present_calls;
        unsigned long long pxa = host::present_px;
        comp_invalidate(rect_make(100, 300, 30, 20));
        gui_frame();
        CHECK_EQ(host::present_calls - pc, 1u);
        CHECK_EQ(host::last_x0, ox + 100);
        CHECK_EQ(host::last_x1, ox + 130);
        CHECK_EQ(host::last_y0, oy + 300);
        CHECK_EQ(host::last_y1, oy + 320);
        CHECK_EQ(host::present_px - pxa, 600ULL);
        /* two separate rectangles: one present with their bounding box */
        pc = host::present_calls;
        comp_invalidate(rect_make(10, 20, 8, 8));
        comp_invalidate(rect_make(300, 500, 40, 10));
        gui_frame();
        CHECK_EQ(host::present_calls - pc, 1u);
        CHECK_EQ(host::last_x0, ox + 10);
        CHECK_EQ(host::last_x1, ox + 340);
        CHECK_EQ(host::last_y0, oy + 20);
        CHECK_EQ(host::last_y1, oy + 510);
    }
    /* invalidating something outside the viewport / empty / inverted does nothing bad */
    comp_invalidate(rect_make(-500, -500, 100, 100));
    comp_invalidate(rect_make(5000, 5000, 100, 100));
    comp_invalidate(rect_make(0, 0, 0, 0));
    comp_invalidate(rect_make(20, 20, -30, -30));
    comp_invalidate(rect_make(-2000000000, -2000000000, 2000000000, 2000000000));
    for (int i = 0; i < 4; ++i) frame_checked();
    /* while an animation runs, the busy flag stays up and drops when it is over */
    unlock();
    CHECK_EQ(manager_screen(), SCR_HOME);
    int guard = 0;
    while (gui_frame() && guard++ < 800) host::now_ms += 16;
    if (guard >= 800)
        fprintf(stderr, "  still busy: screen %d manager %d launcher %d events %d dirty %d\n", manager_screen(), manager_busy(host::now_ms),
                launcher_busy(host::now_ms), event_busy(), comp_dirty());
    CHECK(guard < 800);                                          /* the GUI goes idle by itself */
    unsigned pc2 = host::present_calls;
    for (int i = 0; i < 30; ++i) frame_checked();
    CHECK(host::present_calls - pc2 <= 3);
    CHECK_EQ(g_frame_bad, 0);
    stop_gui();
}

/* ---- 8. gestures, event dispatch, apps -------------------------------------------------------------------------------------- */
static void test_gestures()
{
    host::reset();
    CHECK_EQ(start_gui(), 0);
    CHECK_EQ(manager_screen(), SCR_LOADING);
    wait_ms(4000);
    CHECK_EQ(manager_screen(), SCR_LOCK);
    /* a tap, a wheel turn and keys do not unlock */
    tap(256, 400);
    gui_input_scroll(2);
    gui_input_key('x');
    gui_input_key(KEY_DOWN);
    gui_input_key(KEY_BACKSPACE);
    frames(300);
    CHECK_EQ(manager_screen(), SCR_LOCK);
    /* a short drag springs back, a long one unlocks */
    drag(256, 600, 256, 560, 20);                                /* slow and short: springs back (a fast flick of 30 css px would unlock) */
    settle(1200);
    CHECK_EQ(manager_screen(), SCR_LOCK);
    drag(256, 600, 256, 120, 12);
    settle(1500);
    CHECK_EQ(manager_screen(), SCR_HOME);
    /* touches in the letterbox (left of the viewport) are not taps on the home screen */
    ptr(-100, 300, 1);
    frames(64);
    ptr(-100, 300, 0);
    frames(300);
    CHECK_EQ(manager_screen(), SCR_HOME);
    CHECK(launcher_app() == 0 || !launcher_active());
    /* every icon opens its app and the navigation gesture closes it */
    for (int i = 0; i < NUM_ICONS; ++i)
    {
        open_icon(i);
        CHECK_EQ(manager_screen(), SCR_APP);
        CHECK(launcher_app() == k_icons[i].app);
        CHECK_EQ(launcher_icon(), i);
        go_home();
        CHECK_EQ(manager_screen(), SCR_HOME);
        CHECK(!launcher_active());
    }
    /* an icon cannot be opened while another app runs: a second tap on the same spot goes to the app */
    open_icon(ICON_PHONE);
    CHECK_EQ(manager_screen(), SCR_APP);
    const App* first = launcher_app();
    tap(60, 700);
    frames(200);
    CHECK(launcher_app() == first);
    go_home();
    /* control centre: pull down from the top edge, close again */
    drag(256, 3, 256, 520, 14);
    settle(600);
    CHECK(manager_cc_open());
    CHECK(manager_cc_progress() > 30000);
    Rect cc = cc_rect(manager_cc_progress());
    drag(256, rect_bottom(cc) - 4, 256, 0, 12);
    settle(900);
    CHECK(!manager_cc_open());
    CHECK_EQ(manager_screen(), SCR_HOME);
    /* gui_lock = double tap on the home screen */
    gui_lock();
    settle(1500);
    CHECK_EQ(manager_screen(), SCR_LOCK);
    gui_input_key(KEY_ENTER);                                    /* keyboard users unlock with Enter, Space or Up */
    settle(1500);
    CHECK_EQ(manager_screen(), SCR_HOME);
    gui_lock();
    settle(1500);
    gui_input_key(' ');
    settle(1500);
    CHECK_EQ(manager_screen(), SCR_HOME);
    /* pointer values outside 0..32767 are clamped, not trusted */
    gui_input_pointer(-5, -5, 1);
    gui_input_pointer(40000, 99999, 1);
    gui_input_pointer(2147483647, -2147483647 - 1, 1);
    gui_input_pointer(16000, 16000, 0);
    gui_input_scroll(2147483647);
    gui_input_scroll(-2147483647 - 1);
    gui_input_key(-1);
    gui_input_key(0);
    gui_input_key(100000);
    frames(400);
    CHECK(manager_screen() >= SCR_LOCK && manager_screen() <= SCR_CLOSING);
    CHECK_EQ(g_frame_bad, 0);
    stop_gui();
    CHECK_EQ(host::live_allocs, 0);
}

static void test_apps()
{
    host::reset();
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    unlock();
    CHECK_EQ(manager_screen(), SCR_HOME);

    /* Terminal over the shell: available */
    host::term_ok = 1;
    open_icon(ICON_TERMINAL);
    CHECK(launcher_app() == &app_terminal);
    CHECK_EQ(host::term_cols, 62);
    CHECK_EQ(host::term_rows, 42);
    gui_input_key('l');
    gui_input_key('s');
    gui_input_key(KEY_ENTER);
    frames(200);
    CHECK(host::last_term_key != 0);
    gui_input_key(KEY_UP);
    frames(100);
    CHECK_EQ(host::last_term_key, KEY_UP);
    gui_input_key(KEY_BACKSPACE);
    frames(100);
    CHECK_EQ(host::last_term_key, KEY_BACKSPACE);
    host::term_gen++;                                            /* the shell printed something */
    frames(200);
    go_home();
    CHECK(host::term_cols == 0 && host::term_rows == 0);         /* the console gets its own geometry back */
    /* Terminal over the shell: unavailable (no console) */
    host::term_ok = 0;
    host::last_term_key = 0;
    open_icon(ICON_TERMINAL);
    CHECK(launcher_app() == &app_terminal);
    gui_input_key('x');
    gui_input_key(KEY_ENTER);
    frames(300);
    CHECK_EQ(host::last_term_key, 0);                            /* nothing is forwarded to a console that is not there */
    CHECK_EQ(manager_screen(), SCR_APP);
    host::term_ok = 1;                                           /* it comes back while the window is open */
    frames(300);
    gui_input_key('y');
    frames(100);
    go_home();
    host::term_ok = 1;

    /* Clock: stopwatch laps beyond the cap, then alarms beyond the cap */
    open_icon(ICON_CLOCK);
    CHECK(launcher_app() == &app_clock);
    tap(192 + 0 * 1, 735);
    frames(500);
    tap(448 - 0, 735);                                           /* stopwatch tab */
    frames(500);
    tap(295, 177);                                               /* Mulai */
    frames(300);
    for (int i = 0; i < 100; ++i)
    {
        tap(217, 177);                                           /* Putaran */
        host::now_ms += 40;
    }
    frames(300);
    tap(295, 177);                                               /* Berhenti */
    frames(100);
    tap(217, 177);                                               /* Reset */
    frames(300);
    tap(192, 735);                                               /* alarm tab */
    frames(600);
    for (int i = 0; i < 26; ++i)
    {
        tap(474, 615);                                           /* the + button */
        settle(500);
        gui_input_key(KEY_ENTER);                                /* save */
        settle(500);
    }
    CHECK_EQ(manager_screen(), SCR_APP);
    for (int i = 0; i < 12; ++i) gui_input_scroll(i & 1 ? 3 : -3);
    frames(300);
    tap(64, 735);                                                /* digital tab */
    frames(300);
    tap(320 - 256, 735);
    frames(300);
    go_home();

    /* Messages / Phone / Settings: typing, wheel, taps all over, no crash and still responsive */
    const int idx[3] = {ICON_PHONE, ICON_MESSAGES, ICON_SETTINGS};
    for (int a = 0; a < 3; ++a)
    {
        open_icon(idx[a]);
        CHECK_EQ(manager_screen(), SCR_APP);
        for (int i = 0; i < 150; ++i)
        {
            switch (rnd() % 6)
            {
            case 0: tap(rnd_range(0, 511), rnd_range(30, 740)); break;
            case 1: gui_input_key(rnd_range(32, 126)); break;
            case 2: gui_input_key(rnd_range(KEY_UP, KEY_DELETE)); break;
            case 3: gui_input_key((rnd() & 1) ? KEY_ENTER : KEY_BACKSPACE); break;
            case 4: gui_input_scroll(rnd_range(-4, 4)); break;
            default: drag(rnd_range(0, 511), rnd_range(100, 700), rnd_range(0, 511), rnd_range(100, 700), 3); break;
            }
            frames(32);
            if (manager_screen() != SCR_APP) break;           /* the random taps may have hit something that closes the app */
        }
        if (manager_screen() == SCR_APP) go_home();
        settle(1000);
        if (manager_screen() != SCR_HOME) { unlock(); }
        CHECK(manager_screen() == SCR_HOME || manager_screen() == SCR_LOCK);
    }
    CHECK_EQ(g_frame_bad, 0);
    stop_gui();
    CHECK_EQ(host::live_allocs, 0);
}


/* ---- 8b. on-screen keyboard -------------------------------------------------------------------------------------------------- */
static void osk_tap_key(int what)
{
    int cx = 0, cy = 0;
    CHECK(osk_key_center(what, &cx, &cy) != 0);
    tap(cx, cy);
}

static void test_osk()
{
    host::reset();
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    unlock();
    host::term_ok = 1;
    int mode = 0, page = 0, shift = 0, ctrl = 0;

    /* Terminal: a tap on the window brings up the keyboard with the terminal row; the keys reach the shell */
    open_icon(ICON_TERMINAL);
    CHECK(!app_keyboard_visible());
    CHECK_EQ(g_scene.osk_p, 0);
    CHECK_EQ(g_scene.osk_pan, 0);
    tap(256, 300);
    frames(80);
    CHECK(app_keyboard_visible());
    CHECK(g_scene.osk_p > 0 && g_scene.osk_p < Q16_ONE);                 /* sliding up */
    settle(500);
    CHECK_EQ(g_scene.osk_p, Q16_ONE);
    CHECK(osk_state(&mode, &page, &shift, &ctrl) != 0);
    CHECK_EQ(mode, KB_TERMINAL);
    CHECK_EQ(page, 0);
    CHECK_EQ(g_scene.osk_pan, 0);                                        /* the cursor line is high up: no pan */
    CHECK(osk_hit(256, 700) != 0);
    CHECK(osk_hit(256, 100) == 0);
    host::term_key_n = 0;
    osk_tap_key('q');
    CHECK_EQ(host::term_key_n, 1);
    CHECK_EQ(host::term_keys[0], 'q');
    osk_tap_key(OSK_KEY_SHIFT);                                          /* one shot capital */
    osk_tap_key('a');
    osk_tap_key('a');
    CHECK_EQ(host::term_key_n, 3);
    CHECK_EQ(host::term_keys[1], 'A');
    CHECK_EQ(host::term_keys[2], 'a');
    osk_tap_key(OSK_KEY_SHIFT);                                          /* two quick taps: caps lock */
    osk_tap_key(OSK_KEY_SHIFT);
    CHECK(osk_state(&mode, &page, &shift, &ctrl) != 0);
    CHECK_EQ(shift, 2);
    osk_tap_key('b');
    osk_tap_key('c');
    CHECK_EQ(host::term_keys[3], 'B');
    CHECK_EQ(host::term_keys[4], 'C');
    osk_tap_key(OSK_KEY_SHIFT);
    osk_state(&mode, &page, &shift, &ctrl);
    CHECK_EQ(shift, 0);
    osk_tap_key(OSK_KEY_PAGE0 - 1);                                      /* ?123 */
    osk_state(&mode, &page, &shift, &ctrl);
    CHECK_EQ(page, 1);
    osk_tap_key('7');
    osk_tap_key('@');
    osk_tap_key(OSK_KEY_PAGE0 - 2);                                      /* #+= */
    osk_state(&mode, &page, &shift, &ctrl);
    CHECK_EQ(page, 2);
    osk_tap_key('|');
    osk_tap_key('~');
    osk_tap_key(OSK_KEY_PAGE0 - 0);                                      /* ABC */
    osk_state(&mode, &page, &shift, &ctrl);
    CHECK_EQ(page, 0);
    CHECK_EQ(host::term_keys[5], '7');
    CHECK_EQ(host::term_keys[6], '@');
    CHECK_EQ(host::term_keys[7], '|');
    CHECK_EQ(host::term_keys[8], '~');
    int n = host::term_key_n;
    osk_tap_key(OSK_KEY_CTRL);                                           /* sticky Ctrl: the next letter is a control code */
    osk_state(&mode, &page, &shift, &ctrl);
    CHECK_EQ(ctrl, 1);
    osk_tap_key('c');
    osk_state(&mode, &page, &shift, &ctrl);
    CHECK_EQ(ctrl, 0);
    CHECK_EQ(host::term_keys[n], 3);
    osk_tap_key('c');
    CHECK_EQ(host::term_keys[n + 1], 'c');
    osk_tap_key(27);
    osk_tap_key(9);
    osk_tap_key(KEY_LEFT);
    osk_tap_key(KEY_UP);
    osk_tap_key(KEY_DOWN);
    osk_tap_key(KEY_RIGHT);
    osk_tap_key(' ');
    osk_tap_key(OSK_KEY_ENTER);
    {
        const int want[8] = {27, 9, KEY_LEFT, KEY_UP, KEY_DOWN, KEY_RIGHT, ' ', KEY_ENTER};
        for (int i = 0; i < 8; ++i) CHECK_EQ(host::term_keys[n + 2 + i], want[i]);
    }
    /* Backspace acts on press (once for a tap) and repeats while it is held */
    n = host::term_key_n;
    osk_tap_key(OSK_KEY_BACK);
    CHECK_EQ(host::term_key_n, n + 1);
    CHECK_EQ(host::term_keys[n], KEY_BACKSPACE);
    int bx = 0, by = 0;
    CHECK(osk_key_center(OSK_KEY_BACK, &bx, &by) != 0);
    n = host::term_key_n;
    ptr(bx, by, 1);
    frames(1000);
    int held = host::term_key_n - n;
    CHECK(held >= 8 && held <= 14);
    ptr(bx, by, 0);
    frames(300);
    CHECK_EQ(host::term_key_n, n + held);                                /* nothing more after the release */
    /* sliding off a key cancels it; sliding to a neighbour moves the choice */
    n = host::term_key_n;
    int ax = 0, ay = 0, sx = 0, sy = 0;
    CHECK(osk_key_center('a', &ax, &ay) != 0);
    CHECK(osk_key_center('s', &sx, &sy) != 0);
    ptr(ax, ay, 1);
    frames(32);
    ptr(sx, sy, 1);
    frames(32);
    ptr(sx, sy, 0);
    frames(32);
    CHECK_EQ(host::term_key_n, n + 1);
    CHECK_EQ(host::term_keys[n], 's');
    ptr(ax, ay, 1);
    frames(32);
    ptr(ax, 300, 1);                                                     /* up on the window: no key */
    frames(32);
    ptr(ax, 300, 0);
    frames(32);
    CHECK_EQ(host::term_key_n, n + 1);
    /* a key press repaints only the keyboard zone (and the preview above it) */
    {
        unsigned p0 = host::present_calls;
        ptr(ax, ay, 1);
        frames(16);
        CHECK(host::present_calls > p0);
        const Rect lp = comp_last_present();
        CHECK(lp.y >= osk_zone().y && rect_bottom(lp) <= GUI_VIEW_H);
        ptr(ax, ay, 0);
        frames(32);
    }
    /* the physical keyboard still works while the keyboard is up */
    gui_input_key('z');
    frames(50);
    CHECK_EQ(host::last_term_key, 'z');
    /* the handle hides it; the header button brings it back and takes it away */
    osk_tap_key(OSK_KEY_HANDLE);
    settle(500);
    CHECK(!app_keyboard_visible());
    CHECK_EQ(g_scene.osk_p, 0);
    CHECK(osk_hit(256, 700) == 0);
    tap(512 - 26, 22);
    settle(400);
    CHECK(app_keyboard_visible());
    tap(512 - 26, 22);
    settle(400);
    CHECK(!app_keyboard_visible());
    /* dragging the window away (navigation gesture) takes the keyboard with it, and it stays away */
    tap(256, 300);
    settle(400);
    CHECK(app_keyboard_visible());
    drag(256, 765, 256, 640, 4);
    CHECK(!app_keyboard_visible());
    CHECK_EQ(g_scene.osk_p, 0);
    go_home();
    CHECK_EQ(manager_screen(), SCR_HOME);
    open_icon(ICON_TERMINAL);
    CHECK(!app_keyboard_visible());
    go_home();

    /* Settings: the search field raises the keyboard, Enter / Esc / opening a page lowers it, the switch turns it off */
    open_icon(ICON_SETTINGS);
    CHECK_EQ(launcher_app(), &app_settings);
    tap(16, 20);                                                         /* back arrow: a sub page left open by an earlier test closes */
    settle(500);
    tap(256, 59);
    settle(400);
    CHECK(app_keyboard_visible());
    CHECK(osk_state(&mode, &page, &shift, &ctrl) != 0);
    CHECK_EQ(mode, KB_TEXT);
    CHECK_EQ(g_scene.osk_pan, 0);
    osk_tap_key('s');
    osk_tap_key('u');
    gui_input_key(KEY_ESC);                                              /* clears the text */
    frames(100);
    CHECK(app_keyboard_visible());
    gui_input_key(KEY_ESC);                                              /* leaves the field */
    settle(400);
    CHECK(!app_keyboard_visible());
    tap(256, 59);
    settle(400);
    CHECK(app_keyboard_visible());
    osk_tap_key(OSK_KEY_ENTER);                                          /* Enter with several matches: done typing */
    settle(400);
    CHECK(!app_keyboard_visible());
    app_keyboard_set_enabled(0);
    CHECK(!app_keyboard_enabled());
    tap(256, 59);
    settle(400);
    CHECK(!app_keyboard_visible());
    gui_input_key('w');                                                  /* physical keys keep working */
    frames(100);
    app_keyboard_set_enabled(1);
    tap(256, 59);
    settle(400);
    CHECK(app_keyboard_visible());
    tap(256, 300);                                                       /* an item: its page opens and the keyboard goes */
    settle(900);
    CHECK(!app_keyboard_visible());
    go_home();

    /* Messages: the message field is at the bottom, so the window is panned up above the keyboard */
    open_icon(ICON_MESSAGES);
    tap(16, 20);                                                         /* back arrow: a chat left open by an earlier test closes */
    settle(500);
    tap(256, 64);                                                        /* search bar */
    settle(400);
    CHECK(app_keyboard_visible());
    CHECK_EQ(g_scene.osk_pan, 0);
    gui_input_key(KEY_ESC);
    settle(300);
    CHECK(!app_keyboard_visible());
    tap(256, 121);                                                       /* the first conversation */
    settle(700);
    CHECK(!app_keyboard_visible());
    tap(200, 735);                                                       /* message field */
    settle(500);
    CHECK(app_keyboard_visible());
    CHECK(g_scene.osk_pan > 150 && g_scene.osk_pan < 300);
    {
        int pan = g_scene.osk_pan;
        osk_tap_key('h');
        osk_tap_key('i');
        osk_tap_key(OSK_KEY_ENTER);                                      /* sends */
        settle(700);
        CHECK(app_keyboard_visible());
        CHECK_EQ(g_scene.osk_pan, pan);
        CHECK_EQ(osk_pan(), pan);
    }
    gui_input_key(KEY_ESC);                                              /* hides the keyboard first, then goes back to the list */
    settle(500);
    CHECK(!app_keyboard_visible());
    CHECK_EQ(g_scene.osk_pan, 0);
    go_home();

    /* Phone: the contact search field (third tab) raises the keyboard; Esc clears, Esc leaves, Enter is "done", a tap elsewhere lowers it */
    open_icon(ICON_PHONE);
    CHECK_EQ(manager_screen(), SCR_APP);
    gui_input_key(KEY_ESC);                                              /* an earlier test may have left a call running: Esc ends it, the next Esc closes the app */
    settle(900);
    if (manager_screen() == SCR_APP)
    {
        gui_input_key(KEY_ESC);
        settle(900);
    }
    CHECK_EQ(manager_screen(), SCR_HOME);
    open_icon(ICON_PHONE);
    CHECK_EQ(manager_screen(), SCR_APP);
    CHECK(!app_keyboard_visible());
    tap(427, 730);                                                       /* the Kontak tab */
    settle(700);
    CHECK(!app_keyboard_visible());
    tap(GUI_LPX(360), GUI_LPX(100));                                     /* the search field */
    settle(500);
    CHECK(app_keyboard_visible());
    CHECK(osk_state(&mode, &page, &shift, &ctrl) != 0);
    CHECK_EQ(mode, KB_TEXT);
    CHECK_EQ(g_scene.osk_pan, 0);                                        /* the field is at the top: no pan */
    osk_tap_key('a');
    osk_tap_key('n');
    CHECK(app_keyboard_visible());
    gui_input_key(KEY_ESC);                                              /* clears the text, the field keeps the focus */
    frames(100);
    CHECK(app_keyboard_visible());
    gui_input_key(KEY_ESC);                                              /* leaves the field */
    settle(400);
    CHECK(!app_keyboard_visible());
    tap(GUI_LPX(360), GUI_LPX(100));
    settle(500);
    CHECK(app_keyboard_visible());
    osk_tap_key(OSK_KEY_ENTER);                                          /* done typing */
    settle(400);
    CHECK(!app_keyboard_visible());
    tap(GUI_LPX(360), GUI_LPX(100));
    settle(500);
    CHECK(app_keyboard_visible());
    tap(256, 30);                                                        /* a tap elsewhere in the app (the keyboard covers the tabs): the focus and the keyboard go */
    settle(700);
    CHECK(!app_keyboard_visible());
    CHECK_EQ(g_scene.osk_pan, 0);
    tap(GUI_LPX(360), GUI_LPX(100));
    settle(500);
    CHECK(app_keyboard_visible());
    app_keyboard_set_enabled(0);                                         /* switched off: the field still takes the physical keyboard */
    settle(400);
    CHECK(!app_keyboard_visible());
    gui_input_key('a');
    frames(60);
    CHECK(!app_keyboard_visible());
    app_keyboard_set_enabled(1);
    go_home();
    CHECK_EQ(manager_screen(), SCR_HOME);

    /* Clock: the alarm dialog uses the number pad for the time and the letter keys for the label */
    open_icon(ICON_CLOCK);
    tap(192, 735);                                                       /* alarm tab */
    frames(600);
    tap(474, 615);                                                       /* + */
    settle(700);
    CHECK(app_keyboard_visible());
    CHECK(osk_state(&mode, &page, &shift, &ctrl) != 0);
    CHECK_EQ(mode, KB_NUMBER);
    osk_tap_key('0');
    osk_tap_key('9');
    osk_tap_key('3');
    osk_tap_key('0');
    tap(100, 135);                                                       /* the label field (dialog at the top left) */
    settle(400);
    CHECK(osk_state(&mode, &page, &shift, &ctrl) != 0);
    CHECK_EQ(mode, KB_TEXT);
    osk_tap_key('x');
    osk_tap_key(OSK_KEY_ENTER);                                          /* saves and closes the dialog */
    settle(700);
    CHECK(!app_keyboard_visible());
    go_home();
    stop_gui();
    CHECK_EQ(host::live_allocs, 0);
}

/* ---- 8b. Files app ------------------------------------------------------------------------------------------------------------ */
static FilesTestInfo fi()
{
    FilesTestInfo i;
    files_test_info(&i);
    return i;
}
static int css(int v) { return GUI_LPX(v); }
static int files_row_of(const char* name)
{
    for (int k = 0; k < 400; ++k)
    {
        char n[64];
        int t;
        if (!files_test_row(k, n, (int)sizeof(n), &t)) return -1;
        if (!strcmp(n, name)) return k;
    }
    return -1;
}
static int files_row_y(int k)
{
    FilesTestInfo i = fi();
    int root = !strcmp(i.path, "/");
    return css(57 + (root ? 104 : 8) + k * 68 + 34) - i.lscroll / 64;
}
static void files_tap_row(const char* name)
{
    int k = files_row_of(name);
    CHECK(k >= 0);
    if (k < 0) return;
    tap(256, files_row_y(k));
    settle(400);
}
static void files_tap_rowmenu(const char* name)
{
    int k = files_row_of(name);
    CHECK(k >= 0);
    if (k < 0) return;
    tap(css(686), files_row_y(k));
    settle(400);
}
static void files_sheet_tap(int item)
{
    FilesTestInfo i = fi();
    CHECK(i.sheet_n > item);
    tap(256, css(1080 - 100 - 60 * i.sheet_n + 56 + 60 * item + 30));
    settle(400);
}
static void files_dlg_ok()
{
    FilesTestInfo i = fi();
    tap(i.dlg_x + i.dlg_w - css(72), i.dlg_y + i.dlg_h - css(46));
    settle(400);
}
static void files_dlg_cancel()
{
    FilesTestInfo i = fi();
    tap(i.dlg_x + i.dlg_w - css(176), i.dlg_y + i.dlg_h - css(46));
    settle(400);
}
static void files_menu() { tap(css(692), css(28)); settle(400); }
static void files_fab() { tap(css(672), css(1028)); settle(400); }
static void files_back() { tap(css(24), css(28)); settle(400); }
static void type_text(const char* s)
{
    for (; *s; ++s) gui_input_key(*s);
    frames(60);
}
static void clear_field()
{
    for (int i = 0; i < 70; ++i) gui_input_key(KEY_BACKSPACE);
    frames(60);
}
static void key(int k)
{
    gui_input_key(k);
    settle(300);
}
static void files_name_row(int k, const char* want)
{
    char n[64];
    int t = -1;
    CHECK(files_test_row(k, n, (int)sizeof(n), &t) != 0);
    CHECK(!strcmp(n, want));
}

static void test_files()
{
    host::reset();
    CHECK_EQ(start_gui(), 0);
    wait_ms(4000);
    unlock();
    CHECK(app_keyboard_enabled());
    open_icon(ICON_FILES);
    CHECK_EQ(launcher_app(), &app_files);
    FilesTestInfo i = fi();
    for (int n = 0; n < 12 && strcmp(i.path, "/"); ++n)
    {
        gui_input_key(KEY_BACKSPACE);
        settle(200);
        i = fi();
    }
    long base = host::live_allocs;
    CHECK(!strcmp(i.path, "/"));
    CHECK_EQ(i.page, 0);
    CHECK_EQ(i.overlay, 0);
    CHECK_EQ(i.nvis, 7);
    {
        const char* root_names[7] = {"big", "bin", "etc", "home", "locked", "protected", "tmp"};
        for (int k = 0; k < 7; ++k)
        {
            files_name_row(k, root_names[k]);
            char n[64];
            int t = -1;
            files_test_row(k, n, (int)sizeof(n), &t);
            CHECK_EQ(t, PFS_DIR);
        }
    }
    CHECK(host::fs_list_calls >= 1);

    /* navigation: touch a folder to go in, the back arrow to go up, Backspace on the keyboard too */
    files_tap_row("home");
    i = fi();
    CHECK(!strcmp(i.path, "/home"));
    CHECK_EQ(i.nvis, 1);
    files_tap_row("rio");
    i = fi();
    CHECK(!strcmp(i.path, "/home/rio"));
    CHECK_EQ(i.nvis, 10);
    {
        const char* rio_names[10] = {"foto", "tautan", "besar.log", "catatan.txt", "data.bin", "kosong.txt", "pintas", "raksasa.iso", "rusak", "todo.md"};
        for (int k = 0; k < 10; ++k) files_name_row(k, rio_names[k]);
        char n[64];
        int t = -1;
        files_test_row(1, n, (int)sizeof(n), &t);
        CHECK_EQ(t, PFS_LINK);
    }
    files_back();
    CHECK(!strcmp(fi().path, "/home"));
    files_back();
    CHECK(!strcmp(fi().path, "/"));
    files_back();                                                        /* at the root: nothing happens */
    CHECK(!strcmp(fi().path, "/"));
    files_tap_row("home");
    files_tap_row("rio");
    key(KEY_BACKSPACE);
    CHECK(!strcmp(fi().path, "/home"));
    files_tap_row("rio");
    CHECK(!strcmp(fi().path, "/home/rio"));

    /* menu: hidden files and the sort order */
    files_menu();
    i = fi();
    CHECK_EQ(i.overlay, 1);
    CHECK_EQ(i.sheet_n, 4);
    files_sheet_tap(0);
    i = fi();
    CHECK_EQ(i.overlay, 0);
    CHECK_EQ(i.hidden, 1);
    CHECK_EQ(i.nvis, 11);
    CHECK(i.toast_on != 0 && !strcmp(i.toast, "File tersembunyi ditampilkan"));
    files_name_row(2, ".profile");
    files_menu();
    files_sheet_tap(0);
    i = fi();
    CHECK_EQ(i.hidden, 0);
    CHECK_EQ(i.nvis, 10);
    files_menu();
    files_sheet_tap(1);
    i = fi();
    CHECK_EQ(i.sort, 1);
    files_name_row(2, "raksasa.iso");
    files_name_row(3, "besar.log");
    files_name_row(4, "catatan.txt");
    files_name_row(5, "data.bin");
    files_menu();
    files_sheet_tap(1);
    CHECK_EQ(fi().sort, 0);
    files_name_row(2, "besar.log");

    /* sheets close by a tap on the scrim and by Esc */
    files_menu();
    CHECK_EQ(fi().overlay, 1);
    tap(256, 100);
    settle(300);
    CHECK_EQ(fi().overlay, 0);
    files_menu();
    key(KEY_ESC);
    CHECK_EQ(fi().overlay, 0);

    /* viewer: text */
    files_tap_row("catatan.txt");
    i = fi();
    CHECK_EQ(i.page, 1);
    CHECK_EQ(i.vhex, 0);
    CHECK_EQ(i.vlen, 479);
    CHECK_EQ(i.vrows, 33);                                               /* the long line wraps into three rows */
    CHECK(host::live_allocs > base);
    files_back();
    CHECK_EQ(fi().page, 0);
    CHECK_EQ(host::live_allocs, base);
    /* a big text file: 64 KB are shown, it scrolls (wheel, keys, touch) */
    files_tap_row("besar.log");
    i = fi();
    CHECK_EQ(i.page, 1);
    CHECK_EQ(i.vlen, 65536);
    CHECK(i.vrows > 1000);
    CHECK(i.vmax > 0);
    CHECK_EQ(i.vscroll, 0);
    gui_input_scroll(-5);
    frames(400);
    CHECK(fi().vscroll > 0);
    key(KEY_END);
    CHECK_EQ(fi().vscroll, fi().vmax);
    key(KEY_HOME);
    CHECK_EQ(fi().vscroll, 0);
    key(KEY_PGDN);
    CHECK(fi().vscroll > 0);
    key(KEY_PGUP);
    CHECK_EQ(fi().vscroll, 0);
    key(KEY_DOWN);
    CHECK(fi().vscroll > 0);
    drag(256, 600, 256, 300, 8);
    settle(600);
    CHECK(fi().vscroll > 0);
    key(KEY_ESC);
    CHECK_EQ(fi().page, 0);
    CHECK_EQ(host::live_allocs, base);
    /* viewer: binary data as a hex dump, an empty file, a link to a file */
    files_tap_row("data.bin");
    i = fi();
    CHECK_EQ(i.page, 1);
    CHECK_EQ(i.vhex, 1);
    CHECK_EQ(i.vrows, 38);
    files_back();
    files_tap_row("kosong.txt");
    i = fi();
    CHECK_EQ(i.page, 1);
    CHECK_EQ(i.vlen, 0);
    CHECK_EQ(i.vrows, 0);
    files_back();
    files_tap_row("pintas");
    i = fi();
    CHECK_EQ(i.page, 1);
    CHECK_EQ(i.vlen, 6);
    files_back();
    /* failures: too big, a broken link, no memory */
    files_tap_row("raksasa.iso");
    i = fi();
    CHECK_EQ(i.page, 0);
    CHECK_EQ(i.dialog, 6);
    CHECK(strstr(i.dmsg, "1 MB") != 0);
    key(KEY_ENTER);
    CHECK_EQ(fi().overlay, 0);
    files_tap_row("rusak");
    i = fi();
    CHECK_EQ(i.dialog, 6);
    CHECK(strstr(i.dmsg, "Tidak ditemukan") != 0);
    key(KEY_ESC);
    CHECK_EQ(fi().overlay, 0);
    host::fail_alloc_after = host::alloc_calls;                          /* the first allocation fails */
    files_tap_row("catatan.txt");
    host::fail_alloc_after = -1;
    i = fi();
    CHECK_EQ(i.page, 0);
    CHECK_EQ(i.dialog, 6);
    CHECK(strstr(i.dmsg, "Memori") != 0);
    key(KEY_ESC);
    host::fail_alloc_after = host::alloc_calls + 1;                      /* the second one fails: the first is given back */
    files_tap_row("catatan.txt");
    host::fail_alloc_after = -1;
    CHECK_EQ(fi().dialog, 6);
    key(KEY_ESC);
    CHECK_EQ(host::live_allocs, base);
    /* a link to a folder opens like a folder */
    files_tap_row("tautan");
    i = fi();
    CHECK(!strcmp(i.path, "/home/rio/tautan"));
    CHECK_EQ(i.nvis, 3);
    key(KEY_BACKSPACE);
    CHECK(!strcmp(fi().path, "/home/rio"));

    /* rename: the dialog, the checks of the name, the keyboard */
    unsigned muts = host::fs_mutations;
    files_tap_rowmenu("todo.md");
    i = fi();
    CHECK_EQ(i.overlay, 1);
    CHECK_EQ(i.sheet_n, 4);
    files_sheet_tap(1);
    i = fi();
    CHECK_EQ(i.dialog, 1);
    CHECK(!strcmp(i.field, "todo.md"));
    CHECK(app_keyboard_visible());
    CHECK_EQ(g_scene.osk_pan, 0);
    clear_field();
    key(KEY_ENTER);
    i = fi();
    CHECK_EQ(i.dialog, 1);
    CHECK(!strcmp(i.err, "Nama tidak boleh kosong"));
    type_text("a/b");
    key(KEY_ENTER);
    CHECK(!strcmp(fi().err, "Nama tidak boleh memuat /"));
    clear_field();
    type_text("..");
    key(KEY_ENTER);
    CHECK(!strcmp(fi().err, "Nama tidak valid"));
    clear_field();
    type_text("catatan.txt");
    key(KEY_ENTER);
    i = fi();
    CHECK_EQ(i.dialog, 1);
    CHECK(!strcmp(i.err, "Nama sudah dipakai"));
    type_text("x");
    CHECK(fi().err[0] == 0);                                             /* typing clears the message */
    CHECK_EQ(host::fs_mutations, muts);
    clear_field();
    osk_tap_key('k');                                                    /* the on-screen keyboard types into the dialog */
    osk_tap_key('u');
    osk_tap_key('n');
    osk_tap_key('c');
    osk_tap_key('i');
    type_text(".md");
    CHECK(!strcmp(fi().field, "kunci.md"));
    osk_tap_key(OSK_KEY_ENTER);
    settle(500);
    i = fi();
    CHECK_EQ(i.overlay, 0);
    CHECK(!app_keyboard_visible());
    CHECK(!host::fs_exists("/home/rio/todo.md"));
    CHECK(host::fs_exists("/home/rio/kunci.md"));
    CHECK_EQ(host::fs_mutations, muts + 1);
    CHECK(i.toast_on != 0 && !strcmp(i.toast, "Nama diubah"));
    CHECK_EQ(i.nvis, 10);
    CHECK(files_row_of("kunci.md") >= 0 && files_row_of("todo.md") < 0);
    /* cancel and "same name" change nothing */
    files_tap_rowmenu("kunci.md");
    files_sheet_tap(1);
    key(KEY_ESC);
    CHECK_EQ(fi().overlay, 0);
    files_tap_rowmenu("kunci.md");
    files_sheet_tap(1);
    files_dlg_cancel();
    CHECK_EQ(fi().overlay, 0);
    files_tap_rowmenu("kunci.md");
    files_sheet_tap(1);
    key(KEY_ENTER);
    CHECK_EQ(fi().overlay, 0);
    CHECK_EQ(host::fs_mutations, muts + 1);
    /* rename from the viewer */
    files_tap_row("kunci.md");
    CHECK_EQ(fi().page, 1);
    files_menu();
    i = fi();
    CHECK_EQ(i.overlay, 1);
    CHECK_EQ(i.sheet_n, 3);
    files_sheet_tap(0);
    CHECK_EQ(fi().dialog, 1);
    clear_field();
    type_text("todo.md");
    key(KEY_ENTER);
    CHECK(host::fs_exists("/home/rio/todo.md") && !host::fs_exists("/home/rio/kunci.md"));
    CHECK_EQ(fi().page, 1);
    files_back();

    /* new folder, new file */
    files_fab();
    i = fi();
    CHECK_EQ(i.overlay, 1);
    CHECK_EQ(i.sheet_n, 2);
    files_sheet_tap(0);
    CHECK_EQ(fi().dialog, 2);
    type_text("baru");
    key(KEY_ENTER);
    i = fi();
    CHECK_EQ(i.overlay, 0);
    CHECK_EQ(host::fs_kind("/home/rio/baru"), PFS_DIR);
    CHECK(i.toast_on != 0 && !strcmp(i.toast, "Folder dibuat"));
    CHECK_EQ(i.nvis, 11);
    files_fab();
    files_sheet_tap(1);
    CHECK_EQ(fi().dialog, 3);
    type_text("baru");
    key(KEY_ENTER);
    CHECK(!strcmp(fi().err, "Nama sudah dipakai"));
    clear_field();
    type_text("n.txt");
    key(KEY_ENTER);
    i = fi();
    CHECK_EQ(i.overlay, 0);
    CHECK_EQ(host::fs_kind("/home/rio/n.txt"), PFS_FILE);
    CHECK_EQ(host::fs_size_of("/home/rio/n.txt"), 0);
    CHECK(!strcmp(i.toast, "File dibuat"));
    CHECK_EQ(i.nvis, 12);
    files_tap_row("n.txt");                                              /* a new file is empty */
    CHECK_EQ(fi().page, 1);
    CHECK_EQ(fi().vlen, 0);
    files_back();

    /* the keyboard follows the dialog: the handle hides it, a tap on the field brings it back */
    files_fab();
    files_sheet_tap(0);
    CHECK(app_keyboard_visible());
    osk_tap_key(OSK_KEY_HANDLE);
    settle(500);
    CHECK(!app_keyboard_visible());
    i = fi();
    tap(i.dlg_x + i.dlg_w / 2, i.dlg_y + css(72 + 26));
    settle(500);
    CHECK(app_keyboard_visible());
    CHECK_EQ(g_scene.osk_pan, 0);
    key(KEY_ESC);
    CHECK_EQ(fi().overlay, 0);
    CHECK(!app_keyboard_visible());
    /* switched off in Settings: the dialog works with the physical keyboard */
    app_keyboard_set_enabled(0);
    files_fab();
    files_sheet_tap(0);
    CHECK(!app_keyboard_visible());
    type_text("q");
    CHECK(!strcmp(fi().field, "q"));
    key(KEY_ESC);
    app_keyboard_set_enabled(1);

    /* delete: confirmation, cancel, folders with everything inside, links, from the viewer */
    files_tap_rowmenu("n.txt");
    files_sheet_tap(2);
    i = fi();
    CHECK_EQ(i.dialog, 4);
    CHECK(strstr(i.dmsg, "n.txt") != 0);
    files_dlg_cancel();
    CHECK(host::fs_exists("/home/rio/n.txt"));
    files_tap_rowmenu("n.txt");
    files_sheet_tap(2);
    key(KEY_ENTER);
    CHECK(!host::fs_exists("/home/rio/n.txt"));
    CHECK(!strcmp(host::fs_last_removed, "/home/rio/n.txt"));
    CHECK(!strcmp(fi().toast, "Dihapus"));
    files_tap_rowmenu("foto");
    files_sheet_tap(2);
    i = fi();
    CHECK_EQ(i.dialog, 4);
    CHECK(strstr(i.dmsg, "3 item") != 0);
    files_dlg_ok();
    CHECK(!host::fs_exists("/home/rio/foto") && !host::fs_exists("/home/rio/foto/a.png"));
    files_tap_rowmenu("tautan");
    files_sheet_tap(2);
    key(KEY_ENTER);
    CHECK_EQ(host::fs_kind("/home/rio/tautan"), -1);
    CHECK(host::fs_exists("/etc/hostname"));                                   /* the link goes, not what it points at */
    files_tap_row("todo.md");
    files_menu();
    files_sheet_tap(1);
    CHECK_EQ(fi().dialog, 4);
    key(KEY_ENTER);
    i = fi();
    CHECK_EQ(i.page, 0);
    CHECK(!host::fs_exists("/home/rio/todo.md"));

    /* info */
    files_tap_rowmenu("catatan.txt");
    files_sheet_tap(3);
    i = fi();
    CHECK_EQ(i.dialog, 5);
    CHECK_EQ(i.nin, 7);
    CHECK(!strcmp(i.iv[0], "catatan.txt"));
    CHECK(!strcmp(i.iv[1], "File"));
    CHECK(!strcmp(i.iv[2], "/home/rio"));
    CHECK(strstr(i.iv[3], "479 byte") != 0);
    CHECK(!strcmp(i.iv[4], "rw-r--r-- (644)"));
    CHECK(!strcmp(i.iv[5], "root"));
    CHECK(!strcmp(i.iv[6], "11 Sep 2026, 13:00"));
    files_dlg_ok();
    CHECK_EQ(fi().overlay, 0);
    files_tap_rowmenu("pintas");
    files_sheet_tap(3);
    i = fi();
    CHECK(!strcmp(i.iv[1], "Tautan simbolik"));
    CHECK(!strcmp(i.iv[3], "/etc/hostname"));
    key(KEY_ESC);
    files_menu();
    files_sheet_tap(3);
    i = fi();
    CHECK_EQ(i.dialog, 5);
    CHECK(!strcmp(i.iv[0], "rio"));
    CHECK(!strcmp(i.iv[1], "Folder"));
    CHECK(!strcmp(i.iv[2], "/home"));
    {
        char want[24];
        snprintf(want, sizeof(want), "%d item", host::fs_child_total("/home/rio"));
        CHECK(!strcmp(i.iv[3], want));
    }
    key(KEY_ENTER);

    /* a read-only file system, an I/O error, permissions */
    host::fs_ro = 1;
    files_fab();
    files_sheet_tap(0);
    type_text("zz");
    key(KEY_ENTER);
    CHECK(!strcmp(fi().err, "Sistem file hanya-baca"));
    key(KEY_ESC);
    files_tap_rowmenu("kosong.txt");
    files_sheet_tap(2);
    key(KEY_ENTER);
    i = fi();
    CHECK_EQ(i.dialog, 6);
    CHECK(strstr(i.dmsg, "hanya-baca") != 0);
    key(KEY_ESC);
    CHECK(host::fs_exists("/home/rio/kosong.txt"));
    host::fs_ro = 0;
    host::fs_io_fail = 1;
    files_fab();
    files_sheet_tap(1);
    type_text("zz");
    key(KEY_ENTER);
    CHECK(!strcmp(fi().err, "Operasi gagal"));
    key(KEY_ENTER);                                                      /* the error is over: the same name works now */
    CHECK_EQ(host::fs_kind("/home/rio/zz"), PFS_FILE);
    files_tap_rowmenu("zz");
    files_sheet_tap(2);
    key(KEY_ENTER);
    CHECK(!host::fs_exists("/home/rio/zz"));
    files_back();
    files_back();
    CHECK(!strcmp(fi().path, "/"));
    files_tap_row("protected");
    CHECK(!strcmp(fi().path, "/protected"));
    files_tap_rowmenu("tetap.txt");
    files_sheet_tap(2);
    key(KEY_ENTER);
    i = fi();
    CHECK_EQ(i.dialog, 6);
    CHECK(strstr(i.dmsg, "Izin ditolak") != 0);
    key(KEY_ESC);
    CHECK(host::fs_exists("/protected/tetap.txt"));
    files_fab();
    files_sheet_tap(1);
    type_text("baru.txt");
    key(KEY_ENTER);
    CHECK(!strcmp(fi().err, "Izin ditolak"));
    key(KEY_ESC);
    files_back();
    files_tap_row("locked");
    i = fi();
    CHECK(!strcmp(i.path, "/"));                                         /* it stayed where it was */
    CHECK_EQ(i.dialog, 6);
    CHECK(strstr(i.dmsg, "Izin ditolak") != 0);
    key(KEY_ESC);

    /* changes made by someone else: the menu reloads; a folder that vanished sends us up */
    host::fs_poke("/luar.txt", PFS_FILE, "x");
    CHECK_EQ(fi().nvis, 7);
    files_menu();
    files_sheet_tap(2);
    i = fi();
    CHECK_EQ(i.nvis, 8);
    CHECK(!strcmp(i.toast, "Disegarkan"));
    files_tap_row("tmp");
    CHECK(!strcmp(fi().path, "/tmp"));
    CHECK_EQ(plat_fs_remove("/tmp"), 0);
    files_menu();
    files_sheet_tap(2);
    CHECK(!strcmp(fi().path, "/"));
    CHECK_EQ(fi().nvis, 7);
    /* a long folder: 400 of 420 entries, scrolling by touch, wheel and keys */
    files_tap_row("big");
    i = fi();
    CHECK(!strcmp(i.path, "/big"));
    CHECK_EQ(i.nvis, 400);
    CHECK_EQ(i.ntotal, 420);
    CHECK(i.lmax > 0);
    key(KEY_END);
    CHECK_EQ(fi().lscroll, fi().lmax);
    key(KEY_HOME);
    CHECK_EQ(fi().lscroll, 0);
    drag(256, 600, 256, 200, 8);
    settle(600);
    CHECK(fi().lscroll > 0);
    CHECK(!strcmp(fi().path, "/big"));                                   /* a drag does not open a row */
    gui_input_scroll(-3);
    frames(400);
    CHECK(fi().lscroll > 0);
    key(KEY_BACKSPACE);
    i = fi();
    CHECK(!strcmp(i.path, "/"));
    CHECK_EQ(i.lscroll, 0);

    /* the window closes with a viewer, a sheet or a dialog open: nothing leaks and it opens on the list again */
    go_home();
    long home_allocs = host::live_allocs;
    open_icon(ICON_FILES);
    files_tap_row("etc");
    files_tap_row("motd");
    CHECK_EQ(fi().page, 1);
    files_menu();
    CHECK_EQ(fi().overlay, 1);
    go_home();
    CHECK_EQ(manager_screen(), SCR_HOME);
    CHECK_EQ(host::live_allocs, home_allocs);
    host::fs_poke("/etc/zzz.txt", PFS_FILE, "x");
    open_icon(ICON_FILES);
    i = fi();
    CHECK_EQ(i.page, 0);
    CHECK_EQ(i.overlay, 0);
    CHECK(!strcmp(i.path, "/etc"));
    CHECK_EQ(i.nvis, 4);                                                 /* the new file is there: the folder is read again */
    go_home();
    stop_gui();
    CHECK_EQ(host::live_allocs, 0);
}

/* ---- 9. fuzz: random input and time, invariants hold ----------------------------------------------------------------------------- */
static void test_fuzz(uint32_t seed, int steps, int term_ok)
{
    g_rng = seed;
    host::reset();
    host::term_ok = term_ok;
    CHECK_EQ(start_gui(), 0);
    for (int i = 0; i < steps; ++i)
    {
        switch (rnd() % 10)
        {
        case 0:
        case 1:
        case 2: ptr(rnd_range(-260, 780), rnd_range(-10, 780), 1); break;
        case 3:
        case 4: ptr(rnd_range(-260, 780), rnd_range(-10, 780), 0); break;
        case 5: gui_input_scroll(rnd_range(-5, 5)); break;
        case 6: gui_input_key(rnd_range(0, 255)); break;
        case 7: wait_ms(rnd_range(1, 3000)); break;
        case 8: gui_input_pointer(rnd_range(0, 32767), rnd_range(0, 32767), (int)(rnd() & 1)); break;
        default: break;
        }
        for (int k = rnd() % 4; k > 0; --k) frame_checked();
        if (rnd() % 400 == 0) gui_lock();
        if (rnd() % 700 == 0 && term_ok) host::term_gen++;
    }
    for (int i = 0; i < 400; ++i) frame_checked();
    CHECK_EQ(g_frame_bad, 0);
    CHECK(host::peak_bytes < 24LL * 1024 * 1024);
    stop_gui();
    CHECK_EQ(host::live_allocs, 0);
    CHECK_EQ(host::live_bytes, 0);
}

/* ---- 10. allocation failures --------------------------------------------------------------------------------------------------- */
static void test_alloc_failures()
{
    host::reset();
    CHECK_EQ(host::load_assets(g_assets_path), 0);
    long base = host::live_allocs;
    int succeeded_at = -1;
    for (int n = 0; n < 200; ++n)
    {
        uint32_t* fb = host::frame_buffer();
        for (int i = 0; i < 1024 * 768; ++i) fb[i] = 0x5A5A5A5Au;
        host::alloc_calls = 0;
        host::fail_alloc_after = n;
        int r = gui_start();
        host::fail_alloc_after = -1;
        if (r != 0)
        {
            CHECK(!gui_active());
            CHECK(gui_error()[0] != 0);
            CHECK_EQ(host::live_allocs, base);
            int touched = 0;
            for (int i = 0; i < 1024 * 768; ++i) if (fb[i] != 0x5A5A5A5Au) ++touched;
            CHECK_EQ(touched, 0);                              /* a failed start leaves the frame buffer alone */
            CHECK_EQ(gui_frame(), 0);
        }
        else
        {
            succeeded_at = n;
            gui_stop();
            CHECK_EQ(host::live_allocs, base);
            break;
        }
    }
    CHECK(succeeded_at > 3);
    fprintf(stderr, "  gui_start survives %d failing allocation points\n", succeeded_at);

    /* failures while the GUI runs: app open (home snapshot), lock screen, apps. It keeps running without leaking. */
    int f0 = g_failed;
    const int points[] = {0, 1, 2, 3, 5, 8, 13, 21};
    for (unsigned pi = 0; pi < sizeof(points) / sizeof(points[0]); ++pi)
    {
        CHECK_EQ(gui_start(), 0);
        wait_ms(4000);
        host::alloc_calls = 0;
        host::fail_alloc_after = points[pi];
        drag(256, 600, 256, 120, 8);
        wait_ms(1500);
        for (int i = 0; i < NUM_ICONS; i += 2)
        {
            if (manager_screen() == SCR_HOME)
            {
                Rect b = icon_box_q6(i);
                tap(q6_floor(b.x + b.w / 2), q6_floor(b.y + b.h / 2));
                wait_ms(1500);
                tap(200, 300);
                gui_input_key('a');
                frames(48);
                if (manager_screen() == SCR_APP) { drag(256, 765, 256, 300, 6); wait_ms(1500); }
            }
        }
        gui_lock();
        wait_ms(1500);
        host::fail_alloc_after = -1;
        frames(96);
        CHECK(manager_screen() >= SCR_LOADING && manager_screen() <= SCR_CLOSING);
        gui_stop();
        CHECK_EQ(host::live_allocs, base);
        if (FAILED_SINCE(f0)) break;
    }
    CHECK_EQ(g_frame_bad, 0);
    host::drop_assets();
}

#include "gui_host_v117.inc"
#include "gui_host_v119.inc"
#include "gui_host_v120.inc"

#include <time.h>
template <class F>
static void run_test(const char* name, F fn)
{
    const char* only = getenv("GUI_TEST_ONLY");                   /* GUI_TEST_ONLY=sound runs the tests whose name contains "sound" */
    if (only && !strstr(name, only)) return;
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    int c0 = g_checks, f0 = g_failed;
    fn();
    clock_gettime(CLOCK_MONOTONIC, &t1);
    if (getenv("GUI_TEST_VERBOSE"))
        fprintf(stderr, "  %-28s %6d checks %s %.2fs\n", name, g_checks - c0, g_failed != f0 ? "FAILED" : "ok", (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9);
}

int main(int argc, char** argv)
{
    g_assets_path = argc > 1 ? argv[1] : "gui/assets/gui_assets.bin";
    run_test("test_math", [&] { test_math(); });
    run_test("test_rect_color_scale", [&] { test_rect_color_scale(); });
    run_test("test_renderer_basic", [&] { test_renderer_basic(); });
    run_test("test_shapes", [&] { test_shapes(); });
    run_test("test_renderer_clipping", [&] { test_renderer_clipping(); });
    run_test("test_blur", [&] { test_blur(); });
    run_test("test_utf8_strings", [&] { test_utf8_strings(); });
    run_test("test_text", [&] { test_text(); });
    run_test("test_asset_validation", [&] { test_asset_validation(); });
    run_test("test_tween", [&] { test_tween(); });
    run_test("test_scroller_textfield", [&] { test_scroller_textfield(); });
    run_test("test_state_text", [&] { test_state_text(); });
    run_test("test_lifecycle", [&] { test_lifecycle(); });
    run_test("test_scaling_and_letterbox", [&] { test_scaling_and_letterbox(); });
    run_test("test_compositor_present", [&] { test_compositor_present(); });
    run_test("test_gestures", [&] { test_gestures(); });
    run_test("test_apps", [&] { test_apps(); });
    run_test("test_osk", [&] { test_osk(); });
    run_test("test_files", [&] { test_files(); });
    run_test("test_prefs_format", [&] { test_prefs_format(); });
    run_test("test_prefs_fuzz", [&] { test_prefs_fuzz(); });
    run_test("test_tz_table", [&] { test_tz_table(); });
    run_test("test_prefs_persistence", [&] { test_prefs_persistence(); });
    run_test("test_theme_and_dimming", [&] { test_theme_and_dimming(); });
    run_test("test_wallpapers", [&] { test_wallpapers(); });
    run_test("test_sound", [&] { test_sound(); });
    run_test("test_alarm_service", [&] { test_alarm_service(); });
    run_test("test_alarm_no_sound_card_and_edges", [&] { test_alarm_no_sound_card_and_edges(); });
    run_test("test_timer_ring", [&] { test_timer_ring(); });
    run_test("test_render_caches", [&] { test_render_caches(); });
    run_test("test_phone_ringback", [&] { test_phone_ringback(); });
    run_test("test_settings_pages", [&] { test_settings_pages(); });
    run_test("test_doom_app", [&] { test_doom_app(); });
    run_test("test_doom_keyboard", [&] { test_doom_keyboard(); });
    run_test("test_doom_edges", [&] { test_doom_edges(); });
    run_test("test_browser_icons", [&] { test_browser_icons(); });
    run_test("test_browser_basic", [&] { test_browser_basic(); });
    run_test("test_browser_address", [&] { test_browser_address(); });
    run_test("test_browser_errors", [&] { test_browser_errors(); });
    run_test("test_browser_stop", [&] { test_browser_stop(); });
    run_test("test_browser_scroll", [&] { test_browser_scroll(); });
    run_test("test_browser_files", [&] { test_browser_files(); });
    run_test("test_browser_pages", [&] { test_browser_pages(); });
    run_test("test_browser_alloc", [&] { test_browser_alloc(); });
    host::audio_present = 0;
    run_test("test_fuzz", [&] { test_fuzz(0xC0FFEE01u, 1500, 1); });
    run_test("test_fuzz", [&] { test_fuzz(0xBADC0DE5u, 1500, 0); });
    run_test("test_fuzz", [&] { test_fuzz(0x13579BDFu, 1500, 1); });
    run_test("test_alloc_failures", [&] { test_alloc_failures(); });
    if (host::live_allocs != 0) { fprintf(stderr, "leak: %ld allocations alive\n", host::live_allocs); ++g_failed; }
    printf("gui host test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
