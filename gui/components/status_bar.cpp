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
 * Status bar: time on the left; signal, wifi, battery and percentage on the right. The home screen bar is a 44 css px high row, the
 * lock screen bar sits at top: 10px and is as high as its tallest item (css .statusbar / .ls-status of RioOS V3).
 */

namespace gui {

Rect status_row_rect(int row_top_q6, int row_h_q6)
{
    int y0 = q6_floor(row_top_q6) - 1;
    int y1 = q6_ceil(row_top_q6 + row_h_q6) + 1;
    return rect_make(0, y0, GUI_VIEW_W, y1 - y0);
}

void draw_status_row(Surface& d, const Rect& clip, int row_top, int row_h, int opacity255)
{
    const Rect* cp = &clip;
    Color white = color_scale(rgb(255, 255, 255), (uint32_t)opacity255);
    Color white85 = color_scale(rgbp(255, 255, 255, 85), (uint32_t)opacity255);

    /* time: font-size 15px, weight 600 (-> Roboto 700), line box "normal" */
    int lh_t = ui_line_height(F700_15, FF_ROBOTO);
    ui_text(d, cp, F700_15, FF_ROBOTO, C6(30), row_top + (row_h - lh_t) / 2, 0, g_info.time, white, 0);

    /* right group, laid out from the right edge (padding-right 24px) */
    int ls = c6t(2);
    int w_pct = ui_text_width(F500_12, g_info.pct, ls);
    int right = C6(720 - 24);
    int pct_x = right - w_pct;
    int body_x = pct_x - C6(5) - C6(25);
    int wifi_x = body_x - C6(6) - C6(16);
    int sig_x = wifi_x - C6(6) - C6(17);
    int grp_h = C6(14);
    int grp_top = row_top + (row_h - grp_h) / 2;
    int icon_y = grp_top + C6(1);

    ui_icon(d, cp, I_STATUS_SIGNAL, q6_round(sig_x), q6_round(icon_y), white);
    ui_icon(d, cp, I_STATUS_WIFI, q6_round(wifi_x), q6_round(icon_y), white);

    /* battery: 25 x 12 body, 1.5px border, radius 3.5, 1.5px padding, nub 1.5 x 5 */
    stroke_rrect(d, body_x, icon_y, C6(25), C6(12), c6t(35), c6t(35), c6t(15), white85, cp);
    int inner_w = C6(19);
    int fill_w = (int)(((long long)inner_w * g_info.batt_draw + 12800) / 25600);
    fill_w = clampi(fill_w, 0, inner_w);
    if (fill_w > 0)
    {
        Color fc = g_info.batt <= 20 ? color_scale(rgb(255, 69, 58), (uint32_t)opacity255) : white;
        fill_rrect(d, body_x + C6(3), icon_y + C6(3), fill_w, C6(6), C6(2), C6(2), paint_solid(fc), cp);
    }
    fill_rrect(d, body_x + C6(25), icon_y + c6t(35), c6t(15), C6(5), C6(1), C6(1), paint_solid(white85), cp);

    /* percentage: 12px, weight 500, letter-spacing .2px */
    int lh_p = ui_line_height(F500_12, FF_ROBOTO);
    ui_text(d, cp, F500_12, FF_ROBOTO, pct_x, grp_top + (grp_h - lh_p) / 2, 0, g_info.pct, white, ls);
}

void draw_home_status(Surface& d, const Rect& clip)
{
    draw_status_row(d, clip, 0, C6(44), 255);
}

}   // namespace gui
