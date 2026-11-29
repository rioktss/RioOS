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

#include "gui/animation.h"

namespace gui {

namespace
{
struct Curve
{
    int x1, y1, x2, y2;     /* Q16 */
};

/* CSS cubic-bezier control points in Q16: v * 65536 */
const Curve k_curves[EASE_COUNT] = {
    {0, 0, 65536, 65536},                 /* linear */
    {20972, 47186, 0, 65536},             /* 0.32, 0.72, 0, 1 */
    {13107, 78643, 22938, 65536},         /* 0.20, 1.20, 0.35, 1 */
    {32768, 0, 65536, 65536},             /* 0.50, 0, 1, 1 */
    {14418, 65536, 23593, 65536},         /* 0.22, 1, 0.36, 1 */
    {0, 0, 26214, 65536},                 /* ease-out: 0, 0, 0.58, 1 */
    {16384, 6554, 16384, 65536},          /* ease: 0.25, 0.1, 0.25, 1 */
    {22282, 102236, 41943, 65536},        /* 0.34, 1.56, 0.64, 1 */
};
}   // namespace

int ease_apply(int ease, int p)
{
    if (ease <= EASE_LINEAR || ease >= EASE_COUNT) return p < 0 ? 0 : (p > 65536 ? 65536 : p);
    const Curve& c = k_curves[ease];
    return cubic_bezier(c.x1, c.y1, c.x2, c.y2, p);
}

void tween_start(Tween* t, uint32_t now, int from, int to, int dur_ms, int delay_ms, int ease)
{
    t->active = 1;
    t->t0 = now;
    t->delay = delay_ms < 0 ? 0 : delay_ms;
    t->dur = dur_ms < 1 ? 1 : dur_ms;
    t->ease = ease;
    t->from = from;
    t->to = to;
}

void tween_stop(Tween* t)
{
    t->active = 0;
    t->from = t->to;
    t->delay = 0;
    t->dur = 1;
}

int tween_progress(const Tween* t, uint32_t now)
{
    if (!t->active) return 65536;
    int el = (int)(now - t->t0) - t->delay;
    if (el <= 0) return 0;
    if (el >= t->dur) return 65536;
    return (int)(((long long)el * 65536) / t->dur);
}

int tween_value(const Tween* t, uint32_t now)
{
    if (!t->active) return t->to;
    int el = (int)(now - t->t0) - t->delay;
    if (el <= 0) return t->from;
    if (el >= t->dur) return t->to;
    int p = (int)(((long long)el * 65536) / t->dur);
    int e = ease_apply(t->ease, p);
    return t->from + (int)(((long long)(t->to - t->from) * e) >> 16);
}

int tween_running(const Tween* t, uint32_t now)
{
    if (!t->active) return 0;
    return (int)(now - t->t0) < t->delay + t->dur;
}

int tween_finished(Tween* t, uint32_t now)
{
    if (!t->active) return 0;
    if ((int)(now - t->t0) < t->delay + t->dur) return 0;
    t->active = 0;
    t->from = t->to;
    return 1;
}

}   /* namespace gui */
