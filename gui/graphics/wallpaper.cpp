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
 * Wallpapers. Number 0 is the picture of the RioOS V3 package (the asset blob); 1..5 are drawn here with integer maths (gradients,
 * hills, waves, a moon, aurora bands), so they cost nothing in the asset blob. The wallpaper in use is a 512 x 768 surface that is
 * made when it is chosen; the previews of the Settings page are small copies drawn from the same formulas at a lower resolution.
 */

namespace gui {

namespace
{
const char* const k_name[WALL_COUNT] = {"Bawaan", "Fajar", "Laut", "Hutan", "Senja", "Aurora"};

Surface s_cur;                       /* procedural wallpaper in use (px == 0 for the picture of the blob) */
int s_idx;
Surface s_thumb[WALL_COUNT];         /* 80 x 120 previews (index 0 is the blob picture scaled down) */
int s_thumb_lit[WALL_COUNT];         /* theme the preview was prepared for (-1: not yet) */
const int TW = 80, TH = 120;

struct C3 { int r, g, b; };

C3 mix3(C3 a, C3 b, int t256)
{
    C3 c = {a.r + (b.r - a.r) * t256 / 256, a.g + (b.g - a.g) * t256 / 256, a.b + (b.b - a.b) * t256 / 256};
    return c;
}

/* three stop vertical gradient, t 0..256 */
C3 grad3(C3 a, C3 b, C3 c, int t, int mid)
{
    if (t <= mid) return mix3(a, b, mid > 0 ? t * 256 / mid : 256);
    return mix3(b, c, (t - mid) * 256 / (256 - mid));
}

C3 add3(C3 base, C3 col, int a256)
{
    C3 c = {base.r + (col.r - base.r) * a256 / 256, base.g + (col.g - base.g) * a256 / 256, base.b + (col.b - base.b) * a256 / 256};
    return c;
}

uint32_t pack(C3 c, int x, int y)
{
    int n = ((x * 7 + y * 13 + ((x * y) >> 3)) & 3) - 1;           /* tiny ordered noise against banding */
    return rgb((unsigned)clampi(c.r + n, 0, 255), (unsigned)clampi(c.g + n, 0, 255), (unsigned)clampi(c.b + n, 0, 255));
}

/* sin of x in 1/1024 turns, result -256..256 */
int s256(int turns1024) { return (int)(((long long)sin_q16((turns1024 & 1023) * 64)) >> 8); }

/* one pixel of wallpaper idx (1..5); x, y in a 512 x 768 design space */
uint32_t shade(int idx, int x, int y)
{
    int t = y * 256 / 768;                                           /* 0..255 */
    switch (idx)
    {
    case 1:                                                          /* Fajar */
    {
        C3 c = grad3({22, 18, 58}, {150, 58, 108}, {255, 176, 92}, t, 150);
        int dx = x - 256, dy = y - 600;
        int d2 = (dx * dx + dy * dy) >> 6;                           /* 0 at the sun, 1024 at 256 px */
        if (d2 < 1024)
        {
            int a = (1024 - d2) * (1024 - d2) / 4096;                /* 0..256 */
            c = add3(c, {255, 226, 160}, clampi(a, 0, 230));
        }
        return pack(c, x, y);
    }
    case 2:                                                          /* Laut */
    {
        C3 c = grad3({6, 26, 58}, {12, 78, 112}, {26, 140, 150}, t, 120);
        int w = s256(x * 2 + s256(y * 3 + x) / 2 + y * 2) + s256(y * 5 - x);
        c = add3(c, {160, 230, 235}, clampi(w / 12, 0, 40) + 0);
        return pack(c, x, y);
    }
    case 3:                                                          /* Hutan */
    {
        C3 c = grad3({16, 36, 46}, {52, 104, 96}, {120, 160, 120}, t, 140);
        int h1 = 470 + s256(x * 2 + 100) / 4 + s256(x * 5) / 12;
        int h2 = 560 + s256(x * 3 + 400) / 3 + s256(x * 7 + 90) / 14;
        int h3 = 650 + s256(x * 2 + 700) / 3 + s256(x * 9) / 16;
        if (y >= h1) c = mix3({40, 86, 70}, {30, 66, 56}, clampi((y - h1) * 256 / 200, 0, 256));
        if (y >= h2) c = mix3({24, 58, 48}, {18, 44, 38}, clampi((y - h2) * 256 / 200, 0, 256));
        if (y >= h3) c = mix3({12, 34, 30}, {8, 24, 22}, clampi((y - h3) * 256 / 120, 0, 256));
        return pack(c, x, y);
    }
    case 4:                                                          /* Senja */
    {
        C3 c = grad3({52, 18, 92}, {196, 62, 112}, {250, 148, 92}, t, 140);
        int dx = x - 340, dy = y - 250;
        int d2 = dx * dx + dy * dy;
        if (d2 < 72 * 72)
            c = {255, 236, 204};
        else if (d2 < 190 * 190)
        {
            int a = (190 * 190 - d2) * 256 / (190 * 190 - 72 * 72);
            c = add3(c, {255, 214, 190}, a * a / 256 / 3);
        }
        return pack(c, x, y);
    }
    default:                                                         /* Aurora */
    {
        C3 c = grad3({4, 8, 22}, {8, 22, 42}, {10, 34, 52}, t, 160);
        int v1 = s256(x + s256(y * 2 + 300) / 3 + y / 3);
        int v2 = s256(x * 2 - y + s256(y * 3) / 4 + 200);
        int fade = 256 - clampi(absi(y - 330) * 256 / 330, 0, 256);
        int a1 = v1 > 120 ? (v1 - 120) * 256 / 136 : 0;
        int a2 = v2 > 140 ? (v2 - 140) * 256 / 116 : 0;
        c = add3(c, {70, 235, 165}, a1 * a1 / 256 * fade / 256 * 3 / 5);
        c = add3(c, {150, 96, 240}, a2 * a2 / 256 * fade / 256 / 2);
        return pack(c, x, y);
    }
    }
}

void render(int idx, Surface& s)
{
    for (int y = 0; y < s.h; ++y)
    {
        uint32_t* row = s.px + (long long)y * s.stride;
        int dy = y * 768 / s.h;
        for (int x = 0; x < s.w; ++x) row[x] = shade(idx, x * 512 / s.w, dy);
    }
    s.opaque = 1;
}
}   // namespace

const char* wallpaper_name(int idx) { return idx >= 0 && idx < WALL_COUNT ? k_name[idx] : "?"; }

const Surface* wallpaper_surface()
{
    if (s_idx == 0 || !s_cur.px) return asset_image(IMG_WALLPAPER);
    return &s_cur;
}

int wallpaper_select(int idx)
{
    if (idx < 0 || idx >= WALL_COUNT) return -1;
    if (idx == 0)
    {
        surface_free(&s_cur);
        s_idx = 0;
        return 0;
    }
    if (idx == s_idx && s_cur.px) return 0;
    Surface n = surface_alloc(GUI_VIEW_W, GUI_VIEW_H);
    if (!n.px) return -2;                                            /* out of memory: the previous wallpaper stays */
    render(idx, n);
    surface_free(&s_cur);
    s_cur = n;
    s_idx = idx;
    return 0;
}

/* The previews are painted like every other part of a window - in "dark world" colours that the light theme converts. A picture must
   not be converted, so in the light theme the preview is prepared with the inverse conversion and shows its true colours. The
   prepared copy is rebuilt whenever the theme changes (80 x 120 pixels, cheap). */
static void thumb_build(int idx)
{
    Surface& t = s_thumb[idx];
    if (!t.px)
    {
        t = surface_alloc(TW, TH);
        if (!t.px) return;
        s_thumb_lit[idx] = -1;
    }
    int light = comp_light();
    if (s_thumb_lit[idx] == light) return;
    if (idx == 0)
    {
        const Surface* a = asset_image(IMG_WALLPAPER);
        if (!a || !a->px) return;
        Rect all = surface_bounds(t);
        blit_scaled(t, 0, 0, TW * 64, TH * 64, *a, surface_bounds(*a), 255, &all);
        t.opaque = 1;
    }
    else
        render(idx, t);
    if (light)
        for (int y = 0; y < t.h; ++y)
        {
            uint32_t* row = t.px + (long long)y * t.stride;
            for (int x = 0; x < t.w; ++x) row[x] = comp_light_inverse_px(row[x]);
        }
    s_thumb_lit[idx] = light;
}

void wallpaper_draw_thumb(Surface& s, const Rect* clip, int idx, int x, int y, int w, int h, int r)
{
    if (idx < 0 || idx >= WALL_COUNT) return;
    thumb_build(idx);
    const Surface* src = s_thumb[idx].px ? &s_thumb[idx] : 0;
    if (src)
        blit_scaled_rrect(s, x, y, w, h, r, r, *src, surface_bounds(*src), 255, clip);
    else
        ui_fill(s, clip, x, y, w, h, r, rgb(30, 32, 35));
}

void wallpaper_free()
{
    surface_free(&s_cur);
    for (int i = 0; i < WALL_COUNT; ++i)
    {
        surface_free(&s_thumb[i]);
        s_thumb_lit[i] = -1;
    }
    s_idx = 0;
}

}   // namespace gui
