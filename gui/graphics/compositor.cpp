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
 * Compositor. The scene (gui/internal.h, Scene) is painted bottom to top into a 512 x 768 back buffer, one dirty rectangle at a
 * time, and only the changed rows are copied into the frame buffer, which gets one plat_present() call per frame for the rectangle it
 * touched. Nothing is repainted when nothing changed.
 *
 * Layers: wallpaper, home (status bar, icons, dock; bloom / absorb through the scratch layer, blurred snapshots while an app
 * is opening or closing), application window, control centre, lock screen, navigation bar, loading overlay.
 *
 * The 512 x 768 viewport is the 720 x 1080 page scaled by 32/45. It is centred in the physical frame buffer (1024 x 768:
 * letterbox bars left and right). Frame buffers of another size get the viewport scaled to fit (aspect ratio kept).
 */

namespace gui {

namespace
{
Surface g_back, g_win, g_tmp;
Surface g_win_light;               /* g_win converted to light colours (made when the light theme is switched on) */
int g_light;                       /* application windows are shown through g_win_light */
int g_bright = 100;                /* 0..100, the Settings slider */
int g_dim256 = 256;                /* the dimming it stands for: 256 = full brightness */
int g_recopy;                      /* the brightness changed: copy the whole back buffer again (nothing is composed) */
unsigned g_light_pixels;
Surface g_snap_status, g_snap_body;
int g_snap_valid;
Rect g_dirty[8];
int g_ndirty;
Scene g_prev;
int g_have_prev;
int g_full_pending;

uint32_t* g_fb;
int g_fbw, g_fbh, g_fbstride;
int g_ox, g_oy;                    /* viewport origin in the frame buffer */
int g_scale;                       /* viewport -> physical, Q16 (65536 = 1:1) */
int g_dw, g_dh;                    /* size of the viewport in the frame buffer */
int g_ready;
int g_tmp_valid;

Rect g_last;
unsigned g_presents;
unsigned long long g_pixels;

bool scene_equal(const void* a, const void* b, unsigned n)
{
    const unsigned char* p = (const unsigned char*)a;
    const unsigned char* q = (const unsigned char*)b;
    for (unsigned i = 0; i < n; ++i)
        if (p[i] != q[i]) return false;
    return true;
}

Rect app_rect(const Scene& sc)
{
    if (!sc.app_on) return rect_make(0, 0, 0, 0);
    int w = (int)(((long long)q6(GUI_VIEW_W) * sc.app.sx) >> 16);
    int h = (int)(((long long)q6(GUI_VIEW_H) * sc.app.sy) >> 16);
    int x0 = q6_floor(sc.app.tx) - 1, y0 = q6_floor(sc.app.ty) - 1;
    int x1 = q6_ceil(sc.app.tx + w) + 1, y1 = q6_ceil(sc.app.ty + h) + 1;
    return rect_make(x0, y0, x1 - x0, y1 - y0);
}

Rect lock_rect(const Scene& sc)
{
    if (!sc.lock_on) return rect_make(0, 0, 0, 0);
    int ty = q6_round(sc.lock_ty);
    return rect_make(0, ty - 1, GUI_VIEW_W, GUI_VIEW_H + 2);
}

int app_is_identity(const Scene& sc)
{
    const AppVis& v = sc.app;
    return sc.app_on && v.tx == 0 && v.ty == 0 && v.sx == Q16_ONE && v.sy == Q16_ONE && v.op >= Q16_ONE && v.rad == 0;
}

void draw_app(Surface& d, const Rect& clip, const Scene& sc)
{
    if (!sc.app_on) return;
    const AppVis& v = sc.app;
    int op = (int)(((long long)clampi(v.op, 0, Q16_ONE) * 255 + 32768) >> 16);
    if (op <= 0) return;
    const Surface& win = (g_light && g_win_light.px) ? g_win_light : g_win;
    if (app_is_identity(sc))
    {
        blit_surface(d, 0, -sc.osk_pan, win, surface_bounds(win), 255, &clip);          /* panned up while the keyboard is up */
        return;
    }
    int w = (int)(((long long)q6(GUI_VIEW_W) * v.sx) >> 16);
    int h = (int)(((long long)q6(GUI_VIEW_H) * v.sy) >> 16);
    if (w < 8 || h < 8) return;
    int rx = (int)(((long long)v.rad * v.sx) >> 16), ry = (int)(((long long)v.rad * v.sy) >> 16);
    blit_scaled_rrect(d, v.tx, v.ty, w, h, rx, ry, win, surface_bounds(win), op, &clip);
}

void render_home(Surface& d, const Rect& clip, const Scene& sc, int status, int body)
{
    if (status) draw_home_status(d, clip);
    if (body)
    {
        draw_home_grid(d, clip, sc);
        draw_dock(d, clip, sc);
    }
}

void draw_home(Surface& d, const Rect& clip, const Scene& sc)
{
    if (!sc.home_on || sc.home_op <= 0) return;
    if (sc.home_blur && g_snap_valid)
    {
        int op = sc.home_op;
        int w = (int)(((long long)q6(GUI_VIEW_W) * sc.home_scale) >> 16);
        int h = (int)(((long long)q6(GUI_VIEW_H) * sc.home_scale) >> 16);
        int x = q6(GUI_VIEW_W) / 2 - w / 2, y = q6(GUI_VIEW_H) / 2 - h / 2;
        blit_scaled(d, x, y, w, h, g_snap_status, surface_bounds(g_snap_status), op, &clip);
        int bop = sc.grid_op * op / 255;
        if (bop > 0) blit_scaled(d, x, y, w, h, g_snap_body, surface_bounds(g_snap_body), bop, &clip);
        return;
    }
    if (sc.home_scale == Q16_ONE && sc.home_op >= 255)
    {
        render_home(d, clip, sc, 1, 1);
        return;
    }
    /* bloom / absorb: the home screen is rendered to the scratch layer and scaled about the centre of the screen */
    if (!g_tmp.px) return;
    if (!g_tmp_valid)
    {
        surface_clear(g_tmp, 0);
        Rect all = surface_bounds(g_tmp);
        render_home(g_tmp, all, sc, 1, 1);
        g_tmp_valid = 1;
    }
    int w = (int)(((long long)q6(GUI_VIEW_W) * sc.home_scale) >> 16);
    int h = (int)(((long long)q6(GUI_VIEW_H) * sc.home_scale) >> 16);
    int x = q6(GUI_VIEW_W) / 2 - w / 2, y = q6(GUI_VIEW_H) / 2 - h / 2;
    if (sc.home_scale == Q16_ONE)
        blit_surface(d, 0, 0, g_tmp, surface_bounds(g_tmp), sc.home_op, &clip);
    else
        blit_scaled(d, x, y, w, h, g_tmp, surface_bounds(g_tmp), sc.home_op, &clip);
}

void compose(const Rect& r)
{
    Surface& d = g_back;
    const Scene& sc = g_scene;
    if (sc.loading && sc.loading_op >= 255)
    {
        draw_loading(d, r, sc);
        draw_ringer(d, r, sc);
        return;
    }
    int lock_covers = sc.lock_on && sc.lock_ty == 0 && sc.lock_op >= 255;
    int app_covers = app_is_identity(sc) && sc.home_on;
    if (!lock_covers)
    {
        if (!app_covers)
        {
            const Surface* wall = wallpaper_surface();
            if (wall)
                blit_surface(d, 0, 0, *wall, surface_bounds(*wall), 255, &r);
            else
                fill_rect(d, r, rgb(0, 0, 0), 0);
            draw_home(d, r, sc);
        }
        draw_app(d, r, sc);
        draw_osk(d, r, sc);
        draw_control_center(d, r, sc);
        if (sc.cc_p > 0) g_tmp_valid = 0;
    }
    draw_lock(d, r, sc);
    draw_navbar(d, r, sc);
    if (sc.loading) draw_loading(d, r, sc);
    draw_ringer(d, r, sc);
}

void add_dirty(const Rect& r0)
{
    Rect r = rect_intersect(r0, VIEW_RECT);
    if (rect_empty(r)) return;
    for (;;)
    {
        int merged = 0;
        for (int i = 0; i < g_ndirty; ++i)
        {
            const Rect& o = g_dirty[i];
            if (r.x <= o.x + o.w && o.x <= r.x + r.w && r.y <= o.y + o.h && o.y <= r.y + r.h)
            {
                r = rect_union(r, o);
                g_dirty[i] = g_dirty[--g_ndirty];
                merged = 1;
                break;
            }
        }
        if (!merged) break;
    }
    if (g_ndirty == 8)
    {
        for (int i = 0; i < g_ndirty; ++i) r = rect_union(r, g_dirty[i]);
        g_ndirty = 0;
    }
    g_dirty[g_ndirty++] = r;
}

/* software brightness: every channel times d / 256 (d = 256 leaves the pixel alone) */
inline uint32_t dim_px(uint32_t p, uint32_t d)
{
    uint32_t rb = ((p & 0x00FF00FFu) * d >> 8) & 0x00FF00FFu;
    uint32_t g = ((p & 0x0000FF00u) * d >> 8) & 0x0000FF00u;
    return 0xFF000000u | rb | g;
}

/* copy the viewport rectangle r of the back buffer into the frame buffer; returns the physical rectangle that changed */
void copy_to_fb(const Rect& r, int* px0, int* py0, int* px1, int* py1)
{
    const uint32_t dim = (uint32_t)g_dim256;
    if (g_scale == Q16_ONE)
    {
        int y0 = g_oy + r.y, y1 = y0 + r.h;
        for (int y = r.y; y < r.y + r.h; ++y)
        {
            const uint32_t* s = g_back.px + (long long)y * g_back.stride + r.x;
            uint32_t* t = g_fb + (long long)(g_oy + y) * g_fbstride + g_ox + r.x;
            if (dim >= 256)
                for (int x = 0; x < r.w; ++x) t[x] = s[x] | 0xFF000000u;
            else
                for (int x = 0; x < r.w; ++x) t[x] = dim_px(s[x], dim);
        }
        *px0 = g_ox + r.x;
        *px1 = g_ox + r.x + r.w;
        *py0 = y0;
        *py1 = y1;
        return;
    }
    /* scaled: nearest neighbour */
    int x0 = (int)(((long long)r.x * g_scale) >> 16) - 1, x1 = (int)((((long long)(r.x + r.w) * g_scale) + 65535) >> 16) + 1;
    int y0 = (int)(((long long)r.y * g_scale) >> 16) - 1, y1 = (int)((((long long)(r.y + r.h) * g_scale) + 65535) >> 16) + 1;
    x0 = clampi(x0, 0, g_dw);
    x1 = clampi(x1, 0, g_dw);
    y0 = clampi(y0, 0, g_dh);
    y1 = clampi(y1, 0, g_dh);
    for (int y = y0; y < y1; ++y)
    {
        int sy = clampi((int)(((long long)(2 * y + 1) * 65536) / (2LL * g_scale)), 0, GUI_VIEW_H - 1);
        const uint32_t* s = g_back.px + (long long)sy * g_back.stride;
        uint32_t* t = g_fb + (long long)(g_oy + y) * g_fbstride + g_ox;
        for (int x = x0; x < x1; ++x)
        {
            int sx = clampi((int)(((long long)(2 * x + 1) * 65536) / (2LL * g_scale)), 0, GUI_VIEW_W - 1);
            t[x] = dim >= 256 ? (s[sx] | 0xFF000000u) : dim_px(s[sx], dim);
        }
    }
    *px0 = g_ox + x0;
    *px1 = g_ox + x1;
    *py0 = g_oy + y0;
    *py1 = g_oy + y1;
}

void clear_fb()
{
    for (int y = 0; y < g_fbh; ++y)
    {
        uint32_t* t = g_fb + (long long)y * g_fbstride;
        for (int x = 0; x < g_fbw; ++x) t[x] = 0xFF000000u;
    }
}
}   // namespace

int comp_init()
{
    comp_shutdown();
    if (!plat_fb(&g_fb, &g_fbw, &g_fbh, &g_fbstride) || !g_fb || g_fbw < 64 || g_fbh < 64 || g_fbw > 8192 || g_fbstride < g_fbw) return -1;
    /* viewport -> physical scale: 1:1 whenever the frame buffer holds it, otherwise fit with the aspect ratio kept */
    if (g_fbw >= GUI_VIEW_W && g_fbh >= GUI_VIEW_H)
        g_scale = Q16_ONE;
    else
    {
        long long sw = ((long long)g_fbw << 16) / GUI_VIEW_W, sh = ((long long)g_fbh << 16) / GUI_VIEW_H;
        g_scale = (int)(sw < sh ? sw : sh);
        if (g_scale < 1024) return -1;
    }
    g_dw = (int)(((long long)GUI_VIEW_W * g_scale) >> 16);
    g_dh = (int)(((long long)GUI_VIEW_H * g_scale) >> 16);
    if (g_dw > g_fbw) g_dw = g_fbw;
    if (g_dh > g_fbh) g_dh = g_fbh;
    g_ox = (g_fbw - g_dw) / 2;
    g_oy = (g_fbh - g_dh) / 2;
    g_back = surface_alloc(GUI_VIEW_W, GUI_VIEW_H);
    g_win = surface_alloc(GUI_VIEW_W, GUI_VIEW_H);
    g_tmp = surface_alloc(GUI_VIEW_W, GUI_VIEW_H);
    if (!g_back.px || !g_win.px || !g_tmp.px)
    {
        comp_shutdown();
        return -1;
    }
    g_back.opaque = 1;
    g_win.opaque = 1;
    g_light = 0;
    g_recopy = 0;
    g_ndirty = 0;
    g_have_prev = 0;
    g_snap_valid = 0;
    g_tmp_valid = 0;
    g_presents = 0;
    g_pixels = 0;
    g_ready = 1;
    g_full_pending = 1;
    return 0;
}

void comp_shutdown()
{
    surface_free(&g_back);
    surface_free(&g_win);
    surface_free(&g_tmp);
    surface_free(&g_win_light);
    g_light = 0;
    comp_home_snapshot_free();
    shadow_sprites_free();
    home_cache_free();
    g_ready = 0;
    g_ndirty = 0;
}

int comp_ready() { return g_ready; }
Surface& comp_win() { return g_win; }
Surface& comp_tmp() { return g_tmp; }
Surface& comp_back() { return g_back; }
int comp_dirty() { return g_ndirty > 0 || g_full_pending; }
const Rect& comp_last_present() { return g_last; }
unsigned comp_present_count() { return g_presents; }
unsigned long long comp_present_pixels() { return g_pixels; }

void comp_invalidate(const Rect& r) { add_dirty(r); }
void comp_invalidate_all() { add_dirty(VIEW_RECT); }
void comp_force_full() { g_full_pending = 1; }

/* ---- theme: the light application windows ----
   The apps paint dark colours into g_win. For the light theme every painted rectangle is also converted into g_win_light with the
   css filter  invert(1) hue-rotate(180deg)  (lightness turns around, hues stay), and that copy is what gets composed. The matrix of
   hue-rotate(180) has rows that sum to one, so the pair is  y = clamp(M * (255 - c)). */
namespace
{
uint32_t light_px(uint32_t p)
{
    int r = 255 - (int)((p >> 16) & 255), g = 255 - (int)((p >> 8) & 255), b = 255 - (int)(p & 255);
    int nr = (-147 * r + 366 * g + 37 * b) >> 8;
    int ng = (109 * r + 110 * g + 37 * b) >> 8;
    int nb = (109 * r + 366 * g - 219 * b) >> 8;
    return 0xFF000000u | ((uint32_t)clampi(nr, 0, 255) << 16) | ((uint32_t)clampi(ng, 0, 255) << 8) | (uint32_t)clampi(nb, 0, 255);
}

void light_convert(const Rect& r0)
{
    if (!g_win_light.px || !g_win.px) return;
    Rect r = rect_intersect(r0, VIEW_RECT);
    if (rect_empty(r)) return;
    uint32_t last_in = 0, last_out = light_px(0);
    for (int y = r.y; y < r.y + r.h; ++y)
    {
        const uint32_t* s = g_win.px + (long long)y * g_win.stride;
        uint32_t* t = g_win_light.px + (long long)y * g_win_light.stride;
        for (int x = r.x; x < r.x + r.w; ++x)
        {
            uint32_t p = s[x] & 0x00FFFFFFu;
            if (p != last_in)
            {
                last_in = p;
                last_out = light_px(p);
            }
            t[x] = last_out;
        }
    }
    g_light_pixels += (unsigned)r.w * (unsigned)r.h;
}
}   // namespace

void comp_set_light(int light)
{
    light = light ? 1 : 0;
    if (light == g_light) return;
    if (light)
    {
        if (!g_ready) return;
        if (!g_win_light.px)
        {
            g_win_light = surface_alloc(GUI_VIEW_W, GUI_VIEW_H);
            if (!g_win_light.px) return;                      /* no memory: the windows stay dark */
            g_win_light.opaque = 1;
        }
        light_convert(VIEW_RECT);
    }
    g_light = light;
    g_tmp_valid = 0;
    add_dirty(VIEW_RECT);
}

/* what must be painted so that the light conversion shows the colour wanted: p = 255 - clamp(M * d)  (hue-rotate(180) is its own
   inverse, so the conversion of p is d again up to the clamping of very saturated colours). Used for pictures (wallpaper previews). */
uint32_t comp_light_inverse_px(uint32_t d)
{
    int r = (int)((d >> 16) & 255), g = (int)((d >> 8) & 255), b = (int)(d & 255);
    int nr = (-147 * r + 366 * g + 37 * b) >> 8;
    int ng = (109 * r + 110 * g + 37 * b) >> 8;
    int nb = (109 * r + 366 * g - 219 * b) >> 8;
    return 0xFF000000u | ((uint32_t)(255 - clampi(nr, 0, 255)) << 16) | ((uint32_t)(255 - clampi(ng, 0, 255)) << 8) |
           (uint32_t)(255 - clampi(nb, 0, 255));
}

int comp_light() { return g_light; }
unsigned comp_light_pixels() { return g_light_pixels; }

void comp_win_painted(const Rect& r)
{
    if (g_light) light_convert(r);
}

/* a window is shown full screen and the theme is light: the navigation pill must be dark to be seen */
int comp_light_window_up() { return g_light && app_is_identity(g_scene); }

void comp_set_brightness(int level)
{
    level = clampi(level, 0, 100);
    g_bright = level;
    int d = 64 + (192 * level + 50) / 100;                       /* 25 % .. 100 % */
    if (d == g_dim256) return;
    g_dim256 = d;
    g_recopy = 1;
}

int comp_brightness() { return g_bright; }

void comp_wallpaper_changed()
{
    if (!g_ready) return;
    lock_prepare();
    g_tmp_valid = 0;
    add_dirty(VIEW_RECT);
}

void comp_view_to_phys(int vx, int vy, int* px, int* py)
{
    *px = g_ox + (int)(((long long)vx * g_scale) >> 16);
    *py = g_oy + (int)(((long long)vy * g_scale) >> 16);
}

/* physical pixel -> viewport pixel (may lie outside 0..511 / 0..767 over the letterbox) */
void comp_phys_to_view(int px, int py, int* vx, int* vy)
{
    long long sc = g_scale ? g_scale : Q16_ONE;
    long long x = (long long)(px - g_ox) * 65536, y = (long long)(py - g_oy) * 65536;
    *vx = (int)(x >= 0 ? x / sc : -((-x + sc - 1) / sc));
    *vy = (int)(y >= 0 ? y / sc : -((-y + sc - 1) / sc));
}

void comp_phys_size(int* w, int* h)
{
    *w = g_fbw;
    *h = g_fbh;
}

void comp_home_snapshot_free()
{
    surface_free(&g_snap_status);
    surface_free(&g_snap_body);
    g_snap_valid = 0;
}

static void downscale4(Surface& dst, const Surface& src)
{
    for (int y = 0; y < dst.h; ++y)
        for (int x = 0; x < dst.w; ++x)
        {
            uint32_t a = 0, r = 0, g = 0, b = 0;
            for (int j = 0; j < 4; ++j)
            {
                const uint32_t* s = src.px + (long long)(y * 4 + j) * src.stride + x * 4;
                for (int i = 0; i < 4; ++i)
                {
                    uint32_t p = s[i];
                    a += p >> 24;
                    r += (p >> 16) & 255;
                    g += (p >> 8) & 255;
                    b += p & 255;
                }
            }
            dst.px[(long long)y * dst.stride + x] = ((a >> 4) << 24) | ((r >> 4) << 16) | ((g >> 4) << 8) | (b >> 4);
        }
}

/* the home screen blurred by 15 css px (css .phone.blur), kept at a quarter of the resolution */
void comp_home_snapshot()
{
    comp_home_snapshot_free();
    if (!g_tmp.px) return;
    g_snap_status = surface_alloc(GUI_VIEW_W / 4, GUI_VIEW_H / 4);
    g_snap_body = surface_alloc(GUI_VIEW_W / 4, GUI_VIEW_H / 4);
    if (!g_snap_status.px || !g_snap_body.px)
    {
        comp_home_snapshot_free();
        return;
    }
    Scene rest;
    scene_reset(&rest);
    Rect all = surface_bounds(g_tmp);
    surface_clear(g_tmp, 0);
    render_home(g_tmp, all, rest, 1, 0);
    downscale4(g_snap_status, g_tmp);
    surface_blur(g_snap_status, surface_bounds(g_snap_status), C6(15) / 4);
    surface_clear(g_tmp, 0);
    render_home(g_tmp, all, rest, 0, 1);
    downscale4(g_snap_body, g_tmp);
    surface_blur(g_snap_body, surface_bounds(g_snap_body), C6(15) / 4);
    g_snap_valid = 1;
    g_tmp_valid = 0;
}

void comp_frame()
{
    if (!g_ready) return;
    const Scene& a = g_prev;
    const Scene& b = g_scene;
    if (!g_have_prev || g_full_pending)
    {
        if (g_full_pending) clear_fb();
        add_dirty(VIEW_RECT);
    }
    else
    {
        int home_changed = !scene_equal(&a.home_on, &b.home_on, (unsigned)((const char*)&b.app_on - (const char*)&b.home_on));
        if (a.loading != b.loading || a.loading_op != b.loading_op || a.logo_scale != b.logo_scale || a.logo_op != b.logo_op)
            add_dirty(VIEW_RECT);
        else if (a.spin != b.spin && b.loading)
            add_dirty(rect_make(q6_floor(C6(360 - 30)), q6_floor(c6t(6135) - C6(30)), q6_ceil(C6(60)) + 2, q6_ceil(C6(60)) + 2));
        if (a.lock_on != b.lock_on || a.lock_ty != b.lock_ty || a.lock_op != b.lock_op || a.lock_press != b.lock_press)
        {
            add_dirty(lock_rect(a));
            add_dirty(lock_rect(b));
            /* what the lock layer uncovers or covers */
            if (a.lock_ty != b.lock_ty || a.lock_on != b.lock_on || a.lock_op != b.lock_op) add_dirty(VIEW_RECT);
        }
        if (home_changed) add_dirty(VIEW_RECT);
        if (a.app_on != b.app_on || !scene_equal(&a.app, &b.app, sizeof(AppVis)))
        {
            add_dirty(app_rect(a));
            add_dirty(app_rect(b));
        }
        if (a.osk_pan != b.osk_pan)
            add_dirty(VIEW_RECT);                       /* the whole window moved */
        else if (a.osk_p != b.osk_p || a.osk_serial != b.osk_serial)
            add_dirty(osk_zone());
        if (a.cc_p != b.cc_p)
        {
            add_dirty(cc_rect(a.cc_p));
            add_dirty(cc_rect(b.cc_p));
        }
        if (a.ring_op != b.ring_op || a.ring_serial != b.ring_serial || a.ring_press != b.ring_press)
            add_dirty(VIEW_RECT);
        else if (a.ring_pulse != b.ring_pulse)
            add_dirty(ringer_pulse_rect());
        if (a.nav_on != b.nav_on || a.nav_op != b.nav_op || a.nav_pill != b.nav_pill || a.nav_active != b.nav_active || a.nav_dim != b.nav_dim) add_dirty(navbar_rect());
    }
    g_prev = g_scene;
    g_have_prev = 1;
    int recopy = g_recopy;
    g_recopy = 0;
    if (!g_ndirty && !g_full_pending && !recopy) return;
    g_tmp_valid = 0;
    int ymin = 1 << 30, ymax = -1, xmin = 1 << 30, xmax = -1;
    Rect todo[8];
    int n = g_ndirty;
    for (int i = 0; i < n; ++i) todo[i] = g_dirty[i];
    g_ndirty = 0;
    for (int i = 0; i < n; ++i)
    {
        compose(todo[i]);
        int x0 = 0, x1 = 0, y0 = 0, y1 = 0;
        if (!recopy)
        {
            copy_to_fb(todo[i], &x0, &y0, &x1, &y1);
            xmin = mini(xmin, x0);
            xmax = maxi(xmax, x1);
            ymin = mini(ymin, y0);
            ymax = maxi(ymax, y1);
        }
        g_pixels += (unsigned long long)todo[i].w * (unsigned long long)todo[i].h;
        g_last = todo[i];
    }
    if (recopy)
    {
        int x0, x1, y0, y1;
        copy_to_fb(VIEW_RECT, &x0, &y0, &x1, &y1);       /* the new dimming for the whole picture; composed rectangles are inside it */
        xmin = mini(xmin, x0);
        xmax = maxi(xmax, x1);
        ymin = mini(ymin, y0);
        ymax = maxi(ymax, y1);
        g_last = VIEW_RECT;
    }
    if (g_full_pending)
    {
        g_full_pending = 0;
        plat_present(0, 0, g_fbw, g_fbh);
    }
    else if (ymax > ymin && xmax > xmin)
        plat_present(xmin, ymin, xmax, ymax);
    ++g_presents;
}

}   // namespace gui
