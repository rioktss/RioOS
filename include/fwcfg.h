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

#ifndef RIOOS_FWCFG_H
#define RIOOS_FWCFG_H

#include "types.h"

/*
 * QEMU fw_cfg, read side only (the ramfb setup in drivers/fb.cpp has its own DMA code).
 * The host hands the guest small settings with  -fw_cfg name=opt/rioos/<key>,string=<value>
 * (run-gui.sh: opt/rioos/display = serial | terminal | gui, opt/rioos/tz = minutes east of UTC).
 */

/* 1 when the machine has a QEMU fw_cfg device ("QEMU" signature) */
int fwcfg_present();

/* Read the file `name` into out[0..cap-2], NUL terminated; returns the number of bytes stored, -1 when the file does
   not exist or there is no fw_cfg device. Content longer than cap-1 is cut. */
int fwcfg_read_file(const char* name, char* out, int cap);

#endif
