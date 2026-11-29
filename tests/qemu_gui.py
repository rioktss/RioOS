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

"""RioOS native GUI on QEMU: boot modes, mode switching (shell commands + Ctrl+Alt+F1/F2), input through the single
dispatcher (virtio and USB), every screen and app, the Terminal app on top of the real shell, fallbacks (ramfb, no display).
Screenshots (PNG) are written to $GUI_SHOTS (default: a temp dir, printed at the end) so they can be looked at.
usage: python3 tests/qemu_gui.py [session ...]     sessions: gui apps modes terminal fallback usb
Prints PASS/FAIL lines and a final 'gui: N checks, M failed' line (exit 1 on any FAIL)."""
import os, re, sys, tempfile, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qemu_gui_lib import Guest, find_qemu, have_user_net, read_ppm  # noqa: E402
import subprocess  # noqa: E402

ONLY = [a for a in sys.argv[1:] if a in ("gui", "apps", "modes", "terminal", "fallback", "usb")]
SHOTS = os.environ.get("GUI_SHOTS") or tempfile.mkdtemp(prefix="rioos-gui-shots-")
os.makedirs(SHOTS, exist_ok=True)
fails = 0
total = 0

VX0, VX1 = 256, 768            # the 512 x 768 viewport inside the 1024 x 768 frame buffer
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

    def count(self, x0, y0, x1, y1, pred):
        n = 0
        for y in range(y0, y1):
            row = self.px[(y * self.w + x0) * 3:(y * self.w + x1) * 3]
            for i in range(0, len(row), 3):
                if pred(row[i], row[i + 1], row[i + 2]): n += 1
        return n

    def bright(self, x0, y0, x1, y1, thr=140):
        return self.count(x0, y0, x1, y1, lambda r, g, b: r > thr or g > thr or b > thr)

    def nonblack(self, x0, y0, x1, y1):
        return self.count(x0, y0, x1, y1, lambda r, g, b: r + g + b > 24)

    def avg(self, x0, y0, x1, y1):
        n = (x1 - x0) * (y1 - y0)
        sr = sg = sb = 0
        for y in range(y0, y1):
            for x in range(x0, x1):
                r, g, b = self.at(x, y)
                sr += r; sg += g; sb += b
        return sr // n, sg // n, sb // n

    def differs(self, other, x0=0, y0=0, x1=None, y1=None, thr=12):
        x1 = x1 or self.w; y1 = y1 or self.h
        n = 0
        for y in range(y0, y1, 2):
            for x in range(x0, x1, 2):
                a = self.at(x, y); b = other.at(x, y)
                if abs(a[0] - b[0]) + abs(a[1] - b[1]) + abs(a[2] - b[2]) > thr: n += 1
        return n


def boot(display="gui", wait=9, **kw):
    g = Guest(display=display, **kw)
    g.read(wait)
    g.connect()
    return g


def status(g):
    out = g.type("display", 1.5)
    return out


def unlock(g):
    g.drag(512, 720, 512, 150)
    time.sleep(1.6)


def go_home(g):
    g.drag(512, 765, 512, 300, steps=8)
    time.sleep(1.3)


def open_dock(g, name):
    g.tap(*DOCK[name]); time.sleep(2.2)


