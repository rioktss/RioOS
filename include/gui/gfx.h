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

#ifndef RIOOS_GUI_GFX_H
#define RIOOS_GUI_GFX_H

#include "types.h"

/*
 * Native GUI graphics foundation (software renderer, 2D only).
 *
 * Coordinate systems (kept strictly apart):
 *   logical   720 x 1080, the design size of the RioOS V3 reference page (css px)
 *   viewport  physical pixels of the phone viewport, 512 x 768 (= logical * 32/45), origin at the viewport corner
 *   physical  the framebuffer (1024x768 XRGB8888); the viewport is centred (letterbox bars left/right)
 * Sub-pixel positions are fixed point "Q6" (value * 64) so shapes and text keep their fractional placement.
 *
 * No floating point is used anywhere (the kernel is built with -mgeneral-regs-only).
 */

namespace gui {

typedef short gint16;       /* types.h has no int16_t */

#define GUI_VIEW_W 512
#define GUI_VIEW_H 768
#define GUI_L6(v) ((int)(((long long)(v) * 2048 + 22) / 45))       /* logical px -> Q6 viewport px   */
#define GUI_LPX(v) ((int)(((long long)(v) * 32 + 22) / 45))        /* logical px -> whole viewport px */
#define GUI_P2L(v) ((int)(((long long)(v) * 45 + 16) / 32))        /* viewport px -> logical px      */

static inline int q6(int px) { return px * 64; }
static inline int q6_floor(int v) { return v >> 6; }
static inline int q6_ceil(int v) { return (v + 63) >> 6; }
static inline int q6_round(int v) { return (v + 32) >> 6; }

static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline int mini(int a, int b) { return a < b ? a : b; }
static inline int maxi(int a, int b) { return a > b ? a : b; }
static inline int absi(int a) { return a < 0 ? -a : a; }

/* ---- rectangles (whole pixels) ---------------------------------------------------------------------------------- */
struct Rect
{
    int x, y, w, h;
};

static inline Rect rect_make(int x, int y, int w, int h) { Rect r = {x, y, w, h}; return r; }
static inline int rect_empty(const Rect& r) { return r.w <= 0 || r.h <= 0; }
static inline int rect_right(const Rect& r) { return r.x + r.w; }
static inline int rect_bottom(const Rect& r) { return r.y + r.h; }
Rect rect_intersect(const Rect& a, const Rect& b);
Rect rect_union(const Rect& a, const Rect& b);                      /* empty rectangles are ignored */
int rect_contains(const Rect& r, int x, int y);
int rect_equal(const Rect& a, const Rect& b);

/* ---- colours: premultiplied ARGB8888 --------------------------------------------------------------------------- */
typedef uint32_t Color;

static inline Color color_premul(unsigned r, unsigned g, unsigned b, unsigned a)
{
    if (a >= 255) return 0xFF000000u | (r << 16) | (g << 8) | b;
    return (a << 24) | (((r * a + 127) / 255) << 16) | (((g * a + 127) / 255) << 8) | ((b * a + 127) / 255);
}
static inline Color rgb(unsigned r, unsigned g, unsigned b) { return 0xFF000000u | (r << 16) | (g << 8) | b; }
static inline Color rgba(unsigned r, unsigned g, unsigned b, unsigned a255) { return color_premul(r, g, b, a255); }
/* alpha given in percent (CSS rgba(.., .15) -> 15) */
static inline Color rgbp(unsigned r, unsigned g, unsigned b, unsigned pct) { return color_premul(r, g, b, (pct * 255 + 50) / 100); }
static inline unsigned color_a(Color c) { return c >> 24; }

/* source-over of a premultiplied source onto a premultiplied destination */
static inline uint32_t blend_over(uint32_t dst, uint32_t src)
{
    uint32_t a = src >> 24;
    if (a == 255) return src;
    if (a == 0) return dst;
    uint32_t ia = 255 - a;
    uint32_t rb = (dst & 0x00FF00FFu) * ia + 0x00800080u;
    rb = ((rb + ((rb >> 8) & 0x00FF00FFu)) >> 8) & 0x00FF00FFu;
    uint32_t ag = ((dst >> 8) & 0x00FF00FFu) * ia + 0x00800080u;
    ag = (ag + ((ag >> 8) & 0x00FF00FFu)) & 0xFF00FF00u;
    return (rb | ag) + src;
}

/* multiply every channel (alpha included) of a premultiplied colour by m / 255 */
static inline uint32_t color_scale(uint32_t c, uint32_t m)
{
    if (m >= 255) return c;
    if (m == 0) return 0;
    uint32_t rb = (c & 0x00FF00FFu) * m + 0x00800080u;
    rb = ((rb + ((rb >> 8) & 0x00FF00FFu)) >> 8) & 0x00FF00FFu;
    uint32_t ag = ((c >> 8) & 0x00FF00FFu) * m + 0x00800080u;
    ag = (ag + ((ag >> 8) & 0x00FF00FFu)) & 0xFF00FF00u;
    return rb | ag;
}

/* linear mix of two premultiplied colours, t = 0..256 (0 = a, 256 = b) */
uint32_t color_mix(uint32_t a, uint32_t b, int t256);

/* ---- surfaces --------------------------------------------------------------------------------------------------- */
struct Surface
{
    uint32_t* px;       /* premultiplied ARGB8888 */
    int w, h;
    int stride;         /* pixels per row */
    int opaque;         /* 1 when every pixel is known to have alpha 255 (set by the owner) */
};

Surface surface_make(uint32_t* px, int w, int h, int stride);
Rect surface_bounds(const Surface& s);
void surface_clear(Surface& s, Color c);                            /* whole surface, no blending */
/* plain copy of the part `sr` of src to (dx, dy), clipped to both surfaces */
void surface_copy_rect(Surface& dst, int dx, int dy, const Surface& src, const Rect& sr);
/* heap surface (zero filled); px == 0 on failure or when w/h are out of range */
Surface surface_alloc(int w, int h);
void surface_free(Surface* s);
/* gaussian-like blur (three box passes) of the rectangle r, sigma in Q6 pixels; alpha is blurred too */
void surface_blur(Surface& s, const Rect& r, int sigma_q6);
/* same, computed on a copy reduced by `shift` bits per axis: much cheaper, a little softer */
void surface_blur_lowres(Surface& s, const Rect& r, int sigma_q6, int shift);

/* ---- integer math helpers --------------------------------------------------------------------------------------- */
uint32_t isqrt64(uint64_t v);
/* angle of (x, y) in 1/65536 turns, counter-clockwise from +x with y up, result 0..65535 */
int atan2_turns(int y, int x);
/* angle of the vector (dx, dy) on screen (y down), clockwise from 12 o'clock, 0..65535 */
int angle_from_top(int dx, int dy);
/* sine/cosine of an angle in 1/65536 turns, result Q16 (-65536..65536) */
int sin_q16(int turns);
int cos_q16(int turns);
/* CSS cubic-bezier(x1, y1, x2, y2) (all Q16) evaluated at progress p (Q16) -> eased value (Q16, may overshoot) */
int cubic_bezier(int x1, int y1, int x2, int y2, int p);
/* normal CDF Phi(d / sigma) as 0..256 (d and sigma in the same unit) */
int gauss_cdf256(int d, int sigma);

/* ---- rounded rectangles ----------------------------------------------------------------------------------------- */
struct RRect
{
    int x, y, w, h;     /* Q6 */
    int rx, ry;         /* Q6 corner radii, already clamped to half the size */
};
RRect rrect_make(int x, int y, int w, int h, int rx, int ry);
/* anti-aliased coverage 0..64 of pixel (px, py) */
int rrect_coverage(const RRect& r, int px, int py);

/* Paint: one premultiplied colour, or a vertical two-stop gradient (stops given premultiplied) between y0 and y1 (Q6) */
struct Paint
{
    Color top, bottom;
    int y0, y1;
};
static inline Paint paint_solid(Color c) { Paint p = {c, c, 0, 64}; return p; }
static inline Paint paint_vgrad(Color top, Color bottom, int y0_q6, int y1_q6) { Paint p = {top, bottom, y0_q6, y1_q6}; return p; }
Color paint_at(const Paint& p, int y_q6);

/* ---- drawing (every function clips to the surface and to `clip` when it is not null) ---------------------------- */
void fill_rect(Surface& s, const Rect& r, Color c, const Rect* clip);                    /* blends when c is translucent */
void fill_rect_paint(Surface& s, const Rect& r, const Paint& p, const Rect* clip);
/* rounded rectangle (x, y, w, h, radii all Q6); rx/ry are clamped to half the size */
void fill_rrect(Surface& s, int x, int y, int w, int h, int rx, int ry, const Paint& p, const Rect* clip);
/* border drawn inside the border box, `bw` Q6 thick (CSS border), uniform colour */
void stroke_rrect(Surface& s, int x, int y, int w, int h, int rx, int ry, int bw, Color c, const Rect* clip);
void fill_circle(Surface& s, int cx, int cy, int r, Color c, const Rect* clip);
/* ring sector between radii r_in and r_out (Q6) around (cx, cy); angles in 1/65536 turns clockwise from 12 o'clock,
   from a0 going clockwise to a1 (a1 may exceed 65536; a span of 65536 or more is a full ring) */
void fill_arc(Surface& s, int cx, int cy, int r_in, int r_out, int a0, int a1, Color c, const Rect* clip);
/* line of the given width (Q6) with round caps from (x0, y0) to (x1, y1) (Q6; the cap centres) */
void fill_capsule(Surface& s, int x0, int y0, int x1, int y1, int width, Color c, const Rect* clip);
/* gaussian blurred box shadow of a rounded rectangle moved by (dx, dy); sigma Q6; the box itself is not drawn */
void shadow_rrect(Surface& s, int x, int y, int w, int h, int rx, int ry, int dx, int dy, int sigma, Color c, const Rect* clip);
/* same, but only outside the box itself (the css box-shadow: nothing is painted under a translucent element) */
void shadow_rrect_outside(Surface& s, int x, int y, int w, int h, int rx, int ry, int dx, int dy, int sigma, Color c, const Rect* clip);
/* A shadow that does not change from frame to frame is kept as a small premultiplied sprite and blitted (the gaussian is the most
   expensive thing the home screen draws). The first draw with a new set of arguments is direct, the second builds the sprite, the
   following ones blit it: an animation (the arguments change every frame) never pays for a sprite. The result is pixel for pixel
   what shadow_rrect_outside draws. When there is no memory for the sprite the shadow is drawn directly. */
struct ShadowSprite
{
    Surface s;
    int ox, oy;                 /* where the sprite goes in the destination (pixels) */
    int key[12], pend[12];      /* what the sprite was built for / what the last direct draw was called with */
    int valid, pend_valid, registered;
};
void shadow_rrect_outside_cached(ShadowSprite& sp, Surface& s, int x, int y, int w, int h, int rx, int ry, int dx, int dy, int sigma, Color c,
                                 const Rect* clip);
void shadow_sprites_free();     /* every sprite (the compositor shutting down) */
unsigned shadow_sprite_hits();  /* blits of a finished sprite (tests) */
/* alpha mask (A8) tinted with colour c, top-left at integer pixel (x, y) */
void blit_mask(Surface& s, int x, int y, const uint8_t* a8, int w, int h, int stride, Color c, const Rect* clip);
/* surface -> surface with source-over, whole pixels, opacity 0..255 */
void blit_surface(Surface& dst, int dx, int dy, const Surface& src, const Rect& sr, int opacity, const Rect* clip);
/* scaled copy of `sr` into the destination rectangle (Q6), bilinear, with alpha; used for icons / previews */
void blit_scaled(Surface& dst, int dx, int dy, int dw, int dh, const Surface& src, const Rect& sr, int opacity, const Rect* clip);
/* same, clipped to a rounded rectangle (the destination box with radii rx, ry; all Q6) */
void blit_scaled_rrect(Surface& dst, int dx, int dy, int dw, int dh, int rx, int ry, const Surface& src, const Rect& sr, int opacity, const Rect* clip);
/* mapping box (dx, dy, dw, dh) receives `sr`; only the part inside the rounded rectangle (mx, my, mw, mh, rx, ry) is drawn */
void blit_scaled_masked(Surface& dst, int dx, int dy, int dw, int dh, int mx, int my, int mw, int mh, int rx, int ry, const Surface& src,
                        const Rect& sr, int opacity, const Rect* clip);
/* grow / shrink a rectangle on every side */
static inline Rect adjust_rect(Rect r, int d) { r.x -= d; r.y -= d; r.w += 2 * d; r.h += 2 * d; return r; }

}   /* namespace gui */

#endif
