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
 * Home screen: status bar, the grid of application icons and the dock (css .app-grid / .dock / .app-icon of RioOS V3).
 * Grid: 4 columns in a 648 css px wide block at top 510 (cells 162 x 85, 18px row gap); dock: 400 x 80 at y 980, radius 30.
 * The four tiles C / M / G / S are placehold.co images in the page; here they are drawn at run time (the images are not part of
 * the package). Terminal is an addition: the page has no terminal.
 */

namespace gui {

const IconDef k_icons[NUM_ICONS] = {
    {-1, 0xFF9500u, "C", &app_placeholder_calc, "Calc"},
    {-1, 0xFF2D55u, "M", &app_placeholder_music, "Music"},
    {-1, 0x34C759u, "G", &app_placeholder_gallery, "Gallery"},
    {-1, 0x007AFFu, "S", &app_placeholder_setting, "Setting"},
    {-1, 0x1C1C1Eu, ">_", &app_terminal, "Terminal"},
    {IMG_APP_PHONE, 0, 0, &app_phone, "Phone"},
    {IMG_APP_MESSAGES, 0, 0, &app_messages, "Messages"},
    {IMG_APP_CLOCK, 0, 0, &app_clock, "clock"},
    {IMG_APP_SETTINGS, 0, 0, &app_settings, "setting"},
};

namespace
{
/* hundredths of a css px -> Q6 viewport px */
int c6h(int v) { return (int)(((long long)v * 2048 + 2250) / 4500); }
}

void icon_rest_pos(int idx, int* x, int* y)
{
    if (idx < DOCK_FIRST)
    {
        int col = idx % 4, row = idx / 4;
        *x = c6h(8950 + 16200 * col);
        *y = c6h(51000 + 10300 * row);
    }
    else
    {
        int j = idx - DOCK_FIRST;
        *x = c6h(19075 + 9450 * j);
        *y = c6h(99250);
    }
}

Rect icon_box_q6(int idx)
{
    int x, y;
    icon_rest_pos(idx, &x, &y);
    Rect r = {x, y, C6(55), C6(55)};
    return r;
}

void draw_home_icon(Surface& d, const Rect& clip, int idx, int x, int y, int scale_q16, int opacity255)
{
    if (opacity255 <= 0) return;
    const IconDef& ic = k_icons[idx];
    int w = C6(55);
    int sw = (int)(((long long)w * scale_q16) >> 16);
    x += (w - sw) / 2;
    y += (w - sw) / 2;
    int r = (int)(((long long)C6(15) * scale_q16) >> 16);
    if (ic.image >= 0)
    {
        const Surface* img = asset_image(ic.image);
        if (!img) return;
        blit_scaled_rrect(d, x, y, sw, sw, r, r, *img, surface_bounds(*img), opacity255, &clip);
        return;
    }
    Color c = rgb((ic.tile >> 16) & 255, (ic.tile >> 8) & 255, ic.tile & 255);
    if (opacity255 < 255) c = color_scale(c, (uint32_t)opacity255);
    fill_rrect(d, x, y, sw, sw, r, r, paint_solid(c), &clip);
    if (scale_q16 > 40000 && ic.letter)
    {
        int lh = ui_line_height(F400_16, FF_ROBOTO);
        Color tc = opacity255 < 255 ? color_scale(rgb(255, 255, 255), (uint32_t)opacity255) : rgb(255, 255, 255);
        ui_text_center(d, &clip, F400_16, FF_ROBOTO, x, sw, y + (sw - lh) / 2, lh, ic.letter, tc, 0);
    }
}

void draw_home_grid(Surface& d, const Rect& clip, const Scene& sc)
{
    for (int i = 0; i < NUM_GRID_ICONS; ++i)
    {
        int x, y;
        icon_rest_pos(i, &x, &y);
        int op = sc.icon_op[i] * sc.grid_op / 255;
        draw_home_icon(d, clip, i, x, y + sc.icon_ty[i], sc.icon_scale[i], op);
    }
}

void draw_dock(Surface& d, const Rect& clip, const Scene& sc)
{
    int op = sc.dock_op;
    if (op <= 0) return;
    /* the dock shrinks about its centre while it fades out (opening an application) */
    int ds = sc.dock_scale <= 0 ? Q16_ONE : sc.dock_scale;
    int fx = C6(160), fy = C6(980) + sc.dock_ty, fw = C6(400), fh = C6(80), fr = C6(30);
    int cx = fx + fw / 2, cy = fy + fh / 2;
    int w = (int)(((long long)fw * ds) >> 16), h = (int)(((long long)fh * ds) >> 16), r = (int)(((long long)fr * ds) >> 16);
    int x = cx - w / 2, y = cy - h / 2;
    uint32_t m = (uint32_t)op;
    ui_shadow(d, &clip, x, y, w, h, r, 0, (int)(((long long)C6(8) * ds) >> 16), (int)(((long long)C6(32) * ds) >> 16), color_scale(rgbp(0, 0, 0, 15), m));
    ui_fill(d, &clip, x, y, w, h, r, color_scale(rgbp(255, 255, 255, 20), m));
    ui_border(d, &clip, x, y, w, h, r, C6(1), color_scale(rgbp(255, 255, 255, 30), m));
    for (int i = DOCK_FIRST; i < NUM_ICONS; ++i)
    {
        int ix, iy;
        icon_rest_pos(i, &ix, &iy);
        iy += sc.dock_ty;
        /* icon centre relative to the dock centre, scaled */
        int icx = ix + C6(55) / 2, icy = iy + C6(55) / 2;
        int ncx = cx + (int)(((long long)(icx - cx) * ds) >> 16), ncy = cy + (int)(((long long)(icy - cy) * ds) >> 16);
        int sscale = (int)(((long long)sc.icon_scale[i] * ds) >> 16);
        draw_home_icon(d, clip, i, ncx - C6(55) / 2, ncy - C6(55) / 2, sscale, sc.icon_op[i] * op / 255);
    }
}

}   // namespace gui
