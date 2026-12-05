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
 * Control centre (css .cc of RioOS V3): a panel from the top edge, 65 % of the screen high, translucent dark with a 30px backdrop
 * blur and 180 % saturation, 40px bottom corners, a shadow, the heading "Control Center" and four pill buttons.
 * The panel slides down with the pointer (translateY((p - 1) * height)). Closed, it sits right above the screen and its shadow
 * (0 15px 50px, 35 %) still darkens the top of the screen, as in the page.
 */

namespace gui {

namespace
{
ShadowSprite g_cc_shadow;                /* the shadow of the closed panel (and of the fully open one) does not change between frames */
}

int cc_height_q6() { return (int)(((long long)GUI_VIEW_H * 64 * 65) / 100); }

Rect cc_rect(int p_q16)
{
    int h = cc_height_q6();
    int bottom = (int)(((long long)h * p_q16) >> 16);
    int y1 = q6_ceil(bottom) + 72;                               /* the shadow reaches about 64 px below the panel */
    if (y1 > GUI_VIEW_H) y1 = GUI_VIEW_H;
    return rect_make(0, 0, GUI_VIEW_W, y1);
}

namespace
{
/* saturate(180%) of a premultiplied opaque pixel */
inline uint32_t saturate180(uint32_t p)
{
    int r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255;
    int lum = (r * 54 + g * 183 + b * 19) >> 8;              /* 0.2126 / 0.7152 / 0.0722 */
    int nr = lum + ((r - lum) * 461 >> 8);                    /* x 1.8 */
    int ng = lum + ((g - lum) * 461 >> 8);
    int nb = lum + ((b - lum) * 461 >> 8);
    nr = clampi(nr, 0, 255);
    ng = clampi(ng, 0, 255);
    nb = clampi(nb, 0, 255);
    return 0xFF000000u | ((uint32_t)nr << 16) | ((uint32_t)ng << 8) | (uint32_t)nb;
}
}   // namespace

void draw_control_center(Surface& d, const Rect& clip, const Scene& sc)
{
    int p = sc.cc_p < 0 ? 0 : sc.cc_p;
    int h = cc_height_q6();
    int ty = (int)(((long long)(p - Q16_ONE) * h) >> 16);       /* <= 0 */
    /* the box is extended upwards so that only the bottom corners are round */
    int ext = C6(40);
    int bx = 0, by = ty - ext, bw = q6(GUI_VIEW_W), bh = h + ext;
    int radius = C6(40);

    Rect vis = rect_intersect(rect_make(0, 0, GUI_VIEW_W, q6_ceil(ty + h)), VIEW_RECT);
    if (p == 0) vis = rect_make(0, 0, 0, 0);          /* the closed panel is above the screen, but its shadow still falls onto it */
    Rect cr = rect_intersect(vis, clip);
    Rect shadow_area = rect_intersect(clip, rect_make(0, 0, GUI_VIEW_W, GUI_VIEW_H));
    if (rect_empty(shadow_area)) return;

    /* 1. backdrop of the whole visible panel: copy, blur 30px, saturate */
    Surface& tmp = comp_tmp();
    int have_backdrop = 0;
    if (!rect_empty(vis) && tmp.px)
    {
        Rect t = rect_make(0, 0, vis.w, vis.h);
        surface_copy_rect(tmp, 0, 0, d, vis);
        surface_blur_lowres(tmp, t, C6(30), 2);                       /* blur(30px): sigma = 30 css px */
        for (int y = 0; y < vis.h; ++y)
        {
            uint32_t* row = tmp.px + (long long)y * tmp.stride;
            for (int x = 0; x < vis.w; ++x) row[x] = saturate180(row[x]);
        }
        have_backdrop = 1;
    }

    /* 2. shadow 0 15px 50px rgba(0,0,0,.35), only outside the panel */
    shadow_rrect_outside_cached(g_cc_shadow, d, bx, by, bw, bh, radius, radius, 0, C6(15), C6(25), rgbp(0, 0, 0, 35), &shadow_area);

    if (p == 0) return;

    /* 3. the blurred backdrop replaces what is under the panel (rounded bottom corners) */
    if (have_backdrop && !rect_empty(cr))
        blit_scaled_masked(d, q6(vis.x), q6(vis.y), q6(vis.w), q6(vis.h), bx, by, bw, bh, radius, radius, tmp, rect_make(0, 0, vis.w, vis.h), 255, &cr);

    /* 4. tint rgba(30,30,30,.55) */
    fill_rrect(d, bx, by, bw, bh, radius, radius, paint_solid(rgbp(30, 30, 30, 55)), &cr);

    /* 5. content: padding 20, "Control Center" (h3, 18.72px bold, centred), gap 15, four buttons of 90px */
    int lh = ui_line_height(F700_19, FF_ROBOTO);
    ui_text_center(d, &cr, F700_19, FF_ROBOTO, 0, C6(720), ty + C6(20), lh, "Control Center", rgb(255, 255, 255), 0);
    static const char* const k_labels[4] = {"WiFi", "Data", "Bluetooth", "Flash"};
    int col_w = (C6(680) - 3 * C6(15)) / 4;
    int btn_top = ty + C6(20) + C6(22) + C6(15);
    int lhb = ui_line_height(F400_13, FF_ROBOTO);
    for (int i = 0; i < 4; ++i)
    {
        int x = C6(20) + i * (col_w + C6(15));
        ui_fill(d, &cr, x, btn_top, col_w, C6(90), C6(45), rgbp(255, 255, 255, 15));
        ui_text_center(d, &cr, F400_13, FF_ROBOTO, x, col_w, btn_top + (C6(90) - lhb) / 2, lhb, k_labels[i], rgb(255, 255, 255), 0);
    }
}

}   // namespace gui
