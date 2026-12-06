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

#ifndef RIOOS_TOUCH_MT_H
#define RIOOS_TOUCH_MT_H

#include "types.h"

/*
 * Multi-touch (Linux "protocol B": ABS_MT_SLOT selects a contact, ABS_MT_TRACKING_ID >= 0 starts it and -1 ends it, ABS_MT_POSITION_X/Y
 * move it, SYN_REPORT closes the frame) reduced to what the GUI needs: the pointer. The first finger that lands while no other
 * finger drives the pointer becomes the pointer (press at its position, drag with it, release when it lifts); every other finger is
 * ignored until it lifts, and a second finger never takes the pointer over from the first. Header only so that the host tests run
 * exactly the code of the driver (tests/touch_host_test.cpp).
 *
 * QEMU's GTK window sends touches like this (ui/console.c console_handle_touch_event): for every active contact in every frame
 * SLOT, TRACKING_ID (the slot number), BTN_TOUCH = 1 (never 0), POSITION_X, POSITION_Y; for a lifted contact SLOT and TRACKING_ID = -1.
 * BTN_TOUCH is therefore ignored for multi-touch devices: the contacts alone say whether a finger is down.
 */
#define TOUCH_MT_SLOTS          10
#define TOUCH_ABS_MT_SLOT       0x2fU
#define TOUCH_ABS_MT_POS_X      0x35U
#define TOUCH_ABS_MT_POS_Y      0x36U
#define TOUCH_ABS_MT_TRACKING   0x39U

struct TouchMt
{
    int cur;                         /* the contact the next events are about (-1: a slot number out of range) */
    int primary;                     /* the contact that drives the pointer (-1: none) */
    uint8_t active[TOUCH_MT_SLOTS];
    int32_t x, y;                    /* the pointer, 0..32767 */
    int32_t min_x, max_x, min_y, max_y;
    uint32_t down;                   /* the pointer button */
    uint32_t dirty;                  /* x, y or down changed since the caller last looked */
};

static inline void touch_mt_init(TouchMt* t, int32_t min_x, int32_t max_x, int32_t min_y, int32_t max_y)
{
    t->cur = 0;
    t->primary = -1;
    for (int i = 0; i < TOUCH_MT_SLOTS; ++i) t->active[i] = 0;
    t->x = 16384;
    t->y = 16384;
    t->min_x = min_x;
    t->max_x = max_x;
    t->min_y = min_y;
    t->max_y = max_y;
    t->down = 0;
    t->dirty = 0;
}

static inline int32_t touch_mt_norm(int32_t value, int32_t minimum, int32_t maximum)
{
    if (maximum <= minimum) return 0;
    if (value <= minimum) return 0;
    if (value >= maximum) return 32767;
    return (int32_t)(((uint64_t)(uint32_t)(value - minimum) * 32767ULL) / (uint32_t)(maximum - minimum));
}

/* one EV_ABS event of a multi-touch device; returns 1 when the code was a multi-touch axis (consumed) */
static inline int touch_mt_abs(TouchMt* t, uint32_t code, int32_t value)
{
    switch (code)
    {
        case TOUCH_ABS_MT_SLOT:
            t->cur = (value >= 0 && value < TOUCH_MT_SLOTS) ? value : -1;
            return 1;
        case TOUCH_ABS_MT_TRACKING:
            if (t->cur < 0) return 1;
            if (value < 0)
            {
                if (t->active[t->cur])
                {
                    t->active[t->cur] = 0;
                    if (t->primary == t->cur)
                    {
                        t->primary = -1;
                        if (t->down)
                        {
                            t->down = 0;
                            t->dirty = 1;
                        }
                    }
                }
            }
            else if (!t->active[t->cur])
            {
                t->active[t->cur] = 1;
                if (t->primary < 0)
                {
                    t->primary = t->cur;
                    t->down = 1;
                    t->dirty = 1;
                }
            }
            return 1;
        case TOUCH_ABS_MT_POS_X:
            if (t->cur >= 0 && t->cur == t->primary)
            {
                t->x = touch_mt_norm(value, t->min_x, t->max_x);
                t->dirty = 1;
            }
            return 1;
        case TOUCH_ABS_MT_POS_Y:
            if (t->cur >= 0 && t->cur == t->primary)
            {
                t->y = touch_mt_norm(value, t->min_y, t->max_y);
                t->dirty = 1;
            }
            return 1;
        default:
            return 0;
    }
}

/* one raw event of a multi-touch device (type / code / value of the virtio-input event). Returns 1 when the frame (SYN_REPORT) that this
   event closes changed the pointer: *x, *y (0..32767) and *pressed are then the pointer event to deliver. */
static inline int touch_mt_feed(TouchMt* t, uint32_t type, uint32_t code, int32_t value, int32_t* x, int32_t* y, uint32_t* pressed)
{
    if (type == 3U)                      /* EV_ABS */
    {
        touch_mt_abs(t, code, value);
        return 0;
    }
    if (type == 0U && code == 0U && t->dirty)    /* EV_SYN / SYN_REPORT */
    {
        *x = t->x;
        *y = t->y;
        *pressed = t->down;
        t->dirty = 0;
        return 1;
    }
    return 0;                            /* BTN_TOUCH, ABS_X / ABS_Y copies, anything else */
}

#endif
