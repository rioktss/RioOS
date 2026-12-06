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

"""RioOS v1.18.0 on QEMU: touch screen (virtio-multitouch). Fingers are fed through QMP exactly like QEMU's GTK window
(Termux:X11, Wayland, a touch laptop) feeds them: one frame per change, every active slot re-sent each time.
Sessions:
  detect  the boot log reports the touch screen; without the device nothing changes and the mouse works
  finger  tap, swipe-to-unlock, drag, first finger only, release with a second finger down, no stuck press, ten fingers
  mixed   mouse and fingers alternate (both device orders): clicks, taps, wheel and drags all keep working
usage: python3 tests/qemu_gui_touch.py [session ...]
Prints PASS/FAIL lines and a final 'gui touch: N checks, M failed' line (exit 1 on any FAIL)."""
import os, random, re, sys, tempfile, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qemu_gui_lib import Guest  # noqa: E402

ONLY = [a for a in sys.argv[1:] if a in ("detect", "finger", "mixed")]
SHOTS = os.environ.get("GUI_SHOTS") or tempfile.mkdtemp(prefix="rioos-touch-shots-")
os.makedirs(SHOTS, exist_ok=True)
fails = 0
total = 0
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


class Shot:
    def __init__(self, g, name):
        self.w, self.h, self.px = g.shot(os.path.join(SHOTS, name + ".png"))

    def at(self, x, y):
        i = (y * self.w + x) * 3
        return self.px[i], self.px[i + 1], self.px[i + 2]

    def differs(self, other, x0=0, y0=0, x1=None, y1=None, thr=12):
        x1 = x1 or self.w; y1 = y1 or self.h
        n = 0
        for y in range(y0, y1, 2):
            for x in range(x0, x1, 2):
                a = self.at(x, y); b = other.at(x, y)
                if abs(a[0] - b[0]) + abs(a[1] - b[1]) + abs(a[2] - b[2]) > thr: n += 1
        return n


def lum(shot, x0, y0, x1, y1):
    n = 0; t = 0
    for y in range(y0, y1, 3):
        for x in range(x0, x1, 3):
            r, g, b = shot.at(x, y)
            t += (r + g + b) / 3.0; n += 1
    return t / n


def boot(touch=True, wait=9, **kw):
    g = Guest(display="gui", touch=touch, **kw)
    g.read(wait)
    g.connect()
    time.sleep(2.0)
    return g


def status(g):
    return g.type("display", 1.5)


def pointer_events(g):
    m = re.search(r"pointer events (\d+)", status(g))
    return int(m.group(1)) if m else -1


def gui_running(g):
    return "GUI          : running" in status(g)


def view(shot, ref):
    return shot.differs(ref, VX0, 0, VX1, 768)


def finger_unlock(g):
    g.touch_drag(512, 720, 512, 150)
    time.sleep(1.6)


def finger_home(g):
    g.touch_drag(512, 765, 512, 300, steps=8)
    time.sleep(1.3)


# ------------------------------------------------------------------------------------------------------------------
def session_detect():
    print("== detect: the touch screen is announced at boot; without it nothing changes")
    g = boot(touch=True)
    try:
        ok("touch screen reported at boot", "VirtIO input: touch screen ready." in g.log, g.log[-500:])
        ok("keyboard and pointer still reported", "VirtIO input: keyboard ready." in g.log and "VirtIO input: tablet/pointer ready." in g.log)
    finally:
        g.close()
    g = boot(touch=False)
    try:
        ok("no touch screen: nothing reported", "touch screen ready" not in g.log)
        ok("no touch screen: pointer reported", "VirtIO input: tablet/pointer ready." in g.log)
        lock = Shot(g, "00_lock_nodev")
        g.drag(512, 720, 512, 150); time.sleep(1.6)
        home = Shot(g, "01_home_nodev")
        ok("no touch screen: mouse unlock works", view(home, lock) > 3000)
    finally:
        g.close()
    g = boot(touch="first")
    try:
        ok("touch screen before the tablet: both reported", "VirtIO input: touch screen ready." in g.log and "VirtIO input: tablet/pointer ready." in g.log)
    finally:
        g.close()


