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

"""Build-time conversion of the RioOS V3 reference assets for the native kernel GUI.

Reads the images of the RIOOS_V3 package (1.jpg, dialer.png, messages.png, clock.png, setting.png), rasterises the fonts and
icons the GUI draws with, and writes

    gui/assets/gui_assets.bin     the blob "RIOGUI01" that gui/assets/gui_assets.S links into the kernel
    include/gui/assets_gen.h      the ids (fonts, icons, images) and their names

Nothing here runs when the kernel is built: the generated files are part of the source tree. Run this tool only to regenerate them:

    python3 tools/gen_gui_assets.py --ref "/path/to/RIOOS V3"

Requirements: Python 3, Pillow (with FreeType + Raqm), rsvg-convert, and the font files / MDI svg directory named below
(override with --roboto/--poppins/--mono/--icons). Every missing input is reported by name and the tool exits non-zero.

Blob layout (little endian, all offsets from the start of the blob):
    header   64 bytes: "RIOGUI01", u32 version, u32 total, u32 n_fonts, n_icons, n_images, font_dir, icon_dir, image_dir, u32 sum
    font dir n_fonts * 32 bytes
    icon dir n_icons * 16 bytes (u16 w, u16 h, u32 off, 8 bytes reserved), A8 masks
    image dir n_images * 16 bytes (u16 w, u16 h, u32 off, u32 format: 0 = RGB24 opaque, 1 = premultiplied ARGB32)
    glyphs   16 bytes each, sorted by code point; bitmaps are A8
"""

import argparse
import os
import struct
import subprocess
import sys
import tempfile

from PIL import Image, ImageFont

VP_NUM, VP_DEN = 32, 45          # css px (720 x 1080 logical) -> viewport px (512 x 768)

# ---------------------------------------------------------------------------------------------------------------------------
# what the GUI draws with
# ---------------------------------------------------------------------------------------------------------------------------

DIGITS = "0123456789:.,-+ %*#/"
LETTERS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
ASCII = "".join(chr(c) for c in range(0x20, 0x7F))
EXTRA = "•…°×–—’·"
CS_T = ASCII + EXTRA                 # full text set
CS_U = DIGITS + LETTERS              # large letters (avatars)
CS_D = DIGITS                        # large numerals

# (id name, family, weight, css px, charset)
FONTS = []


def _f(fam, wt, px, cs=CS_T, name=None):
    FONTS.append((name or ("F%d_%d" % (wt, px)), fam, wt, px, cs))


# Roboto: the whole page. phone.css overrides the body font with Roboto, so even the lock screen, the status bar and the loading
# screen are Roboto. The page asks Google Fonts for Roboto 300/400/500/700 only, so the browser maps css weight 200 -> 300 and
# 600 / 900 -> 700; the sizes below already use those weights.
for wt, px in ((300, 38), (400, 10), (500, 11), (700, 11), (400, 12), (500, 12), (400, 13), (500, 13), (400, 14), (500, 14), (400, 15),
               (700, 15), (400, 16), (500, 16), (400, 18), (700, 19), (400, 20), (500, 20), (400, 22), (700, 22), (400, 24), (400, 26),
               (300, 28), (300, 34), (400, 36), (700, 36)):
    _f("roboto", wt, px)
_f("roboto", 300, 44, CS_U)
_f("roboto", 300, 48, CS_D)
_f("roboto", 300, 52, CS_D)
_f("roboto", 300, 76, CS_D)
_f("roboto", 700, 90, CS_D)                # lock screen time (css font-weight 900 -> Roboto 700)
_f("logo", 700, 72, CS_T, "F_LOGO")        # "RioOS" (Paytone One in the page)
_f("mono", 400, 0, ASCII, "F_MONO")        # Terminal app: 8 x 16 cells

# the 18.72 px of the h3 (control centre, alarm dialog) is a fractional css size
FRACTIONAL = {"F700_19": 18.72}

