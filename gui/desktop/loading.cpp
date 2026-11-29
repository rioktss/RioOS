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
 * Loading screen (css #loading-screen): black, the RioOS logo that fades in while it grows from 85 %, "V3.0 BETA" at 55 % and the
 * spinner ring (4px, the top quarter white) turning once a second. The page shows it for 2.5 s and fades it out over 0.65 s.
 * The logo is Paytone One in the page; Poppins Bold stands in because Paytone One is not part of the package.
 */

namespace gui {

namespace
{
Surface g_logo;                 /* the logo text, rendered once (transparent background) */
int g_logo_ready;
int g_logo_w, g_logo_h;

void build_logo()
{
    g_logo_ready = 1;
    const Font* f = font_get(F_LOGO);
    if (!f) return;
    int ls = C6(6);
    int tw = ui_text_width(F_LOGO, "RioOS", ls);
    g_logo_w = q6_ceil(tw) + 2;
    g_logo_h = q6_ceil(C6(108)) + 2;
    g_logo = surface_alloc(g_logo_w, g_logo_h);
    if (!g_logo.px) return;
    Rect all = surface_bounds(g_logo);
    ui_text(g_logo, &all, F_LOGO, FF_ROBOTO, 0, c6t(11), C6(108), "RioOS", rgb(255, 255, 255), ls);
}
}   // namespace

void loading_free()
{
    surface_free(&g_logo);
    g_logo_ready = 0;
}

void draw_loading(Surface& d, const Rect& clip, const Scene& sc)
{
    if (sc.loading_op <= 0) return;
    if (!g_logo_ready) build_logo();
    Rect c = rect_intersect(clip, surface_bounds(d));
    if (rect_empty(c)) return;
    uint32_t op = (uint32_t)sc.loading_op;
    fill_rect(d, c, color_premul(0, 0, 0, op), 0);

    /* logo: block 244.92 x 108 centred at x = 360, top 441.5; scaled about its centre */
    if (g_logo.px)
    {
        int bw = ui_text_width(F_LOGO, "RioOS", C6(6));
        int cx = C6(360), cy = c6t(4955);
        int sw = (int)(((long long)bw * sc.logo_scale) >> 16);
        int sh = (int)(((long long)C6(108) * sc.logo_scale) >> 16);
        int lop = (int)(((long long)sc.logo_op * sc.loading_op) >> 16);
        Rect sr = surface_bounds(g_logo);
        int x = cx - sw / 2, y = cy - sh / 2;
        if (sc.logo_scale == Q16_ONE)
            blit_surface(d, q6_round(x), q6_round(y), g_logo, sr, lop, &c);
        else
            blit_scaled(d, x, y, (int)(((long long)g_logo_w * 64 * sc.logo_scale) >> 16), (int)(((long long)g_logo_h * 64 * sc.logo_scale) >> 16), g_logo,
                        sr, lop, &c);
    }

    /* "V3.0 BETA": 13px, letter-spacing 3px, opacity .55, colour of the page body (227,227,227) */
    {
        int lh = ui_line_height(F400_13, FF_ROBOTO);
        Color tc = color_scale(color_premul(227, 227, 227, 140), op);
        ui_text_center(d, &c, F400_13, FF_ROBOTO, 0, C6(720), c6t(5535), lh, "V3.0 BETA", tc, c6t(30));
    }

    /* spinner: 50px circle, 4px ring; border-top white = 90 degrees around the top, turning clockwise */
    {
        int cx = C6(360), cy = c6t(6135);
        fill_arc(d, cx, cy, C6(21), C6(25), 0, 65536, color_scale(rgbp(255, 255, 255, 20), op), &c);
        int a0 = sc.spin - 8192, a1 = sc.spin + 8192;
        if (a0 < 0)
        {
            a0 += 65536;
            a1 += 65536;
        }
        fill_arc(d, cx, cy, C6(21), C6(25), a0, a1, color_scale(rgb(255, 255, 255), op), &c);
    }
}

}   // namespace gui
