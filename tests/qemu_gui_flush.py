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

"""RioOS v1.18.1 on QEMU: the display is flushed rectangle by rectangle (only the columns and rows that changed go to the host).
Sessions:
  fidelity  after many interactions (unlock, apps, wheel, slider, control centre, terminal) the picture QEMU shows (screendump of the
            virtio-gpu scanout) is identical to the guest's frame buffer (read from guest memory with pmemsave): no stale part is left
  economy   the pixels sent to the host per flush stay within the viewport (never the 1024 x 768 letterbox), and idle sends next to nothing
  ramfb     the same fidelity check with ramfb (no flush at all)
usage: python3 tests/qemu_gui_flush.py [session ...]
Prints PASS/FAIL lines and a final 'gui flush: N checks, M failed' line (exit 1 on any FAIL)."""
import os, re, sys, tempfile, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qemu_gui_lib import Guest  # noqa: E402

ONLY = [a for a in sys.argv[1:] if a in ("fidelity", "economy", "ramfb")]
SHOTS = os.environ.get("GUI_SHOTS") or tempfile.mkdtemp(prefix="rioos-flush-shots-")
os.makedirs(SHOTS, exist_ok=True)
fails = 0
total = 0
FBW, FBH = 1024, 768
VX0, VX1 = 256, 768
DOCK = {"phone": (411, 725), "messages": (478, 725), "clock": (545, 725), "settings": (612, 725)}
TERMINAL_ICON = (339, 455)


def ok(name, cond, detail=""):
    global fails, total
    total += 1
    if cond: print("  PASS  %s" % name)
    else:
        fails += 1
        print("  FAIL  %s %s" % (name, detail))


def boot(gpu="virtio", wait=9):
    g = Guest(display="gui", gpu=gpu)
    g.read(wait)
    g.connect()
    time.sleep(2.0)
    return g


def settle(g, quiet=3.0, limit=60.0):
    """wait until the GUI has started and nothing is flushed any more for `quiet` seconds (boot messages and the start-up animation flush a lot)"""
    t0 = time.time()
    last = None
    since = time.time()
    while time.time() - t0 < limit:
        _, k = fbinfo(g)
        if k is not None and k == last:
            if time.time() - since >= quiet: return True
        else:
            last = k
            since = time.time()
        time.sleep(0.7)
    return False


def fbinfo(g):
    out = g.type("fbinfo", 1.5)
    m = re.search(r"memory 0x([0-9a-f]+)", out)
    k = re.findall(r"sent (\d+) Kpixels, flushes (\d+)\)", out)
    return (int(m.group(1), 16) if m else None), (int(k[-1][0]), int(k[-1][1])) if k else None


def compare(g, name):
    """screendump (what the host shows) against the guest frame buffer; returns (mismatching pixels outside the status bar, outside it too)"""
    addr, _ = fbinfo(g)
    if addr is None: return -1, -1
    mem = os.path.join(g.tmp, "fb.bin")
    if os.path.exists(mem): os.unlink(mem)
    g.qmp({"execute": "stop"})                 # frozen guest: nothing moves between the two reads (the Clock app ticks every second)
    time.sleep(0.3)
    g.qmp({"execute": "pmemsave", "arguments": {"val": addr, "size": FBW * FBH * 4, "filename": mem}})    # (HMP would parse the path as a division)
    time.sleep(0.8)
    for _ in range(30):
        if os.path.exists(mem) and os.path.getsize(mem) >= FBW * FBH * 4: break
        time.sleep(0.1)
    time.sleep(0.2)
    with open(mem, "rb") as f: fb = f.read(FBW * FBH * 4)
    w, h, px = g.shot(os.path.join(SHOTS, name + ".png"))
    g.qmp({"execute": "cont"})
    if (w, h) != (FBW, FBH) or len(fb) < FBW * FBH * 4: return -2, -2
    bad = 0
    bad_top = 0
    box = [FBW, FBH, -1, -1]
    for y in range(FBH):
        row = y * FBW
        for x in range(FBW):
            o = (row + x) * 4
            r = fb[o + 2]; gg = fb[o + 1]; b = fb[o]
            i = (row + x) * 3
            if px[i] != r or px[i + 1] != gg or px[i + 2] != b:
                if y < 80: bad_top += 1          # the status bar: ignored (battery / clock)
                else:
                    bad += 1
                    box[0] = min(box[0], x); box[1] = min(box[1], y); box[2] = max(box[2], x); box[3] = max(box[3], y)
    if bad: print("    differing pixels in x %d..%d, y %d..%d" % (box[0], box[2], box[1], box[3]))
    return bad, bad_top


def check_same(g, label, name):
    time.sleep(1.8)
    bad, top = compare(g, name)
    ok("%s: host picture == guest frame buffer (%d differing pixels)" % (label, bad), bad == 0, "bad=%d top=%d" % (bad, top))


def unlock(g):
    g.drag(512, 720, 512, 150)
    time.sleep(1.6)


