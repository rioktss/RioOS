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

"""Developer tool: build a 'Material Icons' look-alike font (ligature name -> MDI outline) so that headless Chromium can render the
RioOS V3 reference page offline with the same icon glyphs the native GUI uses. Output: a .ttf path given on the command line."""
import sys
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.pens.cu2quPen import Cu2QuPen
from fontTools.pens.transformPen import TransformPen
from fontTools.svgLib.path import parse_path
from fontTools.feaLib.builder import addOpenTypeFeaturesFromString
import re, os

MDI = "/usr/local/lib/python3.13/dist-packages/material/templates/.icons/material"
NAMES = {"arrow_back": "arrow-left", "search": "magnify", "call": "phone", "videocam": "video", "volume_up": "volume-high",
         "dialpad": "dialpad", "wifi": "wifi", "timer": "timer-outline", "speed": "speedometer",
         "sentiment_satisfied_alt": "emoticon-happy-outline", "schedule": "clock-outline", "person_add": "account-plus",
         "palette": "palette", "more_vert": "dots-vertical", "mic": "microphone", "info": "information", "history": "history",
         "edit": "pencil", "contacts": "contacts", "chevron_right": "chevron-right", "call_hold": "phone-paused",
         "bluetooth": "bluetooth", "battery_full": "battery", "backspace": "backspace", "arrow_upward": "arrow-up",
         "alarm": "alarm", "add": "plus", "call_made": "phone-outgoing", "call_missed": "phone-missed",
         "call_received": "phone-incoming", "close": "close", "check": "check", "delete": "delete"}
UPM = 1024


def main(out):
    glyph_order = [".notdef", "space"]
    glyphs = {}
    pen = TTGlyphPen(None)
    glyphs[".notdef"] = pen.glyph()
    glyphs["space"] = TTGlyphPen(None).glyph()
    adv = {".notdef": (UPM, 0), "space": (UPM // 4, 0)}
    lig = []
    cmap = {0x20: "space"}
    s = UPM / 24.0
    for lname, mdi in NAMES.items():
        p = os.path.join(MDI, mdi + ".svg")
        if not os.path.isfile(p):
            continue
        txt = open(p).read()
        d = re.search(r'<path d="([^"]+)"', txt).group(1)
        gname = "ic_" + lname
        pen = TTGlyphPen(None)
        tp = TransformPen(Cu2QuPen(pen, 1.0, reverse_direction=True), (s, 0, 0, -s, 0, UPM))
        parse_path(d, tp)
        glyphs[gname] = pen.glyph()
        adv[gname] = (UPM, 0)
        glyph_order.append(gname)
        lig.append((lname, gname))
    # one glyph per letter so that the ligature sequence can be written
    letters = sorted(set("".join(n for n, _ in lig)))
    for ch in letters:
        gn = "ch_" + ("US" if ch == "_" else ch)
        glyph_order.append(gn)
        glyphs[gn] = TTGlyphPen(None).glyph()
        adv[gn] = (0, 0)
        cmap[ord(ch)] = gn
    fb = FontBuilder(UPM, isTTF=True)
    fb.setupGlyphOrder(glyph_order)
    fb.setupCharacterMap(cmap)
    fb.setupGlyf(glyphs)
    fb.setupHorizontalMetrics(adv)
    fb.setupHorizontalHeader(ascent=UPM, descent=0)
    fb.setupNameTable({"familyName": "Material Icons", "styleName": "Regular"})
    fb.setupOS2(sTypoAscender=UPM, sTypoDescender=0, usWinAscent=UPM, usWinDescent=0, sTypoLineGap=0)
    fb.setupPost()
    fea = "languagesystem DFLT dflt;\nfeature liga {\n"
    for lname, gname in sorted(lig, key=lambda t: -len(t[0])):
        seq = " ".join("ch_" + ("US" if c == "_" else c) for c in lname)
        fea += "  sub %s by %s;\n" % (seq, gname)
    fea += "} liga;\n"
    addOpenTypeFeaturesFromString(fb.font, fea)
    fb.save(out)


if __name__ == "__main__":
    main(sys.argv[1])
