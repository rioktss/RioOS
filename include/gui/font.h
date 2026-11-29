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

#ifndef RIOOS_GUI_FONT_H
#define RIOOS_GUI_FONT_H

#include "types.h"
#include "gui/gfx.h"
#include "gui/assets_gen.h"

/*
 * Bitmap fonts of the asset blob (tools/gen_gui_assets.py): A8 glyph bitmaps rasterised at the exact viewport size, unhinted
 * advances and kerning pairs in Q6 pixels. Text is laid out with fixed point only.
 */

namespace gui {

struct Glyph
{
    uint16_t cp;
    uint16_t adv;           /* advance, Q6 px */
    gint16 bx, by;         /* top-left of the bitmap relative to the pen position on the baseline (y down) */
    uint16_t w, h;
    uint32_t off;           /* offset of the A8 bitmap from the start of the blob (0 when empty) */
};

struct Kern
{
    uint16_t a, b;
    gint16 k;              /* Q6 px */
};

struct Font
{
    int size_q6;            /* font size, Q6 viewport px */
    int weight;
    int ascent, descent;    /* hhea metrics, Q6 px */
    const Glyph* glyphs;
    int nglyphs;
    const Kern* kerns;
    int nkerns;
    const uint8_t* base;    /* the blob (glyph bitmaps are addressed from it) */
    const Glyph* ascii[128];
};

/* the font of an id (GuiFontId) or 0 when the assets are not loaded / the id is out of range */
const Font* font_get(int id);
/* glyph of a code point; falls back to '?' and then to nothing (0) */
const Glyph* font_glyph(const Font* f, unsigned cp);
int font_kern(const Font* f, unsigned a, unsigned b);               /* Q6 px */
static inline const uint8_t* glyph_bitmap(const Font* f, const Glyph* g) { return g->off ? f->base + g->off : 0; }

/* next code point of a UTF-8 string (advances *s); malformed sequences give U+FFFD, the terminator is returned as 0 without advancing */
unsigned utf8_next(const char** s);

}   /* namespace gui */

#endif