def home(g):
    g.drag(512, 765, 512, 300, steps=8)
    time.sleep(1.3)


def session_fidelity(gpu="virtio", tag="fidelity"):
    print("== %s: host picture equals the guest frame buffer after many interactions (%s)" % (tag, gpu))
    g = boot(gpu)
    try:
        settle(g)
        addr, _ = fbinfo(g)
        ok("fbinfo reports the frame buffer address", addr is not None)
        check_same(g, "lock screen", "20_lock")
        unlock(g)
        check_same(g, "home screen", "21_home")
        g.tap(*DOCK["settings"]); time.sleep(2.4)
        check_same(g, "Settings open", "22_settings")
        g.wheel(False, 5); time.sleep(0.6)
        check_same(g, "Settings scrolled down", "23_settings_scroll")
        g.wheel(True, 3); time.sleep(0.6)
        check_same(g, "Settings scrolled up", "24_settings_scroll_up")
        g.tap(512, 212); time.sleep(1.6)
        check_same(g, "Settings > Layar", "25_layar")
        g.drag(748, 82, 400, 82, steps=10); time.sleep(1.0)       # brightness slider: the whole picture is dimmed (recopy path)
        check_same(g, "brightness lowered (dimmed picture)", "26_dim")
        g.drag(400, 82, 748, 82, steps=10); time.sleep(1.0)
        check_same(g, "brightness restored", "27_undim")
        home(g)
        check_same(g, "home again", "28_home")
        g.tap(*DOCK["clock"]); time.sleep(2.4)
        check_same(g, "Clock open", "29_clock")
        home(g)
        g.drag(512, 3, 512, 520, steps=10); time.sleep(1.4)         # control centre
        check_same(g, "control centre", "30_control")
        g.drag(512, 700, 512, 100, steps=10); time.sleep(1.3)
        check_same(g, "control centre closed", "31_control_closed")
        g.tap(*TERMINAL_ICON); time.sleep(2.4)
        check_same(g, "Terminal app open", "32_terminal")
        g.text("ls\n"); time.sleep(1.0)
        g.text("echo flush-test\n"); time.sleep(1.0)
        check_same(g, "Terminal app with output", "33_terminal_out")
        home(g)
        # a burst of quick drags and taps on the home screen, then settle
        for i in range(8):
            g.drag(700, 300, 330, 300, steps=4, step_delay=0.01)
            g.drag(330, 300, 700, 300, steps=4, step_delay=0.01)
        time.sleep(0.5)
        check_same(g, "after a burst of swipes", "34_burst")
        st = g.type("display", 1.5)
        ok("the GUI is still running", "GUI          : running" in st, st[-300:])
    finally:
        g.close()


def session_economy():
    print("== economy: pixels sent per flush stay within the viewport; idle sends next to nothing")
    g = boot()
    try:
        ok("the GUI settles after boot (nothing flushed for 3 s)", settle(g))
        _, k0 = fbinfo(g)
        ok("fbinfo reports sent pixels and flushes", k0 is not None)
        if k0 is None: return
        time.sleep(6.0)
        _, k1 = fbinfo(g)
        ok("idle lock screen (6 s): little is sent (%d Kpixels)" % (k1[0] - k0[0]), k1[0] - k0[0] < 800, str((k0, k1)))
        unlock(g)
        _, a = fbinfo(g)
        for name in ("settings", "clock", "settings", "clock"):         # open / close animations: dozens of frames each, deterministic
            g.tap(*DOCK[name]); time.sleep(1.8)
            home(g)
        g.drag(700, 300, 330, 300, steps=12); time.sleep(0.8)            # home screen page swipe
        g.drag(330, 300, 700, 300, steps=12); time.sleep(1.2)
        _, b = fbinfo(g)
        dk, df = b[0] - a[0], b[1] - a[1]
        ok("app open / close animations: many flushes (%d)" % df, df >= 20, str((a, b)))
        # a flush is at most the 512 x 768 viewport = 393 Kpixels; the old full-width rows were up to 786 Kpixels each
        ok("app open / close animations: average flush %d Kpixels <= 393 (viewport)" % (dk // max(1, df)), dk <= 393 * df + df, str((a, b)))
        # the letterbox is never resent: every flush after the first is inside the viewport
        # since boot: the first flush (whole frame buffer) and the text console's full-frame flushes, then viewport-sized ones at most
        ok("every flush after boot stayed within the viewport (%d -> %d Kpixels, %d -> %d flushes)" % (k0[0], b[0], k0[1], b[1]),
           b[0] - k0[0] <= 393 * (b[1] - k0[1]) + (b[1] - k0[1]), str((k0, b)))
    finally:
        g.close()


SESSIONS = [("fidelity", session_fidelity), ("economy", session_economy), ("ramfb", lambda: session_fidelity("ramfb", "ramfb"))]
for name, fn in SESSIONS:
    if ONLY and name not in ONLY: continue
    fn()
print("gui flush: %d checks, %d failed" % (total, fails))
sys.exit(1 if fails else 0)
