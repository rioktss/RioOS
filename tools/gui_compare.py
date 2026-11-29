#!/usr/bin/env python3
# MIT License
#
# Copyright (c) 2026 Rio okta kusuma
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files, to deal in the Software
# without restriction, including without limitation the rights to use, copy,
# modify, merge, publish, distribute, sublicense, and/or sell copies of the
# Software, and to permit persons to whom the Software is furnished to do so,
# subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in all
# copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
# SOFTWARE.

"""Developer tool: compare a native GUI screenshot with the reference page rendered by gui_ref_shot.py.

  gui_compare.py ref.png native.png [--out diff.png]

The native screenshot may be the whole 1024x768 frame buffer (the 512x768 viewport is cut out of the middle) or already 512x768.
Prints the mean absolute difference per channel, the share of pixels that differ by more than 40, and the worst cells of a 4x6 grid;
writes a side by side image (reference | native | difference x4) when --out is given.
"""
import argparse
import sys

import numpy as np
from PIL import Image


def load(p):
    im = Image.open(p).convert("RGB")
    if im.size == (1024, 768):
        im = im.crop((256, 0, 768, 768))
    if im.size != (512, 768):
        sys.exit("unexpected size %s of %s" % (im.size, p))
    return im


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ref")
    ap.add_argument("native")
    ap.add_argument("--out")
    a = ap.parse_args()
    r, n = load(a.ref), load(a.native)
    ra, na = np.asarray(r).astype(int), np.asarray(n).astype(int)
    d = np.abs(ra - na)
    print("mean abs diff: %.2f   pixels > 40: %.2f %%" % (d.mean(), 100.0 * (d.max(axis=2) > 40).mean()))
    cells = []
    for gy in range(6):
        for gx in range(4):
            c = d[gy * 128:(gy + 1) * 128, gx * 128:(gx + 1) * 128]
            cells.append((c.mean(), gx, gy))
    cells.sort(reverse=True)
    print("worst cells (x,y of 128px): " + ", ".join("(%d,%d)=%.1f" % (x, y, m) for m, x, y in cells[:4]))
    if a.out:
        out = Image.new("RGB", (512 * 3, 768))
        out.paste(r, (0, 0))
        out.paste(n, (512, 0))
        out.paste(Image.fromarray(np.clip(d * 4, 0, 255).astype("uint8")), (1024, 0))
        out.save(a.out)


main()