# icons: (id name, mdi file, css size, rotation degrees)
ICONS = [
    ("I_MAGNIFY_24", "magnify", 24, 0), ("I_PHONE_24", "phone", 24, 0), ("I_PHONE_22", "phone", 22, 0), ("I_PHONE_30", "phone", 30, 0),
    ("I_PHONE_30_R135", "phone", 30, 135), ("I_BACKSPACE_24", "backspace", 24, 0), ("I_DIALPAD_24", "dialpad", 24, 0),
    ("I_DIALPAD_26", "dialpad", 26, 0), ("I_HISTORY_24", "history", 24, 0), ("I_CONTACTS_24", "contacts", 24, 0),
    ("I_MICROPHONE_26", "microphone", 26, 0), ("I_VOLUME_HIGH_26", "volume-high", 26, 0), ("I_VOLUME_HIGH_22", "volume-high", 22, 0),
    ("I_VIDEO_26", "video", 26, 0), ("I_VIDEO_24", "video", 24, 0), ("I_VIDEO_22", "video", 22, 0),
    ("I_ACCOUNT_PLUS_26", "account-plus", 26, 0), ("I_PHONE_PAUSED_26", "phone-paused", 26, 0),
    ("I_PHONE_INCOMING_24", "phone-incoming", 24, 0), ("I_PHONE_OUTGOING_24", "phone-outgoing", 24, 0),
    ("I_PHONE_MISSED_24", "phone-missed", 24, 0), ("I_DOTS_VERTICAL_24", "dots-vertical", 24, 0), ("I_PENCIL_28", "pencil", 28, 0),
    ("I_ARROW_LEFT_24", "arrow-left", 24, 0), ("I_EMOTICON_HAPPY_OUTLINE_24", "emoticon-happy-outline", 24, 0),
    ("I_ARROW_UP_24", "arrow-up", 24, 0), ("I_CLOCK_OUTLINE_24", "clock-outline", 24, 0), ("I_ALARM_24", "alarm", 24, 0),
    ("I_TIMER_OUTLINE_24", "timer-outline", 24, 0), ("I_SPEEDOMETER_24", "speedometer", 24, 0), ("I_PLUS_32", "plus", 32, 0),
    ("I_WIFI_22", "wifi", 22, 0), ("I_BLUETOOTH_22", "bluetooth", 22, 0), ("I_PALETTE_22", "palette", 22, 0),
    ("I_BATTERY_22", "battery", 22, 0), ("I_INFORMATION_22", "information", 22, 0), ("I_CHEVRON_RIGHT_24", "chevron-right", 24, 0),
    ("I_MAGNIFY_22", "magnify", 22, 0), ("I_ARROW_LEFT_22", "arrow-left", 22, 0), ("I_CLOSE_24", "close", 24, 0),
    ("I_CONSOLE_LINE_22", "console-line", 22, 0), ("I_POWER_22", "power", 22, 0), ("I_CHIP_22", "chip", 22, 0),
    ("I_MONITOR_22", "monitor", 22, 0),
    # on-screen keyboard
    ("I_SHIFT_24", "arrow-up-bold-outline", 24, 0), ("I_SHIFT_ON_24", "arrow-up-bold", 24, 0), ("I_CAPS_24", "apple-keyboard-caps", 24, 0),
    ("I_ENTER_24", "keyboard-return", 24, 0), ("I_CHEVRON_DOWN_24", "chevron-down", 24, 0), ("I_ARROW_DOWN_24", "arrow-up", 24, 180),
    ("I_ARROW_RIGHT_24", "arrow-left", 24, 180), ("I_KEYBOARD_22", "keyboard-outline", 22, 0),
    # Files
    ("I_FOLDER_24", "folder", 24, 0), ("I_FOLDER_32", "folder", 32, 0), ("I_FOLDER_OPEN_24", "folder-open-outline", 24, 0),
    ("I_FILE_24", "file-document-outline", 24, 0), ("I_FILE_CODE_24", "file-code-outline", 24, 0), ("I_FILE_BIN_24", "file-cog-outline", 24, 0),
    ("I_FILE_IMAGE_24", "file-image-outline", 24, 0), ("I_LINK_24", "link-variant", 24, 0), ("I_TRASH_24", "delete-outline", 24, 0),
    ("I_PENCIL_24", "pencil-outline", 24, 0), ("I_FOLDER_PLUS_24", "folder-plus-outline", 24, 0), ("I_INFO_24", "information-outline", 24, 0),
    ("I_CHECK_24", "check", 24, 0), ("I_HARDDISK_22", "harddisk", 22, 0), ("I_FOLDER_OUTLINE_40", "folder-outline", 40, 0),
    ("I_FILE_40", "file-document-outline", 40, 0),
]

