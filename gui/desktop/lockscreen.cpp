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
 * Lock screen (css .lockscreen of RioOS V3): the wallpaper at 60 % brightness, status bar at the top, the time (90px, weight 900 ->
 * Roboto 700, letter-spacing 2px) and the date (18px, 90 % opacity, text-shadow 0 2px 10px) in the upper third, and the flash and
 * camera buttons (50px circles, 20 % white, 1px border, backdrop blur 15px, shadow) at the bottom corners.
 */

namespace gui {

namespace
{
Surface g_lockwall;
Surface g_patch[2];             /* blurred wallpaper behind each button (integer aligned) */
Rect g_patch_rect[2];
Surface g_dshadow;              /* blurred shadow of the date text */
char g_dshadow_text[40];
int g_ready;

const int PAD_PX = 24;

Rect button_box(int which)      /* css: 50 x 50 at bottom 25, left / right 30 (Q6, as a Rect with Q6 fields) */
{
    Rect r;
    r.x = which == 0 ? C6(30) : C6(720 - 30 - 50);
    r.y = C6(1080 - 25 - 50);
    r.w = C6(50);
    r.h = C6(50);
    return r;
}

void build_patch(int which)
{
    Rect b = button_box(which);
    int margin = 40;
    Rect region = rect_make(q6_floor(b.x) - margin, q6_floor(b.y) - margin, q6_ceil(b.w) + 2 + 2 * margin, q6_ceil(b.h) + 2 + 2 * margin);
    region = rect_intersect(region, VIEW_RECT);
    Surface work = surface_alloc(region.w, region.h);
    if (!work.px) return;
    surface_copy_rect(work, 0, 0, g_lockwall, region);
    surface_blur(work, surface_bounds(work), C6(15));            /* backdrop-filter: blur(15px) */
    Rect inner = rect_make(q6_floor(b.x), q6_floor(b.y), q6_ceil(b.x + b.w) - q6_floor(b.x), q6_ceil(b.y + b.h) - q6_floor(b.y));
    g_patch[which] = surface_alloc(inner.w, inner.h);
    if (g_patch[which].px)
    {
        surface_copy_rect(g_patch[which], 0, 0, work, rect_make(inner.x - region.x, inner.y - region.y, inner.w, inner.h));
        g_patch_rect[which] = inner;
    }
    surface_free(&work);
}

void build_date_shadow()
{
    surface_free(&g_dshadow);
    ui_copy(g_dshadow_text, (int)sizeof(g_dshadow_text), g_info.date);
    int tw = ui_text_width(F400_18, g_info.date, 0);
    int lh = ui_line_height(F400_18, FF_ROBOTO);
    int w = q6_ceil(tw) + 2 * PAD_PX, h = q6_ceil(lh) + 2 * PAD_PX;
    g_dshadow = surface_alloc(w, h);
    if (!g_dshadow.px) return;
    Rect all = surface_bounds(g_dshadow);
    ui_text(g_dshadow, &all, F400_18, FF_ROBOTO, q6(PAD_PX), q6(PAD_PX), lh, g_info.date, rgb(0, 0, 0), 0);
    surface_blur(g_dshadow, all, C6(5));                        /* blur radius 10px = sigma 5 css px */
}
}   // namespace

int lock_ready() { return g_ready; }

/* which lock screen button (1 flash, 2 camera) lies under the viewport pixel, 0 for none */
int lock_button_at(int vx, int vy)
{
    int px = vx * 64 + 32, py = vy * 64 + 32;
    for (int i = 0; i < 2; ++i)
    {
        Rect b = button_box(i);
        if (px >= b.x && px < b.x + b.w && py >= b.y && py < b.y + b.h) return i + 1;
    }
    return 0;
}
Surface& lock_wall() { return g_lockwall; }

void lock_free()
{
    surface_free(&g_lockwall);
    surface_free(&g_patch[0]);
    surface_free(&g_patch[1]);
    surface_free(&g_dshadow);
    g_dshadow_text[0] = 0;
    g_ready = 0;
}

void comp_text_cache_reset() { g_dshadow_text[0] = 0; }

int lock_prepare()
{
    lock_free();
    const Surface* wall = asset_image(IMG_WALLPAPER);
    if (!wall) return -1;
    g_lockwall = surface_alloc(GUI_VIEW_W, GUI_VIEW_H);
    if (!g_lockwall.px) return -1;
    g_lockwall.opaque = 1;
    /* filter: brightness(.6) */
    for (int y = 0; y < GUI_VIEW_H && y < wall->h; ++y)
    {
        const uint32_t* s = wall->px + (long long)y * wall->stride;
        uint32_t* t = g_lockwall.px + (long long)y * g_lockwall.stride;
        for (int x = 0; x < GUI_VIEW_W && x < wall->w; ++x)
        {
            uint32_t p = s[x];
            uint32_t r = ((p >> 16) & 255) * 153u / 255u, g = ((p >> 8) & 255) * 153u / 255u, b = (p & 255) * 153u / 255u;
            t[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
    build_patch(0);
    build_patch(1);
    g_ready = 1;
    return 0;
}

static void draw_button(Surface& d, const Rect& clip, int which, int dy, int press, uint32_t op)
{
    Rect b = button_box(which);
    int scale = press ? 60293 : Q16_ONE;                        /* :active -> scale(.92) */
    int w = (int)(((long long)b.w * scale) >> 16);
    int x = b.x + (b.w - w) / 2, y = b.y + dy + (b.h - w) / 2;
    int r = w / 2;
    ui_shadow(d, &clip, x, y, w, w, r, 0, C6(4), C6(20), color_scale(rgbp(0, 0, 0, 20), op));
    if (g_patch[which].px)
    {
        Rect pr = g_patch_rect[which];
        blit_scaled_masked(d, q6(pr.x), q6(pr.y) + dy, q6(pr.w), q6(pr.h), x, y, w, w, r, r, g_patch[which], surface_bounds(g_patch[which]), (int)op, &clip);
    }
    ui_fill(d, &clip, x, y, w, w, r, color_scale(rgbp(255, 255, 255, press ? 35 : 20), op));
    ui_border(d, &clip, x, y, w, w, r, C6(1), color_scale(rgbp(255, 255, 255, 30), op));
    int cx = b.x + b.w / 2, cy = b.y + dy + b.h / 2;
    ui_icon_center(d, &clip, which == 0 ? I_LOCK_FLASH : I_LOCK_CAMERA, cx, cy, color_scale(rgb(255, 255, 255), op));
}

void draw_lock(Surface& d, const Rect& clip, const Scene& sc)
{
    if (!sc.lock_on || !g_ready) return;
    int dy = sc.lock_ty;
    uint32_t op = (uint32_t)clampi(sc.lock_op, 0, 255);
    if (op == 0) return;
    int ty = q6_round(dy);
    blit_surface(d, 0, ty, g_lockwall, surface_bounds(g_lockwall), (int)op, &clip);

    draw_status_row(d, clip, C6(10) + dy, C6(18), (int)op);

    /* time and date: the block is centred in the screen and moved up by 30vh (324px) */
    int lh_time = C6(90);
    ui_text_center(d, &clip, F700_90, FF_ROBOTO, 0, C6(720), c6t(1555) + dy, lh_time, g_info.time, color_scale(rgb(255, 255, 255), op), c6t(20));
    int lh_date = ui_line_height(F400_18, FF_ROBOTO);
    int date_top = c6t(2555) + dy;
    int tw = ui_text_width(F400_18, g_info.date, 0);
    int date_x = C6(360) - tw / 2;
    if (!ui_eq(g_dshadow_text, g_info.date)) build_date_shadow();
    uint32_t dop = (op * 230u + 127u) / 255u;                   /* opacity .9 */
    if (g_dshadow.px)
    {
        int sx = q6_round(date_x - q6(PAD_PX));
        int sy = q6_round(date_top - q6(PAD_PX) + C6(2));
        blit_surface(d, sx, sy, g_dshadow, surface_bounds(g_dshadow), (int)((dop * 128u + 127u) / 255u), &clip);
    }
    ui_text(d, &clip, F400_18, FF_ROBOTO, date_x, date_top, lh_date, g_info.date, color_scale(rgb(255, 255, 255), dop), 0);

    draw_button(d, clip, 0, dy, sc.lock_press == 1, op);
    draw_button(d, clip, 1, dy, sc.lock_press == 2, op);
}

}   // namespace gui