# ------------------------------------------------------------------------------------------------------------------
def session_gui():
    print("== gui: boot straight into the GUI (fw_cfg), lock screen, unlock, home screen, letterboxing")
    g = boot("gui")
    try:
        ok("boot: virtio-gpu framebuffer", "Framebuffer: virtio-gpu is ready (1024x768 XRGB8888)." in g.log)
        ok("boot: no GUI error on the serial console", "cannot start" not in g.log and "Display: switch" not in g.log)
        ok("boot: shell prompt reached", "[user@RioOS" in g.log)
        time.sleep(2.0)
        st = status(g)
        ok("display: mode gui", "Display mode : gui" in st, st[-300:])
        ok("display: GUI running, console headless", "GUI          : running" in st and "model only" in st)
        ok("display: time zone from fw_cfg", "Time zone    : UTC+07:00" in st)
        m = re.search(r"peak (\d+) of (\d+)", st)
        ok("display: shell stack has headroom", bool(m) and int(m.group(1)) < int(m.group(2)) // 2, st[-200:])
        s = Shot(g, "01_lock")
        ok("lock: letterbox bars are black", s.nonblack(0, 0, VX0, 768) == 0 and s.nonblack(VX1, 0, 1024, 768) == 0)
        ok("lock: wallpaper fills the viewport", s.nonblack(VX0, 0, VX1, 768) > 512 * 768 * 0.9)
        ok("lock: clock text is bright", s.bright(400, 100, 620, 180, 200) > 300)
        # the loading screen -> lock screen sequence must have finished by now; keyboard goes to the GUI, not the shell
        g.key("a"); g.key("b"); time.sleep(0.5)
        st2 = status(g)
        ok("input: keys in GUI mode do not reach the shell", "ab" not in st2.split("display")[0] and "Input        : keys " in st2)
        unlock(g)
        s2 = Shot(g, "02_home")
        ok("unlock: swipe up opens the home screen", s2.differs(s, VX0, 0, VX1, 768) > 3000)
        c = s2.avg(330, 372, 348, 380)
        ok("home: orange 'C' icon", c[0] > 200 and 100 < c[1] < 200 and c[2] < 80, str(c))
        ok("home: dock is drawn", s2.nonblack(380, 700, 650, 750) > 4000)
        ok("input: pointer events counted", "pointer events" in status(g))
    finally:
        g.close()


def session_apps():
    print("== apps: Phone, Messages, Clock (4 tabs), Settings, placeholder, Terminal; back to home")
    g = boot("gui")
    try:
        time.sleep(2.0)
        unlock(g)
        home = Shot(g, "10_home")
        shots = {}
        for name in ("phone", "messages", "clock", "settings"):
            open_dock(g, name)
            shots[name] = Shot(g, "11_" + name)
            ok("%s: app opened (differs from home)" % name, shots[name].differs(home, VX0, 0, VX1, 768) > 20000)
            ok("%s: letterbox stays black" % name, shots[name].nonblack(0, 0, VX0, 768) == 0)
            go_home(g)
            back = Shot(g, "12_home_after_" + name)
            ok("%s: swipe up returns to the home screen" % name, back.differs(home, VX0, 100, VX1, 700, 40) < 800)
        ok("phone: green call button", shots["phone"].avg(500, 665, 524, 685)[1] > 140)
        # Phone: type a number on the keypad (taps) and see the display change
        open_dock(g, "phone")
        before = Shot(g, "13_phone_before")
        g.tap(449, 291); g.tap(511, 345); g.tap(574, 399); time.sleep(0.8)
        after = Shot(g, "13_phone_digits")
        ok("phone: keypad taps show digits", after.differs(before, VX0, 40, VX1, 100) > 40)
        go_home(g)
        # Clock tabs
        open_dock(g, "clock")
        c0 = Shot(g, "14_clock_jam")
        g.tap(448, 735); time.sleep(1.0)
        c1 = Shot(g, "14_clock_alarm")
        g.tap(576, 735); time.sleep(1.0)
        c2 = Shot(g, "14_clock_timer")
        g.tap(704, 735); time.sleep(1.0)
        c3 = Shot(g, "14_clock_stopwatch")
        ok("clock: four different pages", c0.differs(c1, VX0, 60, VX1, 700) > 500 and c1.differs(c2, VX0, 60, VX1, 700) > 500 and c2.differs(c3, VX0, 60, VX1, 700) > 500)
        g.tap(551, 177); time.sleep(1.5)                       # Mulai
        c4 = Shot(g, "14_clock_stopwatch_run")
        time.sleep(1.0)
        c5 = Shot(g, "14_clock_stopwatch_run2")
        ok("clock: stopwatch starts and keeps counting", c4.differs(c3, VX0, 80, VX1, 140) > 40 and c5.differs(c4, VX0, 80, VX1, 140) > 40)
        g.tap(473, 177); time.sleep(0.8)                       # Putaran (lap)
        c6 = Shot(g, "14_clock_stopwatch_lap")
        ok("clock: lap is listed", c6.differs(c5, VX0, 220, VX1, 330) > 40)
        go_home(g)
        # Settings page navigation (Sistem page lists the kernel facts)
        open_dock(g, "settings")
        g.tap(512, 365); time.sleep(1.6)
        sy = Shot(g, "15_settings_sistem")
        ok("settings: Sistem page opens", sy.differs(shots["settings"], VX0, 40, VX1, 520) > 500)
        go_home(g)
        # placeholder app
        g.tap(339, 382); time.sleep(2.0)
        ph = Shot(g, "16_placeholder")
        ok("placeholder app opens", ph.differs(home, VX0, 0, VX1, 768) > 20000)
        go_home(g)
        st = status(g)
        ok("apps: GUI still running after all of it", "GUI          : running" in st)
        m = re.search(r"peak (\d+) of (\d+)", st)
        ok("apps: stack peak below half", bool(m) and int(m.group(1)) < int(m.group(2)) // 2, st[-200:])
    finally:
        g.close()


def session_terminal():
    print("== terminal: the Terminal app is the real shell (keyboard in, console cells out), scrollback, serial still works")
    g = boot("gui")
    try:
        time.sleep(2.0)
        unlock(g)
        g.tap(*TERMINAL_ICON); time.sleep(2.2)
        t0 = Shot(g, "20_terminal_open")
        ok("terminal: app shows the console text", t0.bright(VX0, 44, VX1, 400, 140) > 400)
        g.text("echo GUI-TERMINAL-OK\n"); time.sleep(1.5); g.read(0.5)
        ok("terminal: typed command ran in the shell", g.log.count("GUI-TERMINAL-OK") >= 2, g.log[-300:])
        t1 = Shot(g, "21_terminal_echo")
        ok("terminal: new output appears on screen", t1.differs(t0, VX0, 44, VX1, 700) > 200)
        # serial input while the GUI is running
        out = g.type("echo SERIAL-WHILE-GUI", 1.5)
        ok("serial: UART shell keeps working in GUI mode", out.count("SERIAL-WHILE-GUI") >= 1, out[-200:])
        out = g.type("seq 1 120", 3.0)
        t2 = Shot(g, "22_terminal_seq")
        ok("terminal: long output scrolls", t2.differs(t1, VX0, 44, VX1, 700) > 200)
        g.wheel(up=True, n=8); time.sleep(1.2)
        t3 = Shot(g, "23_terminal_scrolled")
        ok("terminal: mouse wheel scrolls back into the history", t3.differs(t2, VX0, 44, VX1, 700) > 200)
        g.key("pgdn"); g.key("pgdn"); g.key("pgdn"); time.sleep(1.0)
        g.key("pgdn"); g.key("pgdn"); g.key("pgdn"); time.sleep(1.0)
        g.text("x"); time.sleep(0.8)
        t4 = Shot(g, "24_terminal_bottom")
        ok("terminal: typing snaps back to the live screen", t4.differs(t3, VX0, 44, VX1, 700) > 200)
        g.key("backspace"); time.sleep(0.5)
        # arrow key history in the shell through the app
        g.key("up"); time.sleep(0.8)
        t5 = Shot(g, "25_terminal_history_up")
        ok("terminal: arrow up recalls history through the app", t5.differs(t4, VX0, 690, VX1, 730) > 40)
        g.key("down"); time.sleep(0.6)
        # leave the app: the console gets its full size back
        go_home(g)
        geo = status(g)
        m = re.search(r"Console      : (\d+)x(\d+)", geo)
        ok("terminal: closing the app restores the console geometry", bool(m) and int(m.group(1)) > 100, geo[-300:])
        # the Terminal app reports the geometry it set (62 columns)
        g.tap(*TERMINAL_ICON); time.sleep(2.0)
        geo = status(g)
        m = re.search(r"Console      : (\d+)x(\d+)", geo)
        ok("terminal: app window sets a narrower console", bool(m) and int(m.group(1)) < 100, geo[-300:])
        st = status(g)
        ok("terminal: dropped keys none", "dropped keys 0" in st, st[-300:])
    finally:
        g.close()


def session_modes():
    print("== modes: shell commands, Ctrl+Alt+F1/F2, Ctrl+Shift+F1/F2, serial mode, boot in terminal mode, tz")
    g = boot("terminal")
    try:
        st = status(g)
        ok("terminal boot: mode terminal", "Display mode : terminal" in st and "drawn on the frame buffer" in st, st[-300:])
        s = Shot(g, "30_text")
        ok("terminal boot: text on the screen from x=0", s.bright(0, 0, 300, 120, 140) > 200)
        out = g.type("startgui", 3.0)
        ok("startgui: switches to GUI", "display: gui mode" in out, out[-200:])
        time.sleep(1.5)
        s = Shot(g, "31_gui_from_text")
        ok("startgui: letterbox bars black, GUI on screen", s.nonblack(0, 0, VX0, 768) == 0 and s.nonblack(VX0, 0, VX1, 768) > 100000)
        out = g.type("stopgui", 2.0)
        ok("stopgui: back to the terminal", "display: terminal mode" in out, out[-200:])
        s = Shot(g, "32_text_again")
        ok("stopgui: text console repainted with history", s.bright(0, 0, 400, 400, 140) > 400)
        g.key("ctrl-alt-f2"); time.sleep(3.0)
        st = status(g)
        ok("Ctrl+Alt+F2: GUI", "Display mode : gui" in st and "hotkeys 1" in st, st[-300:])
        g.key("ctrl-alt-f1"); time.sleep(1.5)
        st = g.type("display", 1.5)
        ok("Ctrl+Alt+F1: terminal", "Display mode : terminal" in st, st[-300:])
        g.key("ctrl-shift-f2"); time.sleep(3.0)
        st = status(g)
        ok("Ctrl+Shift+F2: GUI", "Display mode : gui" in st, st[-300:])
        g.key("ctrl-shift-f1"); time.sleep(1.5)
        st = g.type("display", 1.5)
        ok("Ctrl+Shift+F1: terminal", "Display mode : terminal" in st, st[-300:])
        g.key("f1"); g.key("f2"); g.key("ctrl-f2"); g.key("alt-f2"); time.sleep(0.8)
        st = g.type("display", 1.5)
        ok("plain F1/F2, Ctrl+F2, Alt+F2 do not switch", "Display mode : terminal" in st, st[-300:])
        # serial only: nothing drawn
        out = g.type("display serial", 1.5)
        s = Shot(g, "33_serial_mode")
        ok("display serial: screen is black", s.nonblack(0, 0, 1024, 768) == 0)
        ok("display serial: UART shell works", "display: serial mode" in out)
        out = g.type("display terminal", 1.5)
        s = Shot(g, "34_text_from_serial")
        ok("display terminal: text back after serial mode", s.bright(0, 0, 400, 400, 140) > 400)
        out = g.type("display bogus", 1.0)
        ok("display: unknown mode is reported", "unknown mode 'bogus'" in out)
        out = g.type("display terminal", 1.0)
        ok("display: already in mode is reported", "already in terminal mode" in out)
        out = g.type("tz +05:30", 1.0)
        ok("tz: set +05:30", "UTC+05:30" in out, out[-150:])
        out = g.type("tz 7", 1.0)
        ok("tz: hours", "UTC+07:00" in out, out[-150:])
        out = g.type("tz -3:30", 1.0)
        ok("tz: negative", "UTC-03:30" in out, out[-150:])
        out = g.type("tz 99:99", 1.0)
        ok("tz: bad value rejected", "usage" in out, out[-150:])
        out = g.type("tz", 1.0)
        ok("tz: shows current", "UTC-03:30" in out, out[-150:])
        # the pointer is ignored in the text console (no crash, no output), wheel scrolls
        g.type("seq 1 150", 2.0)
        s1 = Shot(g, "35_text_seq")
        g.wheel(up=True, n=6); time.sleep(1.0)
        s2 = Shot(g, "36_text_scrolled")
        ok("terminal mode: wheel scrolls the console", s2.differs(s1, 0, 0, 1024, 768) > 500)
        g.tap(300, 300); time.sleep(0.5)
        out = g.type("echo STILL-ALIVE", 1.0)
        ok("terminal mode: pointer clicks are harmless", "STILL-ALIVE" in out)
        # in text mode keys reach the shell through the dispatcher
        g.text("echo FROM-KEYBOARD\n"); time.sleep(1.2); g.read(0.5)
        ok("terminal mode: keyboard types into the shell", g.log.count("FROM-KEYBOARD") >= 2)
        # fastfetch and help mention the new commands
        out = g.type("man display", 1.5)
        ok("man display", "display [status|terminal|gui|serial]" in out, out[-200:])
        out = g.type("help system", 1.5)
        ok("help system lists display", "display [terminal|gui|serial]" in out, out[-200:])
        out = g.type("version", 1.0)
        ok("version 1.15.0", "1.15.0" in out)
        # many switches in a row: no leak / crash
        for _ in range(4):
            g.type("startgui", 2.0); g.type("stopgui", 1.5)
        st = status(g)
        ok("repeated switching leaves a working system", "Display mode : terminal" in st, st[-300:])
        g.type("mem", 1.0)
    finally:
        g.close()


def session_fallback():
    print("== fallback: no display device, ramfb instead of virtio-gpu, unknown fw_cfg value")
    g = boot("gui", gpu=None)
    try:
        ok("no display: boot reaches the shell", "[user@RioOS" in g.log)
        ok("no display: GUI request is refused with a reason", "cannot start gui mode: no display" in g.log, g.log[-600:])
        out = g.type("echo STILL-SERIAL", 1.0)
        ok("no display: serial shell works", "STILL-SERIAL" in out)
        out = g.type("startgui", 1.5)
        ok("no display: startgui says why", "no display" in out, out[-200:])
        out = g.type("display", 1.5)
        ok("no display: status", "Display mode : serial" in out and "none (UART only)" in out, out[-300:])
    finally:
        g.close()
    g = boot("gui", gpu="ramfb")
    try:
        time.sleep(2.0)
        st = status(g)
        ok("ramfb: GUI runs on ramfb", "Display mode : gui" in st and "ramfb 1024x768" in st, st[-300:])
        s = Shot(g, "40_ramfb_lock")
        ok("ramfb: lock screen visible", s.nonblack(VX0, 0, VX1, 768) > 512 * 768 * 0.9)
    finally:
        g.close()
    g = boot("sideways", gpu="virtio")
    try:
        ok("fw_cfg: unknown value is ignored with a message", "ignoring unknown opt/rioos/display value 'sideways'" in g.log, g.log[-500:])
        st = status(g)
        ok("fw_cfg: stays in terminal mode", "Display mode : terminal" in st, st[-300:])
    finally:
        g.close()
    g = boot(None, gpu="virtio", fwcfg=False)
    try:
        st = status(g)
        ok("no fw_cfg item: default is the text terminal (as before)", "Display mode : terminal" in st, st[-300:])
    finally:
        g.close()
    g = boot("serial", gpu="virtio")
    try:
        st = status(g)
        ok("fw_cfg serial: nothing drawn, UART works", "Display mode : serial" in st, st[-300:])
        s = Shot(g, "41_serial_boot")
        ok("fw_cfg serial: screen black", s.nonblack(0, 0, 1024, 768) == 0)
    finally:
        g.close()


def session_usb():
    print("== usb: the same dispatcher serves USB keyboard + tablet (no virtio input devices at all)")
    if "qemu-xhci" not in subprocess.run([find_qemu(), "-device", "help"], capture_output=True, text=True).stdout:
        print("SKIP  usb: this QEMU lacks qemu-xhci")
        return
    g = boot("gui", devices=False, extra=["-device", "qemu-xhci,id=xhci", "-device", "usb-kbd,bus=xhci.0", "-device", "usb-tablet,bus=xhci.0"], wait=11)
    try:
        time.sleep(2.0)
        ok("usb: keyboard and tablet found", "USB" in g.log)
        s = Shot(g, "50_usb_lock")
        unlock(g)
        s2 = Shot(g, "51_usb_home")
        ok("usb: tablet swipe unlocks", s2.differs(s, VX0, 0, VX1, 768) > 3000)
        g.key("ctrl-alt-f1"); time.sleep(1.5)
        st = g.type("display", 1.5)
        ok("usb: Ctrl+Alt+F1 switches to the text console", "Display mode : terminal" in st, st[-300:])
        g.text("echo USB-KEYS\n"); time.sleep(1.0); g.read(0.5)
        ok("usb: keyboard types into the shell", g.log.count("USB-KEYS") >= 2)
        g.key("ctrl-alt-f2"); time.sleep(3.0)
        st = status(g)
        ok("usb: Ctrl+Alt+F2 switches to the GUI", "Display mode : gui" in st, st[-300:])
    finally:
        g.close()


SESSIONS = [("gui", session_gui), ("apps", session_apps), ("terminal", session_terminal), ("modes", session_modes),
            ("fallback", session_fallback), ("usb", session_usb)]

if __name__ == "__main__":
    for name, fn in SESSIONS:
        if ONLY and name not in ONLY: continue
        fn()
    print("screenshots: %s" % SHOTS)
    print("gui: %d checks, %d failed" % (total, fails))
    sys.exit(1 if fails else 0)