# inline svg drawings of index.html: (id name, svg text, width css, height css)
STATUS_SIGNAL = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 18 12" width="18" height="12"><g fill="#000">'
                 '<rect x="0" y="8" width="3" height="4" rx="0.9"/><rect x="5" y="5.5" width="3" height="6.5" rx="0.9"/>'
                 '<rect x="10" y="3" width="3" height="9" rx="0.9"/><rect x="15" y="0" width="3" height="12" rx="0.9"/></g></svg>')
STATUS_WIFI = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 12" width="16" height="12"><g fill="none" stroke="#000" '
               'stroke-width="1.7" stroke-linecap="round"><path d="M1.4 4.5a9.6 9.6 0 0 1 13.2 0"/><path d="M4 7.3a5.9 5.9 0 0 1 8 0"/>'
               '<circle cx="8" cy="10.1" r="1.5" fill="#000" stroke="none"/></g></svg>')
LOCK_FLASH = ('<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="none" stroke="#000" '
              'stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M12 13v1"/><path d="M17 2a1 1 0 0 1 1 1v4a3 3 0 0 1-.6 '
              '1.8l-.6.8A4 4 0 0 0 16 12v8a2 2 0 0 1-2 2H10a2 2 0 0 1-2-2v-8a4 4 0 0 0-.8-2.4l-.6-.8A3 3 0 0 1 6 7V3a1 1 0 0 1 1-1z"/>'
              '<path d="M6 6h12"/></svg>')
LOCK_CAMERA = ('<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="none" stroke="#000" '
               'stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M13.997 4a2 2 0 0 1 1.76 1.05l.486.9A2 2 0 0 0 '
               '18.003 7H20a2 2 0 0 1 2 2v9a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2V9a2 2 0 0 1 2-2h1.997a2 2 0 0 0 1.759-1.048l.489-.904A2 2 0 0 1 '
               '10.004 4z"/><circle cx="12" cy="13" r="3"/></svg>')
INLINE_ICONS = [("I_STATUS_SIGNAL", STATUS_SIGNAL, 17, 12), ("I_STATUS_WIFI", STATUS_WIFI, 16, 12),
                ("I_LOCK_FLASH", LOCK_FLASH, 24, 24), ("I_LOCK_CAMERA", LOCK_CAMERA, 24, 24)]

# images: (id name, file in the package, kind)
IMAGES = [("IMG_WALLPAPER", "1.jpg", "wallpaper"), ("IMG_APP_PHONE", "dialer.png", "icon"), ("IMG_APP_MESSAGES", "messages.png", "icon"),
          ("IMG_APP_CLOCK", "clock.png", "icon"), ("IMG_APP_SETTINGS", "setting.png", "icon")]
WALL_W, WALL_H = 512, 768
ICON_PX = 64

# ---------------------------------------------------------------------------------------------------------------------------


def die(msg):
    sys.stderr.write("gen_gui_assets: ERROR: %s\n" % msg)
    sys.exit(1)


