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

/*
 * Navigation bar: the pill at the bottom edge (css .navbar / .nav-pill). 134 x 5 px at rest, 60 x 3 px and raised by 3px while
 * it is pressed; the touch area is the 34 css px high strip at the bottom of the screen.
 */

namespace gui {

namespace
{
void pill_geometry(const Scene& sc, int* x, int* y, int* w, int* h)
{
    int p = sc.nav_pill;
    int pw = lerp_q16(C6(134), C6(60), p);
    int ph = lerp_q16(C6(5), C6(3), p);
    int ty = lerp_q16(0, -C6(3), p);
    *w = pw;
    *h = ph;
    *x = C6(360) - pw / 2;
    *y = C6(1072) - ph + ty;
}
}   // namespace

Rect navbar_rect() { return rect_make(0, q6_floor(C6(1046)), GUI_VIEW_W, GUI_VIEW_H - q6_floor(C6(1046))); }
Rect nav_hit_rect() { return navbar_rect(); }

void draw_navbar(Surface& d, const Rect& clip, const Scene& sc)
{
    if (!sc.nav_on || sc.nav_op <= 0) return;
    int x, y, w, h;
    pill_geometry(sc, &x, &y, &w, &h);
    int dark_pill = comp_light_window_up();                       /* light application window: a white pill would vanish */
    Color c = dark_pill ? (sc.nav_active ? rgb(32, 33, 36) : rgbp(32, 33, 36, 60)) : (sc.nav_active ? rgb(255, 255, 255) : rgbp(255, 255, 255, 60));
    if (sc.nav_op < 255) c = color_scale(c, (uint32_t)sc.nav_op);
    if (sc.nav_dim > 0 && !dark_pill) c = color_scale(c, (uint32_t)(255 - sc.nav_dim * 235 / 255));
    fill_rrect(d, x, y, w, h, h / 2, h / 2, paint_solid(c), &clip);
}

}   // namespace gui
