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

#include "gui/assets.h"
#include "gui/platform.h"

/*
 * Asset blob loader. Everything is validated up front; the tables the renderer reads afterwards are built from the validated
 * data only (the blob itself stays read-only and is never modified).
 */

namespace gui {

extern Font g_fonts[GUI_FONT_COUNT];
extern int g_fonts_ready;

namespace
{
const uint8_t* g_blob;
unsigned long g_size;
char g_err[120];
int g_ready;

struct IconRec
{
    const uint8_t* a8;
    int w, h;
};
IconRec g_icon[GUI_ICON_COUNT];
Surface g_img[GUI_IMAGE_COUNT];
int g_img_owned[GUI_IMAGE_COUNT];

uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
unsigned rd16(const uint8_t* p) { return (unsigned)p[0] | ((unsigned)p[1] << 8); }
int rd16s(const uint8_t* p) { unsigned v = rd16(p); return (int)(v >= 0x8000 ? (int)v - 65536 : (int)v); }

void seterr(const char* what, const char* name)
{
    int n = 0;
    for (const char* s = what; *s && n < (int)sizeof(g_err) - 1; ++s) g_err[n++] = *s;
    if (name)
    {
        if (n < (int)sizeof(g_err) - 3)
        {
            g_err[n++] = ':';
            g_err[n++] = ' ';
        }
        for (const char* s = name; *s && n < (int)sizeof(g_err) - 1; ++s) g_err[n++] = *s;
    }
    g_err[n] = 0;
}

const char* name_of(const char* const* names, int n, int i) { (void)n; return names[i]; }

void reset_all()
{
    g_fonts_ready = 0;
    g_ready = 0;
    for (int i = 0; i < GUI_FONT_COUNT; ++i)
    {
        g_fonts[i].glyphs = 0;
        g_fonts[i].kerns = 0;
        g_fonts[i].nglyphs = g_fonts[i].nkerns = 0;
        g_fonts[i].base = 0;
        for (int c = 0; c < 128; ++c) g_fonts[i].ascii[c] = 0;
    }
    for (int i = 0; i < GUI_ICON_COUNT; ++i)
    {
        g_icon[i].a8 = 0;
        g_icon[i].w = g_icon[i].h = 0;
    }
    for (int i = 0; i < GUI_IMAGE_COUNT; ++i)
    {
        if (g_img_owned[i] && g_img[i].px) plat_free(g_img[i].px);
        g_img[i] = surface_make(0, 0, 0, 0);
        g_img_owned[i] = 0;
    }
    g_blob = 0;
    g_size = 0;
}
}   // namespace

int assets_ready() { return g_ready; }
const char* assets_error() { return g_err; }

void assets_shutdown() { reset_all(); }

int assets_load(const void* blob, unsigned long size)
{
    reset_all();
    g_err[0] = 0;
    const uint8_t* b = (const uint8_t*)blob;
    if (!b || size < 64) { seterr("asset blob missing or too small", 0); return -1; }
    static const char magic[8] = {'R', 'I', 'O', 'G', 'U', 'I', '0', '1'};
    for (int i = 0; i < 8; ++i)
        if (b[i] != (uint8_t)magic[i]) { seterr("asset blob: bad magic", 0); return -1; }
    if (rd32(b + 8) != 1) { seterr("asset blob: unsupported version", 0); return -1; }
    uint32_t total = rd32(b + 12);
    if (total < 64 || total > size || (total & 3)) { seterr("asset blob: bad size", 0); return -1; }
    uint32_t nf = rd32(b + 16), ni = rd32(b + 20), nim = rd32(b + 24);
    uint32_t fdir = rd32(b + 28), idir = rd32(b + 32), imdir = rd32(b + 36), sum = rd32(b + 40);
    if (nf != GUI_FONT_COUNT || ni != GUI_ICON_COUNT || nim != GUI_IMAGE_COUNT) { seterr("asset blob: id tables do not match the build (regenerate the assets)", 0); return -1; }
    if ((uint64_t)fdir + 32ull * nf > total || (uint64_t)idir + 16ull * ni > total || (uint64_t)imdir + 16ull * nim > total || fdir < 64 || idir < 64 || imdir < 64)
    {
        seterr("asset blob: directory out of range", 0);
        return -1;
    }
    uint32_t acc = 0;
    for (uint32_t o = 64; o < total; o += 4) acc += rd32(b + o);
    if (acc != sum) { seterr("asset blob: checksum mismatch", 0); return -1; }

    /* fonts */
    for (uint32_t i = 0; i < nf; ++i)
    {
        const uint8_t* e = b + fdir + 32 * i;
        const char* nm = name_of(k_gui_font_names, GUI_FONT_COUNT, (int)i);
        uint32_t go = rd32(e), ng = rd32(e + 4), ko = rd32(e + 8), nk = rd32(e + 12);
        if (ng == 0 || ng > 4096 || (go & 3) || go < 64 || (uint64_t)go + 16ull * ng > total) { seterr("font glyph table damaged", nm); reset_all(); return -1; }
        if (nk > 65536 || (ko & 1) || ko < 64 || (uint64_t)ko + 6ull * nk > total) { seterr("font kerning table damaged", nm); reset_all(); return -1; }
        unsigned prev = 0;
        for (uint32_t k = 0; k < ng; ++k)
        {
            const uint8_t* g = b + go + 16 * k;
            unsigned cp = rd16(g);
            unsigned w = rd16(g + 8), h = rd16(g + 10);
            uint32_t off = rd32(g + 12);
            if (k && cp <= prev) { seterr("font glyphs not sorted", nm); reset_all(); return -1; }
            prev = cp;
            if (w > 1024 || h > 1024) { seterr("font glyph too large", nm); reset_all(); return -1; }
            if (w != 0 && h != 0)
            {
                if (off < 64 || (uint64_t)off + (uint64_t)w * h > total) { seterr("font bitmap out of range", nm); reset_all(); return -1; }
            }
            else if (off != 0) { seterr("font empty glyph with data", nm); reset_all(); return -1; }
        }
        unsigned long long pk = 0;
        for (uint32_t k = 0; k < nk; ++k)
        {
            const uint8_t* kp = b + ko + 6 * k;
            unsigned long long key = ((unsigned long long)rd16(kp) << 16) | rd16(kp + 2);
            if (k && key <= pk) { seterr("font kerning not sorted", nm); reset_all(); return -1; }
            pk = key;
        }
        Font& f = g_fonts[i];
        f.size_q6 = (int)rd16(e + 16);
        f.weight = (int)rd16(e + 18);
        f.ascent = rd16s(e + 20);
        f.descent = rd16s(e + 22);
        f.glyphs = (const Glyph*)(const void*)(b + go);
        f.nglyphs = (int)ng;
        f.kerns = (const Kern*)(const void*)(b + ko);
        f.nkerns = (int)nk;
        f.base = b;
        if (f.size_q6 <= 0 || f.ascent <= 0 || f.descent < 0) { seterr("font metrics damaged", nm); reset_all(); return -1; }
        for (int c = 0; c < 128; ++c) f.ascii[c] = 0;
        for (uint32_t k = 0; k < ng; ++k)
            if (f.glyphs[k].cp < 128) f.ascii[f.glyphs[k].cp] = &f.glyphs[k];
    }
    /* icons */
    for (uint32_t i = 0; i < ni; ++i)
    {
        const uint8_t* e = b + idir + 16 * i;
        const char* nm = name_of(k_gui_icon_names, GUI_ICON_COUNT, (int)i);
        unsigned w = rd16(e), h = rd16(e + 2);
        uint32_t off = rd32(e + 4);
        if (w == 0 || h == 0 || w > 256 || h > 256 || off < 64 || (uint64_t)off + (uint64_t)w * h > total) { seterr("icon damaged", nm); reset_all(); return -1; }
        g_icon[i].a8 = b + off;
        g_icon[i].w = (int)w;
        g_icon[i].h = (int)h;
    }
    /* images */
    for (uint32_t i = 0; i < nim; ++i)
    {
        const uint8_t* e = b + imdir + 16 * i;
        const char* nm = name_of(k_gui_image_names, GUI_IMAGE_COUNT, (int)i);
        unsigned w = rd16(e), h = rd16(e + 2);
        uint32_t off = rd32(e + 4), fmt = rd32(e + 8);
        if (w == 0 || h == 0 || w > 2048 || h > 2048 || off < 64) { seterr("image damaged", nm); reset_all(); return -1; }
        if (fmt == 0)
        {
            if ((uint64_t)off + (uint64_t)w * h * 3 > total) { seterr("image out of range", nm); reset_all(); return -1; }
            Surface s = surface_alloc((int)w, (int)h);
            if (!s.px) { seterr("out of memory for image", nm); reset_all(); return -1; }
            const uint8_t* p = b + off;
            for (unsigned y = 0; y < h; ++y)
            {
                uint32_t* d = s.px + (long long)y * s.stride;
                for (unsigned x = 0; x < w; ++x, p += 3) d[x] = 0xFF000000u | ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
            }
            s.opaque = 1;
            g_img[i] = s;
            g_img_owned[i] = 1;
        }
        else if (fmt == 1)
        {
            if ((off & 3) || (uint64_t)off + (uint64_t)w * h * 4 > total) { seterr("image out of range", nm); reset_all(); return -1; }
            g_img[i] = surface_make((uint32_t*)(void*)(b + off), (int)w, (int)h, (int)w);
            g_img_owned[i] = 0;
        }
        else
        {
            seterr("image format unknown", nm);
            reset_all();
            return -1;
        }
    }
    g_blob = b;
    g_size = total;
    g_fonts_ready = 1;
    g_ready = 1;
    return 0;
}

int assets_init()
{
    const void* blob = 0;
    unsigned long size = 0;
    if (!plat_assets(&blob, &size)) { reset_all(); seterr("no asset blob linked", 0); return -1; }
    return assets_load(blob, size);
}

const Surface* asset_image(int id)
{
    if (!g_ready || id < 0 || id >= GUI_IMAGE_COUNT || !g_img[id].px) return 0;
    return &g_img[id];
}

int asset_icon(int id, const uint8_t** a8, int* w, int* h)
{
    if (!g_ready || id < 0 || id >= GUI_ICON_COUNT || !g_icon[id].a8) return -1;
    *a8 = g_icon[id].a8;
    *w = g_icon[id].w;
    *h = g_icon[id].h;
    return 0;
}

}   /* namespace gui */