def vp(css):
    return css * VP_NUM / VP_DEN


class FontSource:
    """One face (family + weight) rasterised at a size; metrics and kerning come from a huge-size layout for exactness."""

    BIG = 2048

    def __init__(self, path, weight, wdth=True):
        self.path = path
        self.weight = weight
        self.wdth = wdth
        self._cache = {}
        self.big = self._open(self.BIG, ImageFont.Layout.RAQM)
        self.kern_cache = {}

    def _open(self, size, layout):
        f = ImageFont.truetype(self.path, size, layout_engine=layout)
        try:
            axes = f.get_variation_axes()
        except Exception:
            axes = []
        if axes:
            vals = []
            for a in axes:
                nm = a["name"]
                nm = nm.decode() if isinstance(nm, bytes) else nm
                if nm.lower().startswith("weight"):
                    vals.append(min(max(self.weight, a["minimum"]), a["maximum"]))
                else:
                    vals.append(a["default"])
            f.set_variation_by_axes(vals)
        return f

    def font(self, size):
        key = round(size * 1000)
        if key not in self._cache:
            self._cache[key] = self._open(size, ImageFont.Layout.BASIC)
        return self._cache[key]

    def adv_em(self, ch):
        return self.big.getlength(ch) / self.BIG

    def kern_em(self, a, b):
        key = (a, b)
        if key not in self.kern_cache:
            self.kern_cache[key] = (self.big.getlength(a + b) - self.big.getlength(a) - self.big.getlength(b)) / self.BIG
        return self.kern_cache[key]

    def metrics_em(self):
        asc, desc = self.big.getmetrics()
        return asc / self.BIG, desc / self.BIG


SS = 8  # supersampling of the glyph rasteriser


