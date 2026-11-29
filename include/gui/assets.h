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

#ifndef RIOOS_GUI_ASSETS_H
#define RIOOS_GUI_ASSETS_H

#include "types.h"
#include "gui/gfx.h"
#include "gui/font.h"
#include "gui/assets_gen.h"

/*
 * The asset blob "RIOGUI01" (fonts, icon masks, images of the RioOS V3 package) built by tools/gen_gui_assets.py and linked into the
 * kernel (gui/assets/gui_assets.S). assets_load validates the whole blob (header, directories, every glyph and bitmap range, the
 * checksum) before anything is used, so a damaged blob is reported instead of read out of bounds.
 */

namespace gui {

/* 0 on success; otherwise -1 and assets_error() names the problem (including the id name of a missing / damaged asset) */
int assets_load(const void* blob, unsigned long size);
/* load the blob the platform provides (plat_assets) */
int assets_init();
void assets_shutdown();
int assets_ready();
const char* assets_error();

/* image (premultiplied ARGB, opaque flag set for the wallpaper) or 0 */
const Surface* asset_image(int id);
/* icon mask (A8) of a GuiIconId: 0 on success */
int asset_icon(int id, const uint8_t** a8, int* w, int* h);

}   /* namespace gui */

#endif
