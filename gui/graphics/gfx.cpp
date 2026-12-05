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

#include "gui/gfx.h"
#include "gui/platform.h"

/*
 * Software renderer primitives: rectangles, anti-aliased rounded rectangles / arcs / capsules, gaussian shadows, blits (whole
 * pixel and scaled), blur. Integer arithmetic only. Every function clips to the destination surface (and the optional clip
 * rectangle) so a bad coordinate can never write outside the surface.
 */

namespace gui {

#include "gfx_tables.inc"

/* ---- rectangles ------------------------------------------------------------------------------------------------- */
/* the edges are computed in 64 bits: a rectangle that reaches far beyond the screen (a huge invalidation, a clip given in
   unclamped units) must not overflow */
static long long mini_ll(long long a, long long b) { return a < b ? a : b; }

static int sat_int(long long v)
{
    if (v > 0x3FFFFFFFLL) return 0x3FFFFFFF;
    if (v < -0x3FFFFFFFLL) return -0x3FFFFFFF;
    return (int)v;
}

Rect rect_intersect(const Rect& a, const Rect& b)
{
    long long x0 = a.x > b.x ? a.x : b.x, y0 = a.y > b.y ? a.y : b.y;
    long long ax1 = (long long)a.x + a.w, bx1 = (long long)b.x + b.w, ay1 = (long long)a.y + a.h, by1 = (long long)b.y + b.h;
    long long x1 = ax1 < bx1 ? ax1 : bx1, y1 = ay1 < by1 ? ay1 : by1;
    if (x1 <= x0 || y1 <= y0) return rect_make(0, 0, 0, 0);
    return rect_make((int)x0, (int)y0, (int)(x1 - x0), (int)(y1 - y0));
}

Rect rect_union(const Rect& a, const Rect& b)
{
    if (rect_empty(a)) return rect_empty(b) ? rect_make(0, 0, 0, 0) : b;
    if (rect_empty(b)) return a;
    long long x0 = a.x < b.x ? a.x : b.x, y0 = a.y < b.y ? a.y : b.y;
    long long ax1 = (long long)a.x + a.w, bx1 = (long long)b.x + b.w, ay1 = (long long)a.y + a.h, by1 = (long long)b.y + b.h;
    long long x1 = ax1 > bx1 ? ax1 : bx1, y1 = ay1 > by1 ? ay1 : by1;
    return rect_make((int)x0, (int)y0, sat_int(x1 - x0), sat_int(y1 - y0));
}

int rect_contains(const Rect& r, int x, int y)
{
    return x >= r.x && y >= r.y && (long long)x < (long long)r.x + r.w && (long long)y < (long long)r.y + r.h;
}

int rect_equal(const Rect& a, const Rect& b)
{
    if (rect_empty(a) && rect_empty(b)) return 1;
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

/* ---- colours ---------------------------------------------------------------------------------------------------- */
uint32_t color_mix(uint32_t a, uint32_t b, int t256)
{
    if (t256 <= 0) return a;
    if (t256 >= 256) return b;
    uint32_t t = (uint32_t)t256, it = 256 - t;
    uint32_t rb = (((a & 0x00FF00FFu) * it + (b & 0x00FF00FFu) * t) >> 8) & 0x00FF00FFu;
    uint32_t ag = ((((a >> 8) & 0x00FF00FFu) * it + ((b >> 8) & 0x00FF00FFu) * t) >> 8) & 0x00FF00FFu;
    return rb | (ag << 8);
}

Color paint_at(const Paint& p, int y_q6)
{
    if (p.top == p.bottom || p.y1 <= p.y0) return p.top;
    long long t = ((long long)(y_q6 - p.y0) * 256) / (p.y1 - p.y0);
    return color_mix(p.top, p.bottom, (int)clampi((int)t, 0, 256));
}

/* ---- surfaces --------------------------------------------------------------------------------------------------- */
Surface surface_make(uint32_t* px, int w, int h, int stride)
{
    Surface s;
    s.px = px;
    s.w = w;
    s.h = h;
    s.stride = stride;
    s.opaque = 0;
    return s;
}

Rect surface_bounds(const Surface& s) { return rect_make(0, 0, s.w, s.h); }

static Rect clip_to(const Surface& s, const Rect& r, const Rect* clip)
{
    if (!s.px || s.w <= 0 || s.h <= 0) return rect_make(0, 0, 0, 0);
    Rect o = rect_intersect(r, rect_make(0, 0, s.w, s.h));
    if (clip) o = rect_intersect(o, *clip);
    return o;
}

void surface_clear(Surface& s, Color c)
{
    if (!s.px) return;
    for (int y = 0; y < s.h; ++y)
    {
        uint32_t* d = s.px + (long long)y * s.stride;
        for (int x = 0; x < s.w; ++x) d[x] = c;
    }
}

void surface_copy_rect(Surface& dst, int dx, int dy, const Surface& src, const Rect& sr)
{
    if (!dst.px || !src.px) return;
    Rect s = rect_intersect(sr, rect_make(0, 0, src.w, src.h));
    if (rect_empty(s)) return;
    /* destination position of the clipped source rectangle */
    int ox = dx + (s.x - sr.x), oy = dy + (s.y - sr.y);
    Rect d = rect_intersect(rect_make(ox, oy, s.w, s.h), rect_make(0, 0, dst.w, dst.h));
    if (rect_empty(d)) return;
    int sx = s.x + (d.x - ox), sy = s.y + (d.y - oy);
    for (int y = 0; y < d.h; ++y)
    {
        const uint32_t* a = src.px + (long long)(sy + y) * src.stride + sx;
        uint32_t* b = dst.px + (long long)(d.y + y) * dst.stride + d.x;
        for (int x = 0; x < d.w; ++x) b[x] = a[x];
    }
}

Surface surface_alloc(int w, int h)
{
    Surface s = surface_make(0, 0, 0, 0);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) return s;
    unsigned long bytes = (unsigned long)w * (unsigned long)h * 4ul;
    uint32_t* p = (uint32_t*)plat_alloc(bytes);
    if (!p) return s;
    return surface_make(p, w, h, w);
}

void surface_free(Surface* s)
{
    if (!s) return;
    if (s->px) plat_free(s->px);
    s->px = 0;
    s->w = s->h = s->stride = 0;
    s->opaque = 0;
}

/* ---- math ------------------------------------------------------------------------------------------------------- */
uint32_t isqrt64(uint64_t v)
{
    if (v == 0) return 0;
    uint64_t res = 0;
    int lz = __builtin_clzll(v);
    uint64_t bit = 1ull << ((63 - lz) & ~1);
    while (bit)
    {
        if (v >= res + bit)
        {
            v -= res + bit;
            res = (res >> 1) + bit;
        }
        else
            res >>= 1;
        bit >>= 2;
    }
    return (uint32_t)res;
}

int sin_q16(int turns)
{
    unsigned t = (unsigned)turns & 0xFFFFu;
    unsigned quad = t >> 14;
    unsigned off = t & 0x3FFFu;                 /* 0..16383 within the quadrant */
    int idx_i;
    unsigned frac;
    int a, b;
    if (quad & 1) off = 16384 - off;            /* mirror: sin(90 - x) */
    idx_i = (int)(off >> 6);                     /* 0..256 */
    frac = off & 63;
    a = k_sin_q[idx_i];
    b = k_sin_q[idx_i < 256 ? idx_i + 1 : 256];
    int v = a + (int)(((long long)(b - a) * frac) >> 6);
    return (quad & 2) ? -v : v;
}

int cos_q16(int turns) { return sin_q16(turns + 16384); }

/* atan of y/x for 0 <= y <= x, in 1/65536 turns */
static int atan_oct(int y, int x)
{
    if (x <= 0) return 0;
    long long t = ((long long)y << 7) * 1024 / x;        /* t = (y/x) * 128 * 1024 */
    int i = (int)(t >> 10);
    int f = (int)(t & 1023);
    if (i >= 128) return k_atan_q[128];
    return k_atan_q[i] + (int)(((long long)(k_atan_q[i + 1] - k_atan_q[i]) * f) >> 10);
}

int atan2_turns(int y, int x)
{
    if (x == 0 && y == 0) return 0;
    int ax = absi(x), ay = absi(y);
    int a = ay <= ax ? atan_oct(ay, ax) : 16384 - atan_oct(ax, ay);   /* first quadrant angle */
    if (x >= 0) return y >= 0 ? a : (65536 - a) & 0xFFFF;
    return y >= 0 ? 32768 - a : (32768 + a) & 0xFFFF;
}

int angle_from_top(int dx, int dy)
{
    /* clockwise from 12 o'clock: screen y grows downwards */
    if (dx == 0 && dy == 0) return 0;
    int a = atan2_turns(-dy, dx);                 /* counter-clockwise from +x, y up */
    return (16384 - a) & 0xFFFF;
}

int cubic_bezier(int x1, int y1, int x2, int y2, int p)
{
    if (p <= 0) return 0;
    if (p >= 65536) return 65536;
    /* x(t) = 3(1-t)^2 t x1 + 3(1-t) t^2 x2 + t^3, solved for t by bisection (Q16) */
    int lo = 0, hi = 65536;
    for (int i = 0; i < 18; ++i)
    {
        int t = (lo + hi) >> 1;
        long long it = 65536 - t;
        long long a = 3 * it * it / 65536 * t / 65536;
        long long b = 3 * it * t / 65536 * t / 65536;
        long long c = (long long)t * t / 65536 * t / 65536;
        long long x = (a * x1 + b * x2) / 65536 + c;
        if (x < p) lo = t; else hi = t;
    }
    int t = (lo + hi) >> 1;
    long long it = 65536 - t;
    long long a = 3 * it * it / 65536 * t / 65536;
    long long b = 3 * it * t / 65536 * t / 65536;
    long long c = (long long)t * t / 65536 * t / 65536;
    return (int)((a * y1 + b * y2) / 65536 + c);
}

int gauss_cdf256(int d, int sigma)
{
    if (sigma <= 0) return d >= 0 ? 256 : 0;
    long long t16 = (long long)d * 16 / sigma;      /* t * 16 */
    if (t16 <= -64) return 0;
    if (t16 >= 64) return 256;
    long long fx = (long long)d * 16 * 64 / sigma;  /* t * 16 in 1/64 */
    long long pos = fx + 64 * 64;                   /* index (0..128) in 1/64 steps */
    int i = (int)(pos >> 6);
    int f = (int)(pos & 63);
    if (i >= 128) return 256;
    if (pos < 0) return 0;
    return k_phi_q[i] + (((k_phi_q[i + 1] - k_phi_q[i]) * f) >> 6);
}

/* ---- rounded rectangles ------------------------------------------------------------------------------------------ */
RRect rrect_make(int x, int y, int w, int h, int rx, int ry)
{
    RRect r;
    r.x = x;
    r.y = y;
    r.w = w < 0 ? 0 : w;
    r.h = h < 0 ? 0 : h;
    long long ax = rx < 0 ? 0 : rx, ay = ry < 0 ? 0 : ry;
    /* CSS border-radius: when the radii do not fit, all of them shrink by the same factor (a huge radius makes a pill) */
    long long f = 65536;
    if (ax > 0 && 2 * ax > r.w) f = mini_ll(f, (long long)r.w * 65536 / (2 * ax));
    if (ay > 0 && 2 * ay > r.h) f = mini_ll(f, (long long)r.h * 65536 / (2 * ay));
    if (f < 65536)
    {
        ax = ax * f >> 16;
        ay = ay * f >> 16;
    }
    r.rx = (int)(ax < r.w / 2 ? ax : r.w / 2);
    r.ry = (int)(ay < r.h / 2 ? ay : r.h / 2);
    return r;
}

/* signed distance (Q6, > 0 outside) of the point (cx, cy) in the corner quadrant of an ellipse with radii rx, ry centred on ec */
static int corner_distance(int dx, int dy, int rx, int ry)
{
    long long dxn = (long long)dx * 65536 / rx, dyn = (long long)dy * 65536 / ry;
    uint32_t tq = isqrt64((uint64_t)(dxn * dxn + dyn * dyn));      /* t in Q16 */
    if (tq == 0) return -(mini(rx, ry));
    long long d = isqrt64((uint64_t)((long long)dx * dx + (long long)dy * dy));
    return (int)(d * ((long long)tq - 65536) / (long long)tq);
}

int rrect_coverage(const RRect& r, int px, int py)
{
    int x0 = px * 64, y0 = py * 64;
    int ox = mini(x0 + 64, r.x + r.w) - maxi(x0, r.x);
    int oy = mini(y0 + 64, r.y + r.h) - maxi(y0, r.y);
    if (ox <= 0 || oy <= 0) return 0;
    int cov = (ox * oy + 32) >> 6;
    if (r.rx > 0 && r.ry > 0)
    {
        int cx = x0 + 32, cy = y0 + 32;
        int ecx, ecy;
        int in_x = 1, in_y = 1;
        if (cx < r.x + r.rx) ecx = r.x + r.rx;
        else if (cx > r.x + r.w - r.rx) ecx = r.x + r.w - r.rx;
        else in_x = 0, ecx = cx;
        if (cy < r.y + r.ry) ecy = r.y + r.ry;
        else if (cy > r.y + r.h - r.ry) ecy = r.y + r.h - r.ry;
        else in_y = 0, ecy = cy;
        if (in_x && in_y)
        {
            int dd = corner_distance(cx - ecx, cy - ecy, r.rx, r.ry);
            int cc = clampi(32 - dd, 0, 64);
            if (cc < cov) cov = cc;
        }
    }
    return cov;
}

/* pixels of row py in [bx0, bx1): [bx0, *a) need coverage tests, [*a, *b) are fully covered, [*b, bx1) need tests */
static void rr_spans(const RRect& rr, int py, int bx0, int bx1, int* a, int* b)
{
    int ry0 = py * 64, ry1 = ry0 + 64;
    *a = *b = bx1;
    if (ry0 < rr.y || ry1 > rr.y + rr.h) return;
    int inset = (ry0 >= rr.y + rr.ry && ry1 <= rr.y + rr.h - rr.ry) ? 0 : rr.rx;
    int fx0 = q6_ceil(rr.x + inset), fx1 = q6_floor(rr.x + rr.w - inset);
    if (fx1 <= fx0) return;
    fx0 = clampi(fx0, bx0, bx1);
    fx1 = clampi(fx1, bx0, bx1);
    *a = fx0;
    *b = fx1;
}

static inline uint32_t cov_color(Color c, int cov, int opacity)
{
    /* cov 0..64, opacity 0..255 */
    uint32_t m = (uint32_t)((cov * 255 + 32) >> 6);
    if (opacity < 255) m = (m * (uint32_t)opacity + 127) / 255;
    return color_scale(c, m);
}

static inline void put_blend(uint32_t* d, uint32_t src)
{
    if ((src >> 24) == 255) *d = src;
    else if (src) *d = blend_over(*d, src);
}

/* ---- fills ------------------------------------------------------------------------------------------------------- */
void fill_rect(Surface& s, const Rect& r, Color c, const Rect* clip)
{
    Rect o = clip_to(s, r, clip);
    if (rect_empty(o) || (c >> 24) == 0) return;
    if ((c >> 24) == 255)
    {
        for (int y = o.y; y < o.y + o.h; ++y)
        {
            uint32_t* d = s.px + (long long)y * s.stride + o.x;
            for (int x = 0; x < o.w; ++x) d[x] = c;
        }
        return;
    }
    for (int y = o.y; y < o.y + o.h; ++y)
    {
        uint32_t* d = s.px + (long long)y * s.stride + o.x;
        for (int x = 0; x < o.w; ++x) d[x] = blend_over(d[x], c);
    }
}

void fill_rect_paint(Surface& s, const Rect& r, const Paint& p, const Rect* clip)
{
    Rect o = clip_to(s, r, clip);
    if (rect_empty(o)) return;
    for (int y = o.y; y < o.y + o.h; ++y)
    {
        Color c = paint_at(p, y * 64 + 32);
        if ((c >> 24) == 0) continue;
        uint32_t* d = s.px + (long long)y * s.stride + o.x;
        if ((c >> 24) == 255)
            for (int x = 0; x < o.w; ++x) d[x] = c;
        else
            for (int x = 0; x < o.w; ++x) d[x] = blend_over(d[x], c);
    }
}

void fill_rrect(Surface& s, int x, int y, int w, int h, int rx, int ry, const Paint& p, const Rect* clip)
{
    if (w <= 0 || h <= 0) return;
    RRect rr = rrect_make(x, y, w, h, rx, ry);
    Rect box = rect_make(q6_floor(rr.x), q6_floor(rr.y), q6_ceil(rr.x + rr.w) - q6_floor(rr.x), q6_ceil(rr.y + rr.h) - q6_floor(rr.y));
    Rect o = clip_to(s, box, clip);
    if (rect_empty(o)) return;
    for (int py = o.y; py < o.y + o.h; ++py)
    {
        Color c = paint_at(p, py * 64 + 32);
        if ((c >> 24) == 0) continue;
        uint32_t* d = s.px + (long long)py * s.stride;
        int a, b;
        rr_spans(rr, py, o.x, o.x + o.w, &a, &b);
        for (int px = o.x; px < a; ++px)
        {
            int cov = rrect_coverage(rr, px, py);
            if (cov) put_blend(&d[px], cov_color(c, cov, 255));
        }
        if ((c >> 24) == 255)
            for (int px = a; px < b; ++px) d[px] = c;
        else
            for (int px = a; px < b; ++px) d[px] = blend_over(d[px], c);
        for (int px = b; px < o.x + o.w; ++px)
        {
            int cov = rrect_coverage(rr, px, py);
            if (cov) put_blend(&d[px], cov_color(c, cov, 255));
        }
    }
}

void stroke_rrect(Surface& s, int x, int y, int w, int h, int rx, int ry, int bw, Color c, const Rect* clip)
{
    if (w <= 0 || h <= 0 || bw <= 0 || (c >> 24) == 0) return;
    RRect outer = rrect_make(x, y, w, h, rx, ry);
    int iw = w - 2 * bw, ih = h - 2 * bw;
    int have_inner = iw > 0 && ih > 0;
    RRect inner = rrect_make(x + bw, y + bw, iw, ih, rx - bw, ry - bw);
    Rect box = rect_make(q6_floor(outer.x), q6_floor(outer.y), q6_ceil(outer.x + outer.w) - q6_floor(outer.x),
                         q6_ceil(outer.y + outer.h) - q6_floor(outer.y));
    Rect o = clip_to(s, box, clip);
    if (rect_empty(o)) return;
    for (int py = o.y; py < o.y + o.h; ++py)
    {
        uint32_t* d = s.px + (long long)py * s.stride;
        int ia = o.x + o.w, ib = o.x + o.w;           /* inner fully covered span: nothing to draw there */
        if (have_inner)
        {
            rr_spans(inner, py, o.x, o.x + o.w, &ia, &ib);
        }
        for (int px = o.x; px < o.x + o.w; ++px)
        {
            if (px >= ia && px < ib)
            {
                px = ib - 1;
                continue;
            }
            int cov = rrect_coverage(outer, px, py);
            if (have_inner) cov -= rrect_coverage(inner, px, py);
            if (cov > 0) put_blend(&d[px], cov_color(c, cov, 255));
        }
    }
}

void fill_circle(Surface& s, int cx, int cy, int r, Color c, const Rect* clip)
{
    if (r <= 0) return;
    fill_rrect(s, cx - r, cy - r, 2 * r, 2 * r, r, r, paint_solid(c), clip);
}

void fill_arc(Surface& s, int cx, int cy, int r_in, int r_out, int a0, int a1, Color c, const Rect* clip)
{
    if (r_out <= r_in || r_out <= 0 || (c >> 24) == 0) return;
    int full = (a1 - a0) >= 65536;
    if (a1 <= a0) return;
    Rect box = rect_make(q6_floor(cx - r_out) - 1, q6_floor(cy - r_out) - 1, q6_ceil(2 * r_out) + 3, q6_ceil(2 * r_out) + 3);
    Rect o = clip_to(s, box, clip);
    if (rect_empty(o)) return;
    int span = a1 - a0;
    int start = ((a0 % 65536) + 65536) % 65536;
    for (int py = o.y; py < o.y + o.h; ++py)
    {
        uint32_t* d = s.px + (long long)py * s.stride;
        long long dy = (long long)py * 64 + 32 - cy;
        for (int px = o.x; px < o.x + o.w; ++px)
        {
            long long dx = (long long)px * 64 + 32 - cx;
            int dist = (int)isqrt64((uint64_t)(dx * dx + dy * dy));
            int cr = clampi(mini(r_out - dist, dist - r_in) + 32, 0, 64);
            if (!cr) continue;
            int cov = cr;
            if (!full)
            {
                int ang = angle_from_top((int)dx, (int)dy);
                int rel = (ang - start) & 0xFFFF;               /* 0..65535 from the start angle */
                int dm = rel <= span ? mini(rel, span - rel) : -mini(rel - span, 65536 - rel);
                long long len = ((long long)dist * dm * 411775) >> 32;        /* arc length (Q6) to the nearest edge */
                int ca = clampi((int)len + 32, 0, 64);
                if (ca < cov) cov = ca;
                if (!cov) continue;
            }
            put_blend(&d[px], cov_color(c, cov, 255));
        }
    }
}

void fill_capsule(Surface& s, int x0, int y0, int x1, int y1, int width, Color c, const Rect* clip)
{
    if (width <= 0 || (c >> 24) == 0) return;
    int hw = width / 2;
    int bx0 = mini(x0, x1) - hw - 64, by0 = mini(y0, y1) - hw - 64;
    int bx1 = maxi(x0, x1) + hw + 64, by1 = maxi(y0, y1) + hw + 64;
    Rect box = rect_make(q6_floor(bx0), q6_floor(by0), q6_ceil(bx1) - q6_floor(bx0), q6_ceil(by1) - q6_floor(by0));
    Rect o = clip_to(s, box, clip);
    if (rect_empty(o)) return;
    long long vx = x1 - x0, vy = y1 - y0;
    long long len2 = vx * vx + vy * vy;
    for (int py = o.y; py < o.y + o.h; ++py)
    {
        uint32_t* d = s.px + (long long)py * s.stride;
        long long pyq = (long long)py * 64 + 32;
        for (int px = o.x; px < o.x + o.w; ++px)
        {
            long long pxq = (long long)px * 64 + 32;
            long long wx = pxq - x0, wy = pyq - y0;
            long long t = len2 ? (wx * vx + wy * vy) : 0;
            long long cx, cy;
            if (t <= 0) { cx = x0; cy = y0; }
            else if (t >= len2) { cx = x1; cy = y1; }
            else { cx = x0 + vx * t / len2; cy = y0 + vy * t / len2; }
            long long ex = pxq - cx, ey = pyq - cy;
            int dist = (int)isqrt64((uint64_t)(ex * ex + ey * ey));
            int cov = clampi(hw - dist + 32, 0, 64);
            if (cov) put_blend(&d[px], cov_color(c, cov, 255));
        }
    }
}

/* ---- shadow ------------------------------------------------------------------------------------------------------ */
static void shadow_core(Surface& s, int x, int y, int w, int h, int rx, int ry, int dx, int dy, int sigma, Color c, const Rect* clip, int outside_only)
{
    if (w <= 0 || h <= 0 || sigma <= 0 || (c >> 24) == 0) return;
    int bx = x + dx, by = y + dy;
    int ext = sigma * 3;
    Rect box = rect_make(q6_floor(bx - ext), q6_floor(by - ext), q6_ceil(w + 2 * ext) + 2, q6_ceil(h + 2 * ext) + 2);
    Rect o = clip_to(s, box, clip);
    if (rect_empty(o)) return;
    if (o.w > 1024) o.w = 1024;
    int colf[1024];
    for (int i = 0; i < o.w; ++i)
    {
        int cx = (o.x + i) * 64 + 32;
        colf[i] = gauss_cdf256(bx + w - cx, sigma) - gauss_cdf256(bx - cx, sigma);
    }
    RRect rr = rrect_make(bx, by, w, h, rx, ry);
    RRect own = rrect_make(x, y, w, h, rx, ry);                 /* the element itself: a css shadow is not painted inside it */
    for (int py = o.y; py < o.y + o.h; ++py)
    {
        int cy = py * 64 + 32;
        int rowf = gauss_cdf256(by + h - cy, sigma) - gauss_cdf256(by - cy, sigma);
        if (rowf <= 0) continue;
        uint32_t* d = s.px + (long long)py * s.stride;
        for (int i = 0; i < o.w; ++i)
        {
            int a = (colf[i] * rowf) >> 8;                         /* 0..256 */
            if (a <= 0) continue;
            if (rr.rx > 0 && rr.ry > 0)
            {
                int cx = (o.x + i) * 64 + 32;
                int ecx = 0, ecy = 0, in_x = 1, in_y = 1;
                if (cx < rr.x + rr.rx) ecx = rr.x + rr.rx;
                else if (cx > rr.x + rr.w - rr.rx) ecx = rr.x + rr.w - rr.rx;
                else in_x = 0;
                if (cy < rr.y + rr.ry) ecy = rr.y + rr.ry;
                else if (cy > rr.y + rr.h - rr.ry) ecy = rr.y + rr.h - rr.ry;
                else in_y = 0;
                if (in_x && in_y)
                {
                    int sd = corner_distance(cx - ecx, cy - ecy, rr.rx, rr.ry);
                    int ac = gauss_cdf256(-sd, sigma);
                    if (ac < a) a = ac;
                }
            }
            if (outside_only && (o.x + i) * 64 + 64 > x && (o.x + i) * 64 < x + w && py * 64 + 64 > y && py * 64 < y + h)
            {
                int cv = rrect_coverage(own, o.x + i, py);
                a = (a * (64 - cv)) >> 6;
                if (a <= 0) continue;
            }
            uint32_t m = (uint32_t)(a > 255 ? 255 : a);
            put_blend(&d[o.x + i], color_scale(c, m));
        }
    }
}

void shadow_rrect(Surface& s, int x, int y, int w, int h, int rx, int ry, int dx, int dy, int sigma, Color c, const Rect* clip)
{
    shadow_core(s, x, y, w, h, rx, ry, dx, dy, sigma, c, clip, 0);
}

/* ---- shadow sprites ------------------------------------------------------------------------------------------------------ */
namespace
{
const int SHADOW_KEY_N = 12;
const int SHADOW_SPRITE_MAX_PX = 80000;                  /* 320 KB: the dock shadow is ~45000 px, the Control Center one ~33000 */
ShadowSprite* g_sprite_reg[8];
int g_sprite_nreg;
unsigned g_sprite_hits;

int key_same(const int* a, const int* b)
{
    for (int i = 0; i < SHADOW_KEY_N; ++i)
        if (a[i] != b[i]) return 0;
    return 1;
}

void sprite_release(ShadowSprite& sp)
{
    surface_free(&sp.s);
    sp.valid = 0;
    sp.pend_valid = 0;
}
}   // namespace

void shadow_rrect_outside_cached(ShadowSprite& sp, Surface& s, int x, int y, int w, int h, int rx, int ry, int dx, int dy, int sigma, Color c,
                                 const Rect* clip)
{
    if (w <= 0 || h <= 0 || sigma <= 0 || (c >> 24) == 0) return;
    int key[SHADOW_KEY_N] = {x & 63, y & 63, w, h, rx, ry, dx, dy, sigma, (int)c, s.w, s.h};
    if (sp.valid && key_same(sp.key, key))
    {
        ++g_sprite_hits;
        blit_surface(s, sp.ox, sp.oy, sp.s, surface_bounds(sp.s), 255, clip);
        return;
    }
    if (!(sp.pend_valid && key_same(sp.pend, key)))
    {
        for (int i = 0; i < SHADOW_KEY_N; ++i) sp.pend[i] = key[i];
        sp.pend_valid = 1;
        shadow_core(s, x, y, w, h, rx, ry, dx, dy, sigma, c, clip, 1);
        return;
    }
    /* the same arguments twice in a row: build the sprite for the part of the shadow that lies on the surface */
    int bx = x + dx, by = y + dy;
    int ext = sigma * 3;
    Rect box = rect_make(q6_floor(bx - ext), q6_floor(by - ext), q6_ceil(w + 2 * ext) + 2, q6_ceil(h + 2 * ext) + 2);
    Rect o = clip_to(s, box, 0);
    if (rect_empty(o)) return;
    if (o.w * o.h > SHADOW_SPRITE_MAX_PX || o.w > 1024)
    {
        shadow_core(s, x, y, w, h, rx, ry, dx, dy, sigma, c, clip, 1);
        return;
    }
    surface_free(&sp.s);
    sp.valid = 0;
    sp.s = surface_alloc(o.w, o.h);
    if (!sp.s.px)
    {
        shadow_core(s, x, y, w, h, rx, ry, dx, dy, sigma, c, clip, 1);
        return;
    }
    surface_clear(sp.s, 0);
    Rect all = surface_bounds(sp.s);
    shadow_core(sp.s, x - o.x * 64, y - o.y * 64, w, h, rx, ry, dx, dy, sigma, c, &all, 1);
    sp.ox = o.x;
    sp.oy = o.y;
    for (int i = 0; i < SHADOW_KEY_N; ++i) sp.key[i] = key[i];
    sp.valid = 1;
    if (!sp.registered && g_sprite_nreg < 8)
    {
        g_sprite_reg[g_sprite_nreg++] = &sp;
        sp.registered = 1;
    }
    blit_surface(s, sp.ox, sp.oy, sp.s, all, 255, clip);
}

void shadow_sprites_free()
{
    for (int i = 0; i < g_sprite_nreg; ++i) sprite_release(*g_sprite_reg[i]);
}

unsigned shadow_sprite_hits() { return g_sprite_hits; }

void shadow_rrect_outside(Surface& s, int x, int y, int w, int h, int rx, int ry, int dx, int dy, int sigma, Color c, const Rect* clip)
{
    shadow_core(s, x, y, w, h, rx, ry, dx, dy, sigma, c, clip, 1);
}

/* ---- blits ------------------------------------------------------------------------------------------------------- */
void blit_mask(Surface& s, int x, int y, const uint8_t* a8, int w, int h, int stride, Color c, const Rect* clip)
{
    if (!a8 || w <= 0 || h <= 0 || (c >> 24) == 0) return;
    Rect o = clip_to(s, rect_make(x, y, w, h), clip);
    if (rect_empty(o)) return;
    int opaque = (c >> 24) == 255;
    for (int py = o.y; py < o.y + o.h; ++py)
    {
        const uint8_t* m = a8 + (long long)(py - y) * stride + (o.x - x);
        uint32_t* d = s.px + (long long)py * s.stride + o.x;
        for (int i = 0; i < o.w; ++i)
        {
            uint32_t a = m[i];
            if (!a) continue;
            uint32_t src = a == 255 ? c : color_scale(c, a);
            if (opaque && a == 255) d[i] = src;
            else d[i] = blend_over(d[i], src);
        }
    }
}

void blit_surface(Surface& dst, int dx, int dy, const Surface& src, const Rect& sr, int opacity, const Rect* clip)
{
    if (!src.px || opacity <= 0) return;
    Rect s = rect_intersect(sr, rect_make(0, 0, src.w, src.h));
    if (rect_empty(s)) return;
    int ox = dx + (s.x - sr.x), oy = dy + (s.y - sr.y);
    Rect d = clip_to(dst, rect_make(ox, oy, s.w, s.h), clip);
    if (rect_empty(d)) return;
    int sx = s.x + (d.x - ox), sy = s.y + (d.y - oy);
    int op = opacity > 255 ? 255 : opacity;
    for (int y = 0; y < d.h; ++y)
    {
        const uint32_t* a = src.px + (long long)(sy + y) * src.stride + sx;
        uint32_t* b = dst.px + (long long)(d.y + y) * dst.stride + d.x;
        if (src.opaque && op == 255)
            for (int x = 0; x < d.w; ++x) b[x] = a[x];
        else if (op == 255)
            for (int x = 0; x < d.w; ++x) put_blend(&b[x], a[x]);
        else
            for (int x = 0; x < d.w; ++x) put_blend(&b[x], color_scale(a[x], (uint32_t)op));
    }
}

/* bilinear sample of the premultiplied source rectangle sr at (u, v) in Q16 source pixels, edges replicated */
static inline uint32_t sample_bilinear(const Surface& src, const Rect& sr, int u, int v)
{
    int uu = u - 32768, vv = v - 32768;
    int x0 = uu >> 16, y0 = vv >> 16;
    uint32_t fx = (uint32_t)((uu & 0xFFFF) >> 8), fy = (uint32_t)((vv & 0xFFFF) >> 8);
    int x1 = x0 + 1, y1 = y0 + 1;
    int xa = sr.x, xb = sr.x + sr.w - 1, ya = sr.y, yb = sr.y + sr.h - 1;
    x0 = clampi(x0 + sr.x, xa, xb);
    x1 = clampi(x1 + sr.x, xa, xb);
    y0 = clampi(y0 + sr.y, ya, yb);
    y1 = clampi(y1 + sr.y, ya, yb);
    const uint32_t* r0 = src.px + (long long)y0 * src.stride;
    const uint32_t* r1 = src.px + (long long)y1 * src.stride;
    uint32_t p00 = r0[x0], p10 = r0[x1], p01 = r1[x0], p11 = r1[x1];
    uint32_t ifx = 256 - fx;
    uint32_t t_rb = (((p00 & 0x00FF00FFu) * ifx + (p10 & 0x00FF00FFu) * fx) >> 8) & 0x00FF00FFu;
    uint32_t t_ag = ((((p00 >> 8) & 0x00FF00FFu) * ifx + ((p10 >> 8) & 0x00FF00FFu) * fx) >> 8) & 0x00FF00FFu;
    uint32_t b_rb = (((p01 & 0x00FF00FFu) * ifx + (p11 & 0x00FF00FFu) * fx) >> 8) & 0x00FF00FFu;
    uint32_t b_ag = ((((p01 >> 8) & 0x00FF00FFu) * ifx + ((p11 >> 8) & 0x00FF00FFu) * fx) >> 8) & 0x00FF00FFu;
    uint32_t ify = 256 - fy;
    uint32_t rb = (((t_rb * ify + b_rb * fy) >> 8)) & 0x00FF00FFu;
    uint32_t ag = (((t_ag * ify + b_ag * fy) >> 8)) & 0x00FF00FFu;
    return rb | (ag << 8);
}

static void blit_scaled_core(Surface& dst, int dx, int dy, int dw, int dh, const RRect& mask, const Surface& src, const Rect& sr_in, int opacity,
                             const Rect* clip)
{
    if (!src.px || dw <= 0 || dh <= 0 || opacity <= 0) return;
    Rect sr = rect_intersect(sr_in, rect_make(0, 0, src.w, src.h));
    if (rect_empty(sr)) return;
    Rect box = rect_make(q6_floor(mask.x), q6_floor(mask.y), q6_ceil(mask.x + mask.w) - q6_floor(mask.x),
                         q6_ceil(mask.y + mask.h) - q6_floor(mask.y));
    Rect dbox = rect_make(q6_floor(dx), q6_floor(dy), q6_ceil(dx + dw) - q6_floor(dx), q6_ceil(dy + dh) - q6_floor(dy));
    Rect o = clip_to(dst, rect_intersect(box, dbox), clip);
    if (rect_empty(o)) return;
    RRect dr = rrect_make(dx, dy, dw, dh, 0, 0);            /* coverage of the mapping box edges */
    long long du = ((long long)sr.w * 65536 * 64) / dw;     /* source Q16 per destination pixel */
    long long dv = ((long long)sr.h * 65536 * 64) / dh;
    int nx = clampi((int)((du + 65535) >> 16), 1, 4);
    int ny = clampi((int)((dv + 65535) >> 16), 1, 4);
    int taps = nx * ny;
    int op = opacity > 255 ? 255 : opacity;
    int need_box = !(dx <= mask.x && dy <= mask.y && dx + dw >= mask.x + mask.w && dy + dh >= mask.y + mask.h);
    /* the source column of every destination column and the sub-sample offsets are computed once per call, not once per pixel */
    int ow = o.w > 1024 ? 1024 : o.w;
    int ucol[1024];
    for (int i = 0; i < ow; ++i)
    {
        long long X = (long long)(o.x + i) * 64 + 32 - dx;
        ucol[i] = (int)((X * sr.w * 65536) / dw);
    }
    int uoff[4], voff[4];
    for (int i = 0; i < nx; ++i) uoff[i] = (int)((du * (2 * i + 1 - nx)) / (2 * nx));
    for (int j = 0; j < ny; ++j) voff[j] = (int)((dv * (2 * j + 1 - ny)) / (2 * ny));
    for (int py = o.y; py < o.y + o.h; ++py)
    {
        uint32_t* d = dst.px + (long long)py * dst.stride;
        int a, b;
        rr_spans(mask, py, o.x, o.x + o.w, &a, &b);
        long long Y = (long long)py * 64 + 32 - dy;
        int vc = (int)((Y * sr.h * 65536) / dh);
        for (int px = o.x; px < o.x + ow; ++px)
        {
            int cov = (px >= a && px < b) ? 64 : rrect_coverage(mask, px, py);
            if (need_box && cov > 0)
            {
                int cb = rrect_coverage(dr, px, py);
                if (cb < cov) cov = cb;
            }
            if (cov <= 0) continue;
            int uc = ucol[px - o.x];
            uint32_t pix;
            if (taps == 1)
                pix = sample_bilinear(src, sr, uc, vc);
            else
            {
                uint32_t sa = 0, sr_ = 0, sg = 0, sb = 0;
                for (int j = 0; j < ny; ++j)
                    for (int i = 0; i < nx; ++i)
                    {
                        uint32_t t = sample_bilinear(src, sr, uc + uoff[i], vc + voff[j]);
                        sa += t >> 24;
                        sr_ += (t >> 16) & 255;
                        sg += (t >> 8) & 255;
                        sb += t & 255;
                    }
                pix = ((sa / taps) << 24) | ((sr_ / taps) << 16) | ((sg / taps) << 8) | (sb / taps);
            }
            uint32_t m = (uint32_t)((cov * 255 + 32) >> 6);
            if (op < 255) m = (m * (uint32_t)op + 127) / 255;
            put_blend(&d[px], color_scale(pix, m));
        }
    }
}

void blit_scaled(Surface& dst, int dx, int dy, int dw, int dh, const Surface& src, const Rect& sr, int opacity, const Rect* clip)
{
    blit_scaled_core(dst, dx, dy, dw, dh, rrect_make(dx, dy, dw, dh, 0, 0), src, sr, opacity, clip);
}

void blit_scaled_rrect(Surface& dst, int dx, int dy, int dw, int dh, int rx, int ry, const Surface& src, const Rect& sr, int opacity, const Rect* clip)
{
    blit_scaled_core(dst, dx, dy, dw, dh, rrect_make(dx, dy, dw, dh, rx, ry), src, sr, opacity, clip);
}

void blit_scaled_masked(Surface& dst, int dx, int dy, int dw, int dh, int mx, int my, int mw, int mh, int rx, int ry, const Surface& src,
                        const Rect& sr, int opacity, const Rect* clip)
{
    blit_scaled_core(dst, dx, dy, dw, dh, rrect_make(mx, my, mw, mh, rx, ry), src, sr, opacity, clip);
}

/* ---- blur -------------------------------------------------------------------------------------------------------- */
/* one box pass of width 2k+1 over `n` pixels of `line` (stride `st`), edge pixels replicated; tmp holds n pixels */
static void box_pass(uint32_t* line, int st, int n, int k, uint32_t* tmp)
{
    int wbox = 2 * k + 1;
    uint32_t inv = (uint32_t)((65536 + wbox / 2) / wbox);
    uint32_t sa = 0, sr = 0, sg = 0, sb = 0;
    for (int i = -k; i <= k; ++i)
    {
        uint32_t p = line[(long long)clampi(i, 0, n - 1) * st];
        sa += p >> 24;
        sr += (p >> 16) & 255;
        sg += (p >> 8) & 255;
        sb += p & 255;
    }
    for (int i = 0; i < n; ++i)
    {
        uint32_t a = (sa * inv + 32768) >> 16, r = (sr * inv + 32768) >> 16, g = (sg * inv + 32768) >> 16, b = (sb * inv + 32768) >> 16;
        if (a > 255) a = 255;
        if (r > a) r = a;
        if (g > a) g = a;
        if (b > a) b = a;
        tmp[i] = (a << 24) | (r << 16) | (g << 8) | b;
        uint32_t pin = line[(long long)clampi(i + k + 1, 0, n - 1) * st];
        uint32_t pout = line[(long long)clampi(i - k, 0, n - 1) * st];
        sa += (pin >> 24) - (pout >> 24);
        sr += ((pin >> 16) & 255) - ((pout >> 16) & 255);
        sg += ((pin >> 8) & 255) - ((pout >> 8) & 255);
        sb += (pin & 255) - (pout & 255);
    }
    for (int i = 0; i < n; ++i) line[(long long)i * st] = tmp[i];
}

void surface_blur(Surface& s, const Rect& r_in, int sigma_q6)
{
    Rect r = clip_to(s, r_in, 0);
    if (rect_empty(r) || sigma_q6 <= 0) return;
    /* three box passes approximate a gaussian: box width ~ sqrt(4 sigma^2 + 1) */
    int wbox = (int)(isqrt64(4ull * (uint64_t)sigma_q6 * (uint64_t)sigma_q6 + 4096ull) + 32) >> 6;
    int k = (wbox - 1) / 2;
    if (k < 1) k = 1;
    static uint32_t tmp[4096];
    int nmax = maxi(r.w, r.h);
    if (nmax > 4096) return;
    for (int pass = 0; pass < 3; ++pass)
    {
        for (int y = r.y; y < r.y + r.h; ++y) box_pass(s.px + (long long)y * s.stride + r.x, 1, r.w, k, tmp);
        for (int x = r.x; x < r.x + r.w; ++x) box_pass(s.px + (long long)r.y * s.stride + x, s.stride, r.h, k, tmp);
    }
}

void surface_blur_lowres(Surface& s, const Rect& r_in, int sigma_q6, int shift)
{
    Rect r = clip_to(s, r_in, 0);
    if (rect_empty(r) || sigma_q6 <= 0) return;
    if (shift <= 0)
    {
        surface_blur(s, r, sigma_q6);
        return;
    }
    if (shift > 3) shift = 3;
    int f = 1 << shift;
    int lw = (r.w + f - 1) / f, lh = (r.h + f - 1) / f;
    Surface lo = surface_alloc(lw, lh);
    if (!lo.px)
    {
        surface_blur(s, r, sigma_q6);
        return;
    }
    for (int y = 0; y < lh; ++y)
        for (int x = 0; x < lw; ++x)
        {
            uint32_t sa = 0, sr_ = 0, sg = 0, sb = 0, n = 0;
            for (int j = 0; j < f; ++j)
                for (int i = 0; i < f; ++i)
                {
                    int px = r.x + x * f + i, py = r.y + y * f + j;
                    if (px >= r.x + r.w || py >= r.y + r.h) continue;
                    uint32_t p = s.px[(long long)py * s.stride + px];
                    sa += p >> 24;
                    sr_ += (p >> 16) & 255;
                    sg += (p >> 8) & 255;
                    sb += p & 255;
                    ++n;
                }
            if (!n) n = 1;
            lo.px[(long long)y * lw + x] = ((sa / n) << 24) | ((sr_ / n) << 16) | ((sg / n) << 8) | (sb / n);
        }
    surface_blur(lo, surface_bounds(lo), sigma_q6 / f);
    /* upscale with bilinear sampling back into the rectangle */
    for (int y = 0; y < r.h; ++y)
        for (int x = 0; x < r.w; ++x)
        {
            int u = (int)(((long long)(2 * x + 1) * 65536) / (2 * f));
            int v = (int)(((long long)(2 * y + 1) * 65536) / (2 * f));
            s.px[(long long)(r.y + y) * s.stride + r.x + x] = sample_bilinear(lo, surface_bounds(lo), u, v);
        }
    surface_free(&lo);
}

}   /* namespace gui */