def raster_glyph(src, size, ch):
    """A8 bitmap of one glyph at integer pixel origin: returns (w, h, bx, by, bytes); bx/by = top-left relative to origin
    (x right, y down, origin = baseline start). Unhinted coverage: rendered at SS times the size and box filtered."""
    f = src.font(size * SS)
    try:
        mask, off = f.getmask2(ch, mode="L", anchor="ls")
    except Exception:
        return None
    w, h = mask.size
    if w == 0 or h == 0:
        return (0, 0, 0, 0, b"")
    im = Image.frombytes("L", (w, h), bytes(mask))
    ox, oy = off
    x0 = ox // SS
    y0 = oy // SS
    x1 = -((-(ox + w)) // SS)
    y1 = -((-(oy + h)) // SS)
    canvas = Image.new("L", ((x1 - x0) * SS, (y1 - y0) * SS), 0)
    canvas.paste(im, (ox - x0 * SS, oy - y0 * SS))
    small = canvas.resize((x1 - x0, y1 - y0), Image.BOX)
    return (x1 - x0, y1 - y0, x0, y0, small.tobytes())


def build_fonts(args, blob_fonts):
    faces = {}
    paths = {"roboto": (args.roboto, True), "logo": (args.poppins, False), "mono": (args.mono, False)}
    for fam, (p, _) in paths.items():
        if not os.path.isfile(p):
            die("missing font file for '%s': %s" % (fam, p))
    for name, fam, wt, css, cs in FONTS:
        key = (fam, wt)
        if key not in faces:
            faces[key] = FontSource(paths[fam][0], wt)
        src = faces[key]
        if fam == "mono":
            size = 13.29                      # advance 8.0 px
        else:
            size = vp(FRACTIONAL.get(name, css))
        asc_em, desc_em = src.metrics_em()
        glyphs = []
        for ch in cs:
            r = raster_glyph(src, size, ch)
            if r is None:
                die("font %s: cannot rasterise U+%04X" % (name, ord(ch)))
            w, h, bx, by, data = r
            adv = src.adv_em(ch) * size
            if fam == "mono":
                adv = 8.0
            glyphs.append((ord(ch), int(round(adv * 64)), bx, by, w, h, data))
        kerns = []
        if fam != "mono":
            ks = [c for c in cs if ord(c) < 0x7F]
            for a in ks:
                for b in ks:
                    k = src.kern_em(a, b)
                    q = int(round(k * size * 64))
                    if q != 0:
                        kerns.append((ord(a), ord(b), q))
        blob_fonts.append({"name": name, "size_q6": int(round(size * 64)), "weight": wt, "asc": int(round(asc_em * size * 64)),
                           "desc": int(round(desc_em * size * 64)), "glyphs": glyphs, "kerns": kerns})


def run_rsvg(svg_text, w, h):
    with tempfile.TemporaryDirectory() as td:
        sp = os.path.join(td, "i.svg")
        pp = os.path.join(td, "i.png")
        with open(sp, "w") as fh:
            fh.write(svg_text)
        r = subprocess.run(["rsvg-convert", "-w", str(w), "-h", str(h), "-f", "png", "-o", pp, sp], capture_output=True)
        if r.returncode != 0:
            die("rsvg-convert failed: %s" % r.stderr.decode(errors="replace"))
        im = Image.open(pp).convert("RGBA")
        return im.getchannel("A")


def build_icons(args, out):
    if not os.path.isdir(args.icons):
        die("missing MDI svg directory: %s" % args.icons)
    for name, mdi, css, rot in ICONS:
        p = os.path.join(args.icons, mdi + ".svg")
        if not os.path.isfile(p):
            die("icon %s: missing %s" % (name, p))
        txt = open(p).read()
        i = txt.index("<path")
        j = txt.index("/>", i) + 2
        path = txt[i:j]
        inner = path if rot == 0 else '<g transform="rotate(%d 12 12)">%s</g>' % (rot, path)
        svg = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" width="24" height="24">%s</svg>' % inner
        px = int(round(vp(css)))
        a = run_rsvg(svg, px, px)
        out.append({"name": name, "w": px, "h": px, "data": a.tobytes()})
    for name, svg, cw, ch in INLINE_ICONS:
        w = int(round(vp(cw)))
        h = int(round(vp(ch)))
        a = run_rsvg(svg, w, h)
        out.append({"name": name, "w": w, "h": h, "data": a.tobytes()})


def premul_rgba(im):
    px = im.convert("RGBA")
    data = bytearray()
    for (r, g, b, a) in px.getdata():
        r = (r * a + 127) // 255
        g = (g * a + 127) // 255
        b = (b * a + 127) // 255
        data += struct.pack("<I", (a << 24) | (r << 16) | (g << 8) | b)
    return bytes(data)


def build_images(args, out):
    for name, fname, kind in IMAGES:
        p = os.path.join(args.ref, fname)
        if not os.path.isfile(p):
            die("image %s: missing %s" % (name, p))
        im = Image.open(p)
        if kind == "wallpaper":
            im = im.convert("RGB")
            sw, sh = im.size
            s = WALL_W / sw                         # background-size: cover, position center
            if sh * s < WALL_H:
                s = WALL_H / sh
            vw, vh = WALL_W / s, WALL_H / s
            x0, y0 = (sw - vw) / 2, (sh - vh) / 2
            im = im.resize((WALL_W, WALL_H), Image.LANCZOS, box=(x0, y0, x0 + vw, y0 + vh))
            out.append({"name": name, "w": WALL_W, "h": WALL_H, "fmt": 0, "data": im.tobytes()})
        else:
            im = im.convert("RGBA")
            # resize premultiplied to avoid dark fringes
            pm = Image.new("RGBA", im.size)
            src = im.load()
            dst = pm.load()
            for y in range(im.size[1]):
                for x in range(im.size[0]):
                    r, g, b, a = src[x, y]
                    dst[x, y] = ((r * a + 127) // 255, (g * a + 127) // 255, (b * a + 127) // 255, a)
            pm = pm.resize((ICON_PX, ICON_PX), Image.LANCZOS)
            data = bytearray()
            raw = pm.tobytes()
            for i in range(0, len(raw), 4):
                r, g, b, a = raw[i], raw[i + 1], raw[i + 2], raw[i + 3]
                r, g, b = min(r, a), min(g, a), min(b, a)
                data += struct.pack("<I", (a << 24) | (r << 16) | (g << 8) | b)
            out.append({"name": name, "w": ICON_PX, "h": ICON_PX, "fmt": 1, "data": bytes(data)})


def align(buf, n):
    while len(buf) % n:
        buf.append(0)


def pack_blob(fonts, icons, images):
    hdr_size = 64
    buf = bytearray(hdr_size)
    # reserve directories
    font_dir = len(buf)
    buf += bytes(32 * len(fonts))
    icon_dir = len(buf)
    buf += bytes(16 * len(icons))
    image_dir = len(buf)
    buf += bytes(16 * len(images))
    align(buf, 16)
    font_entries = []
    for f in fonts:
        glyphs = sorted(f["glyphs"], key=lambda g: g[0])
        gtab = bytearray()
        bitmaps = []
        # bitmaps first (their offsets are needed by the glyph records)
        align(buf, 4)
        bm_base = len(buf)
        offs = []
        cur = 0
        for g in glyphs:
            offs.append(bm_base + cur)
            cur += len(g[6])
        for g in glyphs:
            buf += g[6]
        align(buf, 4)
        glyph_off = len(buf)
        for g, off in zip(glyphs, offs):
            cp, adv, bx, by, w, h, data = g
            buf += struct.pack("<HHhhHHI", cp, adv, bx, by, w, h, off if len(data) else 0)
        kern_off = len(buf)
        for (a, b, k) in sorted(f["kerns"]):
            buf += struct.pack("<HHh", a, b, k)
        align(buf, 4)
        font_entries.append(struct.pack("<IIIIHHhhhH", glyph_off, len(glyphs), kern_off, len(f["kerns"]), f["size_q6"], f["weight"],
                                        f["asc"], f["desc"], 0, 0) + bytes(4))
    icon_entries = []
    for ic in icons:
        align(buf, 4)
        off = len(buf)
        buf += ic["data"]
        icon_entries.append(struct.pack("<HHI", ic["w"], ic["h"], off) + bytes(8))
    image_entries = []
    for im in images:
        align(buf, 4)
        off = len(buf)
        buf += im["data"]
        image_entries.append(struct.pack("<HHII", im["w"], im["h"], off, im["fmt"]) + bytes(4))
    align(buf, 16)
    for i, e in enumerate(font_entries):
        assert len(e) == 32, len(e)
        buf[font_dir + 32 * i:font_dir + 32 * i + 32] = e
    for i, e in enumerate(icon_entries):
        assert len(e) == 16
        buf[icon_dir + 16 * i:icon_dir + 16 * i + 16] = e
    for i, e in enumerate(image_entries):
        assert len(e) == 16
        buf[image_dir + 16 * i:image_dir + 16 * i + 16] = e
    total = len(buf)
    # checksum: sum of all 32 bit little endian words after the header
    s = 0
    for i in range(hdr_size, total, 4):
        s = (s + struct.unpack_from("<I", buf, i)[0]) & 0xFFFFFFFF
    hdr = b"RIOGUI01" + struct.pack("<IIIIIIIII", 1, total, len(fonts), len(icons), len(images), font_dir, icon_dir, image_dir, s)
    hdr += bytes(hdr_size - len(hdr))
    buf[0:hdr_size] = hdr
    return bytes(buf)


LICENSE_C = [
    '/*',
    ' * MIT License',
    ' *',
    ' * Copyright (c) 2026 Rio okta kusuma',
    ' *',
    ' * Permission is hereby granted, free of charge, to any person obtaining a copy',
    ' * of this software and associated documentation files, to deal in the Software',
    ' * without restriction, including without limitation the rights to use, copy,',
    ' * modify, merge, publish, distribute, sublicense, and/or sell copies of the',
    ' * Software, and to permit persons to whom the Software is furnished to do so,',
    ' * subject to the following conditions:',
    ' *',
    ' * The above copyright notice and this permission notice shall be included in all',
    ' * copies or substantial portions of the Software.',
    ' *',
    ' * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR',
    ' * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,',
    ' * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE',
    ' * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER',
    ' * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,',
    ' * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE',
    ' * SOFTWARE.',
    ' */',
]


def write_header(path, fonts, icons, images):
    lines = list(LICENSE_C)
    lines.append("")
    lines.append("/* Generated by tools/gen_gui_assets.py - do not edit. */")
    lines.append("#ifndef RIOOS_GUI_ASSETS_GEN_H")
    lines.append("#define RIOOS_GUI_ASSETS_GEN_H")
    lines.append("")
    lines.append("namespace gui {")
    lines.append("")
    lines.append("enum GuiFontId")
    lines.append("{")
    for f in fonts:
        lines.append("    %s," % f["name"])
    lines.append("    GUI_FONT_COUNT")
    lines.append("};")
    lines.append("")
    lines.append("enum GuiIconId")
    lines.append("{")
    for i in icons:
        lines.append("    %s," % i["name"])
    lines.append("    GUI_ICON_COUNT")
    lines.append("};")
    lines.append("")
    lines.append("enum GuiImageId")
    lines.append("{")
    for i in images:
        lines.append("    %s," % i["name"])
    lines.append("    GUI_IMAGE_COUNT")
    lines.append("};")
    lines.append("")
    for tname, items in (("font", fonts), ("icon", icons), ("image", images)):
        lines.append("static const char* const k_gui_%s_names[] =" % tname)
        lines.append("{")
        for it in items:
            lines.append('    "%s",' % it["name"])
        lines.append("    0")
        lines.append("};")
        lines.append("")
    lines.append("}   /* namespace gui */")
    lines.append("")
    lines.append("#endif")
    lines.append("")
    open(path, "w").write("\n".join(lines))


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ap = argparse.ArgumentParser()
    ap.add_argument("--ref", default=os.environ.get("RIOOS_V3_DIR", os.path.join(root, "..", "RIOOS V3")), help="the RIOOS V3 package folder")
    ap.add_argument("--roboto", default="/usr/share/fonts/truetype/google-fonts/ofl/roboto/Roboto[wdth,wght].ttf")
    ap.add_argument("--poppins", default="/usr/share/fonts/truetype/google-fonts/Poppins-Bold.ttf")
    ap.add_argument("--mono", default="/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf")
    ap.add_argument("--icons", default="/usr/local/lib/python3.13/dist-packages/material/templates/.icons/material")
    ap.add_argument("--out-bin", default=os.path.join(root, "gui", "assets", "gui_assets.bin"))
    ap.add_argument("--out-hdr", default=os.path.join(root, "include", "gui", "assets_gen.h"))
    args = ap.parse_args()
    if not os.path.isdir(args.ref):
        die("missing the RIOOS V3 package folder: %s" % args.ref)
    fonts, icons, images = [], [], []
    build_fonts(args, fonts)
    build_icons(args, icons)
    build_images(args, images)
    blob = pack_blob(fonts, icons, images)
    os.makedirs(os.path.dirname(args.out_bin), exist_ok=True)
    os.makedirs(os.path.dirname(args.out_hdr), exist_ok=True)
    open(args.out_bin, "wb").write(blob)
    write_header(args.out_hdr, fonts, icons, images)
    print("fonts %d icons %d images %d -> %d bytes" % (len(fonts), len(icons), len(images), len(blob)))


if __name__ == "__main__":
    main()
