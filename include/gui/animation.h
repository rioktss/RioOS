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

#ifndef RIOOS_GUI_ANIMATION_H
#define RIOOS_GUI_ANIMATION_H

#include "gui/gfx.h"

/*
 * Time based animations. Nothing here sleeps or spins: a Tween is just "from -> to over dur ms starting at t0",
 * evaluated with the current millisecond clock whenever a frame is painted, so a slow frame skips ahead instead of
 * stretching the animation. Easings are the CSS cubic-béziers of the RioOS V3 reference.
 */

namespace gui {

enum Ease
{
    EASE_LINEAR = 0,
    EASE_IOS,           /* cubic-bezier(0.32, 0.72, 0, 1)     */
    EASE_SPRING,        /* cubic-bezier(0.20, 1.20, 0.35, 1)  */
    EASE_CLOSE,         /* cubic-bezier(0.50, 0, 1, 1)        */
    EASE_OUT,           /* cubic-bezier(0.22, 1, 0.36, 1)     */
    EASE_CSS_OUT,       /* CSS "ease-out"                     */
    EASE_CSS_EASE,      /* CSS "ease"                         */
    EASE_BACK,          /* cubic-bezier(0.34, 1.56, 0.64, 1)  */
    EASE_COUNT
};

#define Q16_ONE 65536

/* eased progress (Q16, 0..65536; spring overshoots a little) for raw progress p (Q16) */
int ease_apply(int ease, int p);
/* linear interpolation in Q16: a + (b - a) * t */
static inline int lerp_q16(int a, int b, int t) { return a + (int)(((long long)(b - a) * t) >> 16); }

struct Tween
{
    int active;
    uint32_t t0;            /* clock value when the delay starts */
    int delay, dur;         /* ms */
    int ease;
    int from, to;           /* any unit */
};

void tween_start(Tween* t, uint32_t now, int from, int to, int dur_ms, int delay_ms, int ease);
void tween_stop(Tween* t);                              /* freezes: inactive, value() keeps returning `to` */
/* raw progress 0..65536 of the running animation (0 during the delay) */
int tween_progress(const Tween* t, uint32_t now);
int tween_value(const Tween* t, uint32_t now);          /* eased from -> to */
int tween_running(const Tween* t, uint32_t now);        /* 1 until the animation (delay + duration) is over */
/* the animation reached its end since the last call; clears `active` exactly once */
int tween_finished(Tween* t, uint32_t now);

}   /* namespace gui */

#endif
