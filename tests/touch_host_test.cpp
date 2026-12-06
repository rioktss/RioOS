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

/* Multi-touch to pointer (include/touch_mt.h, the code of the virtio-input driver): the streams QEMU's GTK window sends for taps, drags,
   two fingers, lifting in either order, garbage, and a fuzz of random events that must never break the invariants. */
#include "touch_mt.h"
#include <cstdio>
#include <cstdlib>

static int g_checks, g_failed;
#define CHECK(c)                                                                          \
    do                                                                                    \
    {                                                                                     \
        ++g_checks;                                                                       \
        if (!(c))                                                                         \
        {                                                                                 \
            ++g_failed;                                                                   \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);            \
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
            std::fprintf(stderr, "FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, va_, vb_); \
        }                                                                                 \
    } while (0)

enum { EV_SYN = 0, EV_KEY = 1, EV_ABS = 3, BTN_TOUCH = 330 };

struct Out
{
    int n;
    int32_t x, y;
    uint32_t pressed;
};

static void feed(TouchMt& t, Out& o, uint32_t type, uint32_t code, int32_t value)
{
    int32_t x = 0, y = 0;
    uint32_t p = 0;
    if (touch_mt_feed(&t, type, code, value, &x, &y, &p))
    {
        ++o.n;
        o.x = x;
        o.y = y;
        o.pressed = p;
    }
}

/* the frames of QEMU's GTK window (console_handle_touch_event): one call = one SYN_REPORT */
struct Finger { int slot; int x, y; bool active; };

static void qemu_frame(TouchMt& t, Out& o, const Finger* f, int nf, int ending_slot)
{
    for (int i = 0; i < nf; ++i)
    {
        if (!f[i].active) continue;
        feed(t, o, EV_ABS, TOUCH_ABS_MT_SLOT, f[i].slot);
        feed(t, o, EV_ABS, TOUCH_ABS_MT_TRACKING, f[i].slot);
        feed(t, o, EV_KEY, BTN_TOUCH, 1);
        feed(t, o, EV_ABS, TOUCH_ABS_MT_POS_X, f[i].x);
        feed(t, o, EV_ABS, TOUCH_ABS_MT_POS_Y, f[i].y);
    }
    if (ending_slot >= 0)
    {
        feed(t, o, EV_ABS, TOUCH_ABS_MT_SLOT, ending_slot);
        feed(t, o, EV_ABS, TOUCH_ABS_MT_TRACKING, -1);
    }
    feed(t, o, EV_SYN, 0, 0);
}

static void fresh(TouchMt& t, Out& o)
{
    touch_mt_init(&t, 0, 32767, 0, 32767);
    o.n = 0;
    o.x = o.y = -1;
    o.pressed = 9;
}

static void test_single_tap()
{
    TouchMt t;
    Out o;
    fresh(t, o);
    Finger f[1] = {{0, 10000, 20000, true}};
    qemu_frame(t, o, f, 1, -1);                                    /* finger lands */
    CHECK_EQ(o.n, 1);
    CHECK_EQ(o.x, 10000);
    CHECK_EQ(o.y, 20000);
    CHECK_EQ(o.pressed, 1);
    qemu_frame(t, o, f, 1, -1);                                    /* held still: a report with the same position */
    CHECK_EQ(o.n, 2);
    CHECK_EQ(o.pressed, 1);
    qemu_frame(t, o, f, 0 + 0, 0);                                 /* nothing active in the frame, slot 0 ends */
    CHECK_EQ(o.n, 3);
    CHECK_EQ(o.pressed, 0);
    CHECK_EQ(o.x, 10000);                                          /* the release is where the finger was */
    CHECK_EQ(o.y, 20000);
    CHECK_EQ(t.primary, -1);
    CHECK_EQ(t.down, 0);

    /* an END for a slot that is not active, and a lone SYN, report nothing */
    int before = o.n;
    qemu_frame(t, o, f, 0, 0);
    qemu_frame(t, o, f, 0, -1);
    CHECK_EQ(o.n, before);
}

static void test_drag_and_retap()
{
    TouchMt t;
    Out o;
    fresh(t, o);
    Finger f[1] = {{0, 1000, 1000, true}};
    qemu_frame(t, o, f, 1, -1);
    for (int i = 1; i <= 20; ++i)
    {
        f[0].x = 1000 + i * 500;
        f[0].y = 1000 + i * 300;
        qemu_frame(t, o, f, 1, -1);
        CHECK_EQ(o.x, 1000 + i * 500);
        CHECK_EQ(o.y, 1000 + i * 300);
        CHECK_EQ(o.pressed, 1);
    }
    qemu_frame(t, o, f, 0, 0);
    CHECK_EQ(o.pressed, 0);
    /* the next tap, on another contact number, presses again at its own place */
    Finger g[1] = {{3, 30000, 500, true}};
    qemu_frame(t, o, g, 1, -1);
    CHECK_EQ(o.pressed, 1);
    CHECK_EQ(o.x, 30000);
    CHECK_EQ(o.y, 500);
    CHECK_EQ(t.primary, 3);
    qemu_frame(t, o, g, 0, 3);
    CHECK_EQ(o.pressed, 0);
}

static void test_two_fingers()
{
    TouchMt t;
    Out o;
    fresh(t, o);
    Finger f[2] = {{0, 5000, 5000, true}, {1, 25000, 25000, false}};
    qemu_frame(t, o, f, 2, -1);
    CHECK_EQ(o.pressed, 1);
    f[1].active = true;                                            /* a second finger lands: the pointer stays with the first */
    int n0 = o.n;
    qemu_frame(t, o, f, 2, -1);
    CHECK_EQ(o.n, n0 + 1);
    CHECK_EQ(o.x, 5000);
    CHECK_EQ(o.y, 5000);
    CHECK_EQ(o.pressed, 1);
    f[1].x = 26000;                                                /* the second finger moves: nothing moves */
    f[1].y = 1000;
    qemu_frame(t, o, f, 2, -1);
    CHECK_EQ(o.x, 5000);
    CHECK_EQ(o.y, 5000);
    f[0].x = 6000;                                                 /* the first moves: the pointer follows */
    qemu_frame(t, o, f, 2, -1);
    CHECK_EQ(o.x, 6000);
    /* the first finger lifts first: release, and the second does NOT take over */
    f[0].active = false;
    qemu_frame(t, o, f, 2, 0);
    CHECK_EQ(o.pressed, 0);
    CHECK_EQ(t.primary, -1);
    int n1 = o.n;
    f[1].x = 20000;
    qemu_frame(t, o, f, 2, -1);                                    /* the second keeps sliding: no event at all */
    CHECK_EQ(o.n, n1);
    qemu_frame(t, o, f, 0, 1);                                     /* and lifts: no event */
    CHECK_EQ(o.n, n1);
    CHECK_EQ(t.active[1], 0);

    /* a new finger afterwards drives the pointer again */
    Finger h[1] = {{2, 100, 200, true}};
    qemu_frame(t, o, h, 1, -1);
    CHECK_EQ(o.n, n1 + 1);
    CHECK_EQ(o.pressed, 1);
    CHECK_EQ(o.x, 100);
    qemu_frame(t, o, h, 0, 2);
    CHECK_EQ(o.pressed, 0);

    /* the second finger lifts first: the pointer is not disturbed */
    fresh(t, o);
    Finger k[2] = {{4, 7000, 8000, true}, {5, 9000, 1000, true}};
    qemu_frame(t, o, k, 1, -1);
    qemu_frame(t, o, k, 2, -1);
    k[1].active = false;
    qemu_frame(t, o, k, 2, 5);
    CHECK_EQ(o.n, 3);                                              /* the end frame changed nothing: no pointer report */
    CHECK_EQ(o.pressed, 1);
    CHECK_EQ(t.primary, 4);
    qemu_frame(t, o, k, 0, 4);
    CHECK_EQ(o.pressed, 0);
}

static void test_ranges_and_garbage()
{
    TouchMt t;
    Out o;
    touch_mt_init(&t, 100, 4195, 0, 2047);                          /* a real panel: 0..4095 / 0..2047 style ranges with an offset */
    o.n = 0;
    Finger f[1] = {{0, 100, 0, true}};
    qemu_frame(t, o, f, 1, -1);
    CHECK_EQ(o.x, 0);
    CHECK_EQ(o.y, 0);
    f[0].x = 4195;
    f[0].y = 2047;
    qemu_frame(t, o, f, 1, -1);
    CHECK_EQ(o.x, 32767);
    CHECK_EQ(o.y, 32767);
    f[0].x = 2147;                                                 /* the middle */
    f[0].y = 1023;
    qemu_frame(t, o, f, 1, -1);
    CHECK(o.x > 16000 && o.x < 16800);
    CHECK(o.y > 16000 && o.y < 16800);
    f[0].x = -50;                                                  /* outside: clamped */
    f[0].y = 99999;
    qemu_frame(t, o, f, 1, -1);
    CHECK_EQ(o.x, 0);
    CHECK_EQ(o.y, 32767);

    /* slot numbers out of range are ignored, including their end and their position */
    fresh(t, o);
    feed(t, o, EV_ABS, TOUCH_ABS_MT_SLOT, TOUCH_MT_SLOTS);
    feed(t, o, EV_ABS, TOUCH_ABS_MT_TRACKING, 5);
    feed(t, o, EV_ABS, TOUCH_ABS_MT_POS_X, 1000);
    feed(t, o, EV_SYN, 0, 0);
    CHECK_EQ(o.n, 0);
    feed(t, o, EV_ABS, TOUCH_ABS_MT_SLOT, -3);
    feed(t, o, EV_ABS, TOUCH_ABS_MT_TRACKING, 5);
    feed(t, o, EV_SYN, 0, 0);
    CHECK_EQ(o.n, 0);
    CHECK_EQ(t.primary, -1);

    /* BTN_TOUCH and ABS_X / ABS_Y alone (a single-touch screen read as multi-touch) do nothing */
    feed(t, o, EV_KEY, BTN_TOUCH, 1);
    feed(t, o, EV_ABS, 0, 1234);
    feed(t, o, EV_ABS, 1, 4321);
    feed(t, o, EV_SYN, 0, 0);
    CHECK_EQ(o.n, 0);
    CHECK_EQ(t.down, 0);

    /* a position before the tracking id of the same frame (a different order): the press carries the position of the same frame */
    fresh(t, o);
    feed(t, o, EV_ABS, TOUCH_ABS_MT_SLOT, 0);
    feed(t, o, EV_ABS, TOUCH_ABS_MT_TRACKING, 0);
    feed(t, o, EV_ABS, TOUCH_ABS_MT_POS_X, 8000);
    feed(t, o, EV_ABS, TOUCH_ABS_MT_POS_Y, 9000);
    feed(t, o, EV_SYN, 0, 0);
    CHECK_EQ(o.n, 1);
    CHECK_EQ(o.x, 8000);
    CHECK_EQ(o.y, 9000);
    /* a contact that gets a new tracking id without ending (a device that reuses the slot) is the same contact */
    feed(t, o, EV_ABS, TOUCH_ABS_MT_TRACKING, 77);
    feed(t, o, EV_SYN, 0, 0);
    CHECK_EQ(o.n, 1);
    CHECK_EQ(t.primary, 0);
}

static uint32_t rnd_state = 12345;
static uint32_t rnd() { rnd_state = rnd_state * 1664525u + 1013904223u; return rnd_state >> 8; }

static const uint32_t k_codes[8] = {TOUCH_ABS_MT_SLOT, TOUCH_ABS_MT_TRACKING, TOUCH_ABS_MT_POS_X, TOUCH_ABS_MT_POS_Y, 0, 1, 0x18, 0x3f};

static void test_fuzz()
{
    TouchMt t;
    Out o;
    for (int round = 0; round < 40; ++round)
    {
        int32_t lo = (int32_t)(rnd() % 100), hi = lo + 1 + (int32_t)(rnd() % 5000);
        touch_mt_init(&t, lo, hi, lo, hi);
        o.n = 0;
        for (int i = 0; i < 20000; ++i)
        {
            uint32_t kind = rnd() % 8;
            uint32_t type = (kind == 0) ? EV_SYN : (kind == 1) ? EV_KEY : EV_ABS;
            uint32_t code = (type == EV_ABS) ? k_codes[rnd() % 8] : (type == EV_SYN ? (rnd() % 3 == 0 ? 1u : 0u) : 330u);
            int32_t value = (int32_t)(rnd() % 40) - 12;
            if (code == TOUCH_ABS_MT_POS_X || code == TOUCH_ABS_MT_POS_Y) value = (int32_t)(rnd() % (uint32_t)(hi + 200)) - 100;
            feed(t, o, type, code, value);
            /* invariants after every event */
            CHECK(t.x >= 0 && t.x <= 32767 && t.y >= 0 && t.y <= 32767);
            CHECK(t.cur >= -1 && t.cur < TOUCH_MT_SLOTS);
            CHECK(t.primary >= -1 && t.primary < TOUCH_MT_SLOTS);
            CHECK(t.primary < 0 || t.active[t.primary]);
            CHECK(t.primary >= 0 || t.down == 0);
            CHECK(t.down == 0 || t.down == 1);
        }
        /* lifting every contact always ends in "no finger, button up", whatever happened before */
        for (int s = 0; s < TOUCH_MT_SLOTS; ++s)
        {
            feed(t, o, EV_ABS, TOUCH_ABS_MT_SLOT, s);
            feed(t, o, EV_ABS, TOUCH_ABS_MT_TRACKING, -1);
        }
        feed(t, o, EV_SYN, 0, 0);
        CHECK_EQ(t.primary, -1);
        CHECK_EQ(t.down, 0);
        CHECK_EQ(t.dirty, 0);
    }
}

int main()
{
    test_single_tap();
    test_drag_and_retap();
    test_two_fingers();
    test_ranges_and_garbage();
    test_fuzz();
    std::printf("touch host test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
