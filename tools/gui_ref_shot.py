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

"""Developer tool: render the RioOS V3 reference page (HTML/CSS/JS) in headless Chromium at the native viewport scale
(720x1080 css px at device scale 32/45 = 512x768 pixels) for visual comparison with the native GUI.

  gui_ref_shot.py --ref "/path/RIOOS V3" --out shot.png [--js "code"] [--wait ms] [--measure "css selector"]...

Fonts of the page (Google Fonts) are served from local files: Roboto (300/400/500/700 like the Google css), Poppins Bold (stands in
for Paytone One) and a Material Icons look-alike built from the MDI outlines (tools/build_ref_iconfont.py).
"""
import argparse, base64, json, os, sys
from pathlib import Path
from playwright.sync_api import sync_playwright

ROBOTO = "/usr/share/fonts/truetype/google-fonts/ofl/roboto/Roboto[wdth,wght].ttf"
POPPINS = "/usr/share/fonts/truetype/google-fonts/Poppins-Bold.ttf"


def b64(p):
    return base64.b64encode(open(p, "rb").read()).decode()


def font_css(icons):
    # The page asks Google Fonts for Roboto 300/400/500/700 only (static faces), so the browser maps css weight 200 -> 300 and
    # 600 / 900 -> 700. The same variable font file is registered once per weight, pinned to that weight, to get the same result.
    roboto = b64(ROBOTO)
    faces = "".join("@font-face{font-family:'Roboto';src:url(data:font/ttf;base64,%s) format('truetype');font-weight:%d;font-stretch:100%%;}\n"
                    % (roboto, w) for w in (300, 400, 500, 700))
    return faces + """
@font-face{font-family:'Paytone One';src:url(data:font/ttf;base64,%s) format('truetype');font-weight:100 900;}
@font-face{font-family:'Material Icons';src:url(data:font/ttf;base64,%s) format('truetype');}
.material-icons{font-family:'Material Icons';font-weight:normal;font-style:normal;font-size:24px;line-height:1;letter-spacing:normal;text-transform:none;display:inline-block;white-space:nowrap;word-wrap:normal;direction:ltr;-webkit-font-feature-settings:'liga';font-feature-settings:'liga';-webkit-font-smoothing:antialiased;}
""" % (b64(POPPINS), b64(icons))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ref", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--js", default="")
    ap.add_argument("--wait", type=int, default=1000)
    ap.add_argument("--measure", action="append", default=[])
    ap.add_argument("--icons", default="/home/claude/work/reftools/MaterialIconsMDI.ttf")
    ap.add_argument("--scale", type=float, default=32 / 45)
    ap.add_argument("--time", default="2026-09-11T13:00:00")
    args = ap.parse_args()
    css = font_css(args.icons)
    index = Path(args.ref) / "index.html"
    with sync_playwright() as pw:
        br = pw.chromium.launch()
        ctx = br.new_context(viewport={"width": 720, "height": 1080}, device_scale_factor=args.scale, has_touch=True)
        page = ctx.new_page()
        page.route("**/fonts.googleapis.com/**", lambda r: r.fulfill(status=200, content_type="text/css", body=css))
        page.route("**/placehold.co/**", lambda r: r.fulfill(status=200, content_type="image/svg+xml", body=placeholder(r.request.url)))
        page.add_init_script("Math.random=()=>0.5;")
        page.clock.set_fixed_time(args.time)
        page.goto(index.as_uri())
        # the page loads its faces lazily; make sure every face is really there before anything is measured or shot
        page.evaluate("async () => { await Promise.all([...document.fonts].map(f => f.load().catch(() => 0))); await document.fonts.ready; }")
        page.wait_for_timeout(300)
        if args.js:
            page.evaluate(args.js)
        page.wait_for_timeout(args.wait)
        page.screenshot(path=args.out)
        res = {}
        for sel in args.measure:
            res[sel] = page.evaluate("""s => Array.from(document.querySelectorAll(s)).map(e => {const r=e.getBoundingClientRect();return [Math.round(r.left*100)/100,Math.round(r.top*100)/100,Math.round(r.width*100)/100,Math.round(r.height*100)/100,(e.textContent||"").trim().slice(0,600)]})""", sel)
        if res:
            print(json.dumps(res))
        br.close()


def placeholder(url):
    # placehold.co/55x55/FF9500/FFF?text=C
    import re
    m = re.search(r"/(\d+)x(\d+)/([0-9A-Fa-f]+)/([0-9A-Fa-f]+)\?text=(.)", url)
    if not m:
        return "<svg xmlns='http://www.w3.org/2000/svg' width='55' height='55'/>"
    w, h, bg, fg, t = m.groups()
    return ("<svg xmlns='http://www.w3.org/2000/svg' width='%s' height='%s' viewBox='0 0 %s %s'><rect width='100%%' height='100%%' fill='#%s'/>"
            "<text x='50%%' y='50%%' fill='#%s' font-family='Roboto' font-size='%d' text-anchor='middle' dominant-baseline='central'>%s</text></svg>"
            % (w, h, w, h, bg, fg, int(int(h) * 0.3), t)).encode()


if __name__ == "__main__":
    main()
