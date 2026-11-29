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

#include "gui/font.h"
#include "gui/assets.h"

namespace gui {

/* the table is filled by assets_load (image.cpp) */
Font g_fonts[GUI_FONT_COUNT];
int g_fonts_ready;

const Font* font_get(int id)
{
    if (!g_fonts_ready || id < 0 || id >= GUI_FONT_COUNT) return 0;
    return &g_fonts[id];
}

static const Glyph* find_glyph(const Font* f, unsigned cp)
{
    int lo = 0, hi = f->nglyphs - 1;
    while (lo <= hi)
    {
        int mid = (lo + hi) >> 1;
        unsigned c = f->glyphs[mid].cp;
        if (c == cp) return &f->glyphs[mid];
        if (c < cp) lo = mid + 1; else hi = mid - 1;
    }
    return 0;
}

const Glyph* font_glyph(const Font* f, unsigned cp)
{
    if (!f) return 0;
    const Glyph* g = cp < 128 ? f->ascii[cp] : (cp < 0x10000 ? find_glyph(f, cp) : 0);
    if (g) return g;
    return f->ascii['?'];
}

int font_kern(const Font* f, unsigned a, unsigned b)
{
    if (!f || !f->nkerns || a >= 0x10000 || b >= 0x10000) return 0;
    unsigned key = (a << 16) | b;
    int lo = 0, hi = f->nkerns - 1;
    while (lo <= hi)
    {
        int mid = (lo + hi) >> 1;
        unsigned k = ((unsigned)f->kerns[mid].a << 16) | f->kerns[mid].b;
        if (k == key) return f->kerns[mid].k;
        if (k < key) lo = mid + 1; else hi = mid - 1;
    }
    return 0;
}

unsigned utf8_next(const char** sp)
{
    const unsigned char* s = (const unsigned char*)*sp;
    unsigned c = s[0];
    if (c == 0) return 0;
    if (c < 0x80)
    {
        *sp += 1;
        return c;
    }
    int n;
    unsigned cp, minv;
    if ((c & 0xE0) == 0xC0) { n = 1; cp = c & 0x1F; minv = 0x80; }
    else if ((c & 0xF0) == 0xE0) { n = 2; cp = c & 0x0F; minv = 0x800; }
    else if ((c & 0xF8) == 0xF0) { n = 3; cp = c & 0x07; minv = 0x10000; }
    else
    {
        *sp += 1;
        return 0xFFFD;
    }
    for (int i = 1; i <= n; ++i)
    {
        if ((s[i] & 0xC0) != 0x80)
        {
            *sp += i;
            return 0xFFFD;
        }
        cp = (cp << 6) | (s[i] & 0x3F);
    }
    *sp += n + 1;
    if (cp < minv || cp > 0x10FFFF || (cp >= 0xD800 && cp < 0xE000)) return 0xFFFD;
    return cp;
}

}   /* namespace gui */