def session_finger():
    print("== finger: fingers drive the GUI (first finger only), no stuck press, ten fingers at once")
    g = boot(touch=True)
    try:
        # no stuck press: after a finger tap on the lock screen a plain mouse move (no button) must not swipe it open
        g.touch_tap(512, 400); time.sleep(1.5)
        lock = Shot(g, "10_lock")
        for i in range(0, 13):
            g.move(512, 720 - 48 * i); time.sleep(0.04)
        time.sleep(1.2)
        hv = Shot(g, "10b_lock_after_hover")
        ok("no stuck press: hovering after a tap does not unlock", view(hv, lock) < 600, str(view(hv, lock)))
        n0 = pointer_events(g)
        # a second finger alone cannot unlock while the first one only rests: finger 0 down, finger 1 swipes
        g.touch_down(300, 300, 0); time.sleep(0.15)
        g.touch_down(512, 720, 1); time.sleep(0.1)
        for i in range(1, 11):
            g.touch_move(512, 720 - (570 * i) // 10, 1); time.sleep(0.03)
        g.touch_up(1); time.sleep(0.1); g.touch_up(0); time.sleep(1.4)
        s = Shot(g, "11_second_finger")
        ok("lock: the second finger's swipe is ignored", view(s, lock) < 600, str(view(s, lock)))
        ok("lock: events of the first finger arrived", pointer_events(g) > n0)
        # swipe up with one finger unlocks
        finger_unlock(g)
        home = Shot(g, "12_home")
        ok("lock: one finger swipe up unlocks", view(home, lock) > 3000)
        # tap = two events (press, release), the Settings icon opens
        n1 = pointer_events(g)
        g.touch_tap(*DOCK["settings"]); time.sleep(2.2)
        n2 = pointer_events(g)
        st = Shot(g, "13_settings")
        ok("tap: press and release arrive", 2 <= n2 - n1 <= 6, "%d" % (n2 - n1))
        ok("tap: the app under the finger opens", view(st, home) > 20000)
        # a plain finger swipe from the bottom edge goes home
        finger_home(g)
        h2 = Shot(g, "14_home_again")
        ok("swipe: bottom edge swipe returns home", view(h2, st) > 20000)
        # a second finger tapping the dock while the first rests on the wallpaper must not open anything
        g.touch_down(300, 250, 0); time.sleep(0.15)
        g.touch_down(*DOCK["settings"], slot=1); time.sleep(0.1)
        g.touch_up(1); time.sleep(0.15); g.touch_up(0); time.sleep(1.4)
        s3 = Shot(g, "15_second_tap")
        ok("tap: a second finger's tap is ignored", view(s3, h2) < 600, str(view(s3, h2)))
        # release of the first finger with the second one still down: the tap on the icon still counts
        g.touch_down(*DOCK["clock"], slot=0); time.sleep(0.12)
        g.touch_down(300, 250, 1); time.sleep(0.1)
        g.touch_up(0); time.sleep(2.2)
        c = Shot(g, "16_clock_second_down")
        ok("tap: release of the first finger counts although another is down", view(c, h2) > 20000)
        g.touch_up(1); time.sleep(0.5)
        c2 = Shot(g, "17_clock_after")
        ok("tap: lifting the other finger changes nothing", view(c2, c) < 600, str(view(c2, c)))
        finger_home(g)
        # a finger drags the brightness slider (Settings > Layar) like the mouse does
        g.touch_tap(*DOCK["settings"]); time.sleep(2.2)
        g.touch_tap(512, 212); time.sleep(1.6)
        a = Shot(g, "18_layar_full_brightness")
        g.touch_drag(748, 82, 400, 82, steps=10); time.sleep(1.0)
        b = Shot(g, "19_layar_dimmed")
        la, lb = lum(a, 300, 300, 700, 700), lum(b, 300, 300, 700, 700)
        ok("drag: a finger drag on the slider dims the screen (%.0f -> %.0f)" % (la, lb), lb < la * 0.75, "%.0f -> %.0f" % (la, lb))
        g.touch_drag(400, 82, 748, 82, steps=10); time.sleep(1.0)
        c = Shot(g, "19b_layar_bright_again")
        lc = lum(c, 300, 300, 700, 700)
        ok("drag: dragging back brightens it again (%.0f)" % lc, lc > lb * 1.25, "%.0f" % lc)
        finger_home(g)
        # ten fingers, random, abrupt (inside the viewport and away from the edge gestures, so no panel is pulled down)
        rnd = random.Random(1812)
        for _ in range(240):
            slot = rnd.randrange(10)
            act = rnd.random()
            if slot not in g.fingers: g.touch_down(rnd.randrange(270, 750), rnd.randrange(120, 630), slot)
            elif act < 0.25: g.touch_up(slot)
            else: g.touch_move(rnd.randrange(270, 750), rnd.randrange(120, 630), slot)
            time.sleep(0.004)
        for slot in list(g.fingers): g.touch_up(slot)
        time.sleep(1.0)
        ok("ten fingers: GUI still running afterwards", gui_running(g))
        # the random taps may have opened an app or a panel: leave them, then a clean tap must behave normally (state machine recovered)
        g.touch_drag(512, 450, 512, 60, steps=8); time.sleep(0.8)
        finger_home(g); finger_home(g)
        base = Shot(g, "21_after_chaos_home")
        g.touch_tap(*DOCK["phone"]); time.sleep(2.2)
        p = Shot(g, "22_phone")
        ok("ten fingers: a clean tap afterwards still opens an app", view(p, base) > 20000, str(view(p, base)))
        out = g.type("mem", 1.0)
        ok("shell stays healthy", "[user@RioOS" in out, out[-200:])
    finally:
        g.close()


def session_mixed():
    for order in ("after", "first"):
        print("== mixed (%s the tablet): mouse and fingers alternate; wheel, drag and clicks keep working" % ("touch device " + order))
        g = boot(touch=("first" if order == "first" else True))
        try:
            lock = Shot(g, "30_lock_" + order)
            g.drag(512, 720, 512, 150); time.sleep(1.6)           # mouse unlock
            home = Shot(g, "31_home_" + order)
            ok("%s: mouse unlock works with the touch screen present" % order, view(home, lock) > 3000)
            g.touch_tap(*DOCK["settings"]); time.sleep(2.2)        # finger opens an app
            st = Shot(g, "32_settings_" + order)
            ok("%s: finger tap opens Settings" % order, view(st, home) > 20000)
            g.drag(512, 765, 512, 300, steps=8); time.sleep(1.3)   # mouse swipe home
            h2 = Shot(g, "33_home_" + order)
            ok("%s: mouse swipe returns home" % order, view(h2, st) > 20000)
            g.tap(*DOCK["clock"]); time.sleep(2.2)                 # mouse click opens an app
            c = Shot(g, "34_clock_" + order)
            ok("%s: mouse click opens Clock" % order, view(c, h2) > 20000)
            finger_home(g)                                         # finger swipe home
            h3 = Shot(g, "35_home_" + order)
            ok("%s: finger swipe returns home" % order, view(h3, c) > 20000)
            # wheel with the touch screen present (the wheel may arrive on the touch device's queue)
            g.touch_tap(*TERMINAL_ICON); time.sleep(2.2)
            g.type("seq 1 120", 3.0)
            t1 = Shot(g, "36_terminal_" + order)
            g.wheel(up=True, n=8); time.sleep(1.2)
            t2 = Shot(g, "37_terminal_wheel_" + order)
            ok("%s: wheel scrolls the Terminal history" % order, t2.differs(t1, VX0, 44, VX1, 700) > 200)
            g.wheel(up=False, n=8); time.sleep(1.0)
            t3 = Shot(g, "38_terminal_wheel_down_" + order)
            ok("%s: wheel back down" % order, t3.differs(t2, VX0, 44, VX1, 700) > 200)
            # mouse press/release pairs are never lost: ten clicks, ten releases (an app opens and closes cleanly each time)
            g.drag(512, 765, 512, 300, steps=8); time.sleep(1.3)
            h4 = Shot(g, "39_home_" + order)
            for _ in range(3):
                g.tap(*DOCK["phone"]); time.sleep(1.6)
                g.touch_drag(512, 765, 512, 300, steps=8); time.sleep(1.2)
                g.tap(*DOCK["messages"]); time.sleep(1.6)
                g.drag(512, 765, 512, 300, steps=8); time.sleep(1.2)
            h5 = Shot(g, "40_home_after_" + order)
            ok("%s: alternating clicks and taps leave the home screen intact" % order, view(h5, h4) < 600, str(view(h5, h4)))
            ok("%s: GUI still running" % order, gui_running(g))
            out = g.type("mem", 1.0)
            ok("%s: shell stays healthy" % order, "[user@RioOS" in out, out[-200:])
        finally:
            g.close()


SESSIONS = [("detect", session_detect), ("finger", session_finger), ("mixed", session_mixed)]

if __name__ == "__main__":
    for name, fn in SESSIONS:
        if ONLY and name not in ONLY: continue
        fn()
    print("screenshots: %s" % SHOTS)
    print("gui touch: %d checks, %d failed" % (total, fails))
    sys.exit(1 if fails else 0)
