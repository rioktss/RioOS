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
usage: python3 tests/qemu_gui.py [session ...]     sessions: gui apps modes terminal fallback usb osk files doom doomwad
Prints PASS/FAIL lines and a final 'gui: N checks, M failed' line (exit 1 on any FAIL)."""
import os, re, sys, tempfile, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qemu_gui_lib import Guest, find_qemu, have_user_net, read_ppm  # noqa: E402
import subprocess  # noqa: E402

ONLY = [a for a in sys.argv[1:] if a in ("gui", "apps", "modes", "terminal", "fallback", "usb", "osk", "files", "doom", "doomwad")]
SHOTS = os.environ.get("GUI_SHOTS") or tempfile.mkdtemp(prefix="rioos-gui-shots-")
os.makedirs(SHOTS, exist_ok=True)
fails = 0
total = 0

VX0, VX1 = 256, 768            # the 512 x 768 viewport inside the 1024 x 768 frame buffer
DOCK = {"phone": (411, 725), "messages": (478, 725), "clock": (545, 725), "settings": (612, 725)}
TERMINAL_ICON = (339, 455)
FILES_ICON = (454, 455)
DOOM_ICON = (570, 455)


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
        ok("version 1.20.0", "1.20.0" in out)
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


def osk_pos():
    """centres (frame buffer pixels) of the keys of the letter page of the on-screen keyboard: the same arithmetic as
    gui/components/osk.cpp (rows of 44 px, 6 px gaps, 4 px margins, panel above the navigation strip at y = 744)"""
    def row(y, specs):
        total = sum(w for w, _ in specs); keys = sum(1 for _, k in specs if k is not None)
        avail = 504 - (keys - 1) * 6; acc = 0; placed = 0; out = {}
        for w, k in specs:
            c0 = avail * acc // total; acc += w; c1 = avail * acc // total
            if k is None: continue
            x = 4 + c0 + placed * 6
            out[k] = (VX0 + x + (c1 - c0) // 2, y); placed += 1
        return out
    pos = {}
    pos.update(row(566, [(10, c) for c in "qwertyuiop"]))
    pos.update(row(616, [(5, None)] + [(10, c) for c in "asdfghjkl"] + [(5, None)]))
    pos.update(row(666, [(15, "shift")] + [(10, c) for c in "zxcvbnm"] + [(15, "back")]))
    pos.update(row(716, [(15, "?123"), (10, ","), (50, " "), (10, "."), (15, "enter")]))
    pos["handle"] = (512, 528)                    # the terminal variant has an extra row: its handle is at y = 488
    pos["handle_term"] = (512, 488)
    return pos


OSK = osk_pos()


def osk_type(g, text):
    for ch in text: g.tap(*OSK[ch]); time.sleep(0.08)


def session_osk():
    print("== osk: on-screen keyboard on the real kernel (Terminal, Settings, Messages), typed with taps only")
    g = boot("gui")
    try:
        time.sleep(2.0)
        unlock(g)
        g.tap(*TERMINAL_ICON); time.sleep(2.2)
        t0 = Shot(g, "70_terminal_nokb")
        g.tap(512, 300); time.sleep(1.2)                       # a tap on the window brings the keyboard up
        t1 = Shot(g, "71_terminal_osk")
        ok("osk: the keyboard slides up when the terminal is touched", t1.differs(t0, VX0, 480, VX1, 744) > 6000)
        pr, pg, pb = t1.avg(VX0 + 6, 540, VX0 + 10, 548)
        ok("osk: panel colour", 20 < pr < 60 and 20 < pg < 60 and 20 < pb < 60, str((pr, pg, pb)))
        ok("osk: key labels are bright", t1.bright(VX0, 548, VX1, 740, 200) > 800)
        ok("osk: letterbox stays black", t1.nonblack(0, 0, VX0, 768) == 0)
        osk_type(g, "echo osktap"); g.tap(*OSK["enter"]); time.sleep(1.5); g.read(0.5)
        ok("osk: taps typed a command that ran in the shell", g.log.count("osktap") >= 2, g.log[-300:])
        osk_type(g, "echo zzq"); g.tap(*OSK["back"]); time.sleep(0.2); osk_type(g, "w")
        g.tap(*OSK["shift"]); time.sleep(0.1)
        g.tap(*OSK["a"]); time.sleep(0.1)                       # shift + a = capital A
        g.tap(*OSK["enter"]); time.sleep(1.5); g.read(0.5)
        ok("osk: backspace and shift work", "zzwA" in g.log, g.log[-300:])
        g.tap(*OSK["handle_term"]); time.sleep(1.0)
        t2 = Shot(g, "72_terminal_osk_hidden")
        ok("osk: the handle hides the keyboard", t2.differs(t1, VX0, 480, VX1, 744) > 6000 and t2.differs(t0, VX0, 480, VX1, 744) < 2500)
        go_home(g)
        # Settings: search field
        open_dock(g, "settings")
        g.tap(512, 59); time.sleep(1.2)
        s1 = Shot(g, "73_settings_osk")
        ok("osk: Settings search field raises the keyboard", s1.bright(VX0, 548, VX1, 740, 200) > 800)
        osk_type(g, "layar"); time.sleep(0.8)
        s2 = Shot(g, "74_settings_search")
        ok("osk: typing filters the Settings list", s2.differs(s1, VX0, 90, VX1, 500) > 300)
        go_home(g)
        # Messages: the window pans up so that the message field stays visible
        open_dock(g, "messages")
        g.tap(512, 121); time.sleep(1.3)                        # the first conversation
        mb = Shot(g, "75a_messages_chat")
        g.tap(456, 735); time.sleep(1.3)                        # the message field
        m1 = Shot(g, "75_messages_osk")
        bar = m1.count(VX0 + 20, 380, VX0 + 330, 520, lambda r, g_, b: abs(r - 0x22) < 8 and abs(g_ - 0x25) < 8 and abs(b - 0x27) < 8)
        ok("osk: Messages input bar is panned above the keyboard", bar > 1500, str(bar))
        osk_type(g, "oke"); time.sleep(0.5)
        m1b = Shot(g, "75b_messages_typed")
        ok("osk: the typed text shows in the message field", m1b.differs(m1, VX0 + 20, 470, VX1 - 100, 512) > 12)
        g.tap(*OSK["enter"]); time.sleep(1.0)
        g.tap(*OSK["handle"]); time.sleep(1.5)                  # the window comes back down: the new bubble is visible
        m2 = Shot(g, "76_messages_sent")
        accent = lambda sh: sh.count(VX0 + 100, 90, VX1, 700, lambda r, g_, b: abs(r - 0xA8) < 10 and abs(g_ - 0xC7) < 10 and abs(b - 0xFA) < 10)
        ok("osk: a message typed with taps is sent", accent(m2) > accent(mb) + 300, "%d vs %d" % (accent(m2), accent(mb)))
        go_home(g)
        st = status(g)
        ok("osk: GUI still running", "GUI          : running" in st, st[-300:])
        m = re.search(r"peak (\d+) of (\d+)", st)
        ok("osk: stack peak below half", bool(m) and int(m.group(1)) < int(m.group(2)) // 2, st[-200:])
        ok("osk: no dropped keys", "dropped keys 0" in st, st[-300:])
    finally:
        g.close()


def session_files():
    print("== files: the Files app on the real VFS (browse, open, rename, create, delete, permissions)")
    g = boot("gui")
    try:
        time.sleep(2.0)
        for c in ("mkdir /tmp/0gt", "write /tmp/0gt/hello.txt Halo-dari-Files", "mkdir /tmp/0gt/sub", "write /tmp/0gt/sub/in.txt isi",
                  "ln -s /tmp/0gt/sub /tmp/0gt/link", "write /tmp/0gt/.hid x"):
            g.type(c, 0.8)
        unlock(g)
        home = Shot(g, "60_home_files_icon")
        ok("files: icon on the home screen (blue tile with a folder)", home.count(440, 440, 470, 470, lambda r, g_, b: b > 180 and r < 80) > 150, str(home.avg(440, 440, 470, 470)))
        g.tap(*FILES_ICON); time.sleep(2.4)
        r0 = Shot(g, "61_files_root")
        ok("files: app opens", r0.differs(home, VX0, 0, VX1, 768) > 20000)
        ok("files: letterbox stays black", r0.nonblack(0, 0, VX0, 768) == 0)
        ok("files: storage card is drawn", r0.count(VX0 + 40, 50, VX1 - 10, 110, lambda r, g_, b: b > 200 and r > 140) > 40)
        ok("files: folder names are drawn", r0.bright(VX0 + 60, 120, VX0 + 300, 420, 180) > 150)
        # root -> tmp -> 0gt  (rows: bin etc home storage tmp var; in /tmp the digit sorts first)
        g.tap(512, 332); time.sleep(1.0)
        g.tap(512, 70); time.sleep(1.0)
        r1 = Shot(g, "62_files_folder")
        ok("files: entering folders changes the list", r1.differs(r0, VX0, 45, VX1, 700) > 1500)
        out = g.type("ls /tmp/0gt", 1.0)
        ok("files: prepared folder exists (shell)", "hello.txt" in out and "[DIR]  sub" in out, out[-200:])
        # open hello.txt (rows: link sub hello.txt; hidden .hid not shown)
        g.tap(512, 167); time.sleep(1.2)
        v1 = Shot(g, "63_files_viewer")
        ok("files: viewer shows the file text", v1.bright(VX0 + 8, 50, VX0 + 200, 75, 170) > 60)
        g.tap(273, 20); time.sleep(0.8)                          # back arrow
        r2 = Shot(g, "64_files_folder_again")
        ok("files: back arrow returns to the list", r2.differs(v1, VX0, 45, VX1, 300) > 300 and r2.differs(r1, VX0, 45, VX1, 700) < 600)
        # item sheet and Info
        g.tap(744, 167); time.sleep(1.0)
        sh = Shot(g, "65_files_sheet")
        ok("files: the row menu opens a sheet", sh.differs(r2, VX0, 520, VX1, 744) > 3000)
        g.tap(512, 716); time.sleep(1.0)                         # Info
        inf = Shot(g, "66_files_info")
        ok("files: Info dialog", inf.differs(sh, VX0, 100, VX1, 740) > 1500)
        g.key("ret"); time.sleep(0.8)
        # rename with the on-screen keyboard only
        g.tap(744, 167); time.sleep(0.9)
        g.tap(512, 631); time.sleep(1.4)                         # Ubah nama
        rn = Shot(g, "67_files_rename")
        ok("files: rename dialog raises the on-screen keyboard", rn.bright(VX0, 548, VX1, 740, 200) > 800)
        for _ in range(9): g.tap(*OSK["back"]); time.sleep(0.15)
        osk_type(g, "ganti.txt"); time.sleep(0.4)
        rn2 = Shot(g, "68_files_rename_typed")
        ok("files: the typed name shows in the field", rn2.differs(rn, VX0 + 60, 132, VX1 - 60, 164) > 15)
        g.tap(*OSK["enter"]); time.sleep(1.2)
        out = g.type("ls /tmp/0gt", 1.0)
        ok("files: rename done on the real file system", "ganti.txt" in out and "hello.txt" not in out, out[-200:])
        out = g.type("cat /tmp/0gt/ganti.txt", 1.0)
        ok("files: renamed file keeps its content", "Halo-dari-Files" in out, out[-200:])
        # new folder / new file (physical keyboard in the dialog)
        g.tap(734, 731); time.sleep(0.9)
        g.tap(512, 673); time.sleep(1.2)
        g.text("baru"); time.sleep(0.4); g.key("ret"); time.sleep(1.2)
        g.tap(734, 731); time.sleep(0.9)
        g.tap(512, 716); time.sleep(1.2)
        g.text("n.txt"); time.sleep(0.4); g.key("ret"); time.sleep(1.2)
        out = g.type("ls /tmp/0gt", 1.0)
        ok("files: new folder created", "[DIR]  baru" in out, out[-200:])
        ok("files: new file created", "n.txt" in out, out[-200:])
        r3 = Shot(g, "69_files_after_create")
        # delete (rows now: baru link sub ganti.txt n.txt)
        g.tap(744, 264); time.sleep(0.9)
        g.tap(512, 673); time.sleep(1.1)
        dl = Shot(g, "70_files_delete")
        ok("files: delete asks first", dl.differs(r3, VX0, 100, VX1, 600) > 1500)
        g.key("ret"); time.sleep(1.2)
        out = g.type("ls /tmp/0gt", 1.0)
        ok("files: file deleted", "n.txt" not in out and "ganti.txt" in out, out[-200:])
        g.tap(744, 119); time.sleep(0.9)                          # the link (row 1)
        g.tap(512, 673); time.sleep(1.1); g.key("ret"); time.sleep(1.2)
        out = g.type("ls /tmp/0gt", 1.0)
        ok("files: link deleted", "link" not in out and "[DIR]  sub" in out, out[-200:])
        out = g.type("ls /tmp/0gt/sub", 1.0)
        ok("files: the link target stays", "in.txt" in out, out[-200:])
        g.tap(744, 119); time.sleep(0.9)                          # the folder sub (row 1)
        g.tap(512, 673); time.sleep(1.1); g.key("ret"); time.sleep(1.4)
        out = g.type("ls /tmp/0gt", 1.0)
        ok("files: folder with content deleted", "sub" not in out and "baru" in out, out[-200:])
        out = g.type("ls /tmp/0gt/sub", 1.0)
        ok("files: its content is gone too", "in.txt" not in out, out[-200:])
        # permissions: the GUI works as the logged in user, so the root directory refuses
        g.tap(273, 20); time.sleep(0.8); g.tap(273, 20); time.sleep(0.9)
        g.tap(734, 731); time.sleep(0.9)
        g.tap(512, 673); time.sleep(1.2)
        g.text("zz"); time.sleep(0.3); g.key("ret"); time.sleep(1.0)
        er = Shot(g, "71_files_permission")
        ok("files: permission denied is shown in the dialog", er.count(VX0 + 50, 168, VX0 + 140, 188, lambda r, g_, b: r > 120 and r - b > 15) > 10)
        g.key("esc"); time.sleep(0.8)
        out = g.type("ls /", 1.0)
        ok("files: nothing was created in /", " zz" not in out, out[-200:])
        go_home(g)
        g.tap(*FILES_ICON); time.sleep(2.2)
        r4 = Shot(g, "72_files_reopened")
        ok("files: reopens on the list", r4.differs(home, VX0, 0, VX1, 768) > 20000)
        go_home(g)
        st = status(g)
        ok("files: GUI still running", "GUI          : running" in st, st[-300:])
        m = re.search(r"peak (\d+) of (\d+)", st)
        ok("files: stack peak below half", bool(m) and int(m.group(1)) < int(m.group(2)) // 2, st[-200:])
        out = g.type("mem", 1.0)
        ok("files: shell still healthy", "[user@RioOS" in out, out[-200:])
    finally:
        g.close()


def doom_status(g):
    """The Doom line of `display`: (state text, frames, tics, in level, menu open, heap free KB) - numbers are 0 when it is not running."""
    out = g.type("display", 1.5)
    m = re.search(r"Doom\s+: ([^\r\n]*)", out)
    line = m.group(1).strip() if m else ""
    def num(pat):
        r = re.search(pat, line)
        return int(r.group(1)) if r else 0
    return (line, num(r"frames (\d+)"), num(r"tics (\d+)"), "level yes" in line, "menu yes" in line, num(r"heap free (\d+)"))


def heap_numbers(g):
    out = g.type("free", 1.2)
    m = re.search(r"Heap\s*:\s*(\d+)\s+(\d+)\s+(\d+)", out)
    return tuple(int(x) for x in m.groups()) if m else (0, 0, 0)


def doom_close_menu(g):
    for _ in range(3):
        if not doom_status(g)[4]: return
        g.key("esc"); time.sleep(0.8)


def session_doom():
    print("== doom: the Doom app (Freedoom built in): start, picture, speed, menu, a real game, keys, stick, fire, save, close and come back, quit and play again, leaving the GUI")
    g = boot("gui")
    try:
        time.sleep(2.0)
        text_heap = None
        g.type("display terminal", 2.0)
        text_heap = heap_numbers(g)
        ok("doom: heap numbers read in text mode", text_heap[0] > 0, str(text_heap))
        g.type("display gui", 7.0)
        unlock(g)
        line = doom_status(g)[0]
        ok("doom: off before the app is opened", line.startswith("off"), line)
        home = Shot(g, "80_home")
        g.tap(*DOOM_ICON); time.sleep(2.0)
        s0 = Shot(g, "81_loading")
        ok("doom: window opens (loading screen: red title, no picture yet)", s0.differs(home, VX0, 0, VX1, 768) > 20000)
        time.sleep(11.0)
        line, fr, tics, lvl, menu, hfree = doom_status(g)
        ok("doom: the engine runs on the built-in Freedoom", line.startswith("running (freedoom1.wad, built in)"), line)
        ok("doom: it is drawing frames", fr > 100 and tics > 50, line)
        s1 = Shot(g, "82_playing")
        ok("doom: the picture fills the game area (many colours)", s1.nonblack(VX0, 41, VX1, 423) > 512 * 380 * 0.9)
        cols = set()
        for y in range(60, 400, 7):
            for x in range(VX0 + 4, VX1, 9): cols.add(s1.at(x, y))
        ok("doom: the picture is a real image (more than 40 colours)", len(cols) > 40, str(len(cols)))
        ok("doom: touch controls drawn below the picture", s1.nonblack(VX0, 430, VX1, 740) > 15000)
        ok("doom: the red TEMBAK button", s1.avg(VX0 + 300, 500, VX0 + 340, 520)[0] > 120)
        ok("doom: header shows the title", s1.count(VX0 + 10, 8, VX0 + 70, 32, lambda r, g_, b: r > 150 and g_ < 90) > 40)
        ok("doom: letterbox stays black", s1.nonblack(0, 0, VX0, 768) == 0 and s1.nonblack(VX1, 0, 1024, 768) == 0)
        t0 = time.time(); a = doom_status(g)[2]
        time.sleep(3.0)
        b = doom_status(g)[2]
        rate = (b - a) / (time.time() - t0)
        ok("doom: game speed (tics per second, 35 is full speed)", rate > 12, "%.1f" % rate)
        st = status(g)
        m = re.search(r"peak (\d+) of (\d+)", st)
        ok("doom: the engine fits the shell stack with headroom", bool(m) and int(m.group(1)) < int(m.group(2)) // 2, st[-200:])
        ok("doom: GUI frames keep coming", "GUI          : running" in st)

        # a physical keyboard: any key opens the menu; New game -> episode -> skill
        g.key("ret"); time.sleep(1.2)
        ok("doom: Enter opens the menu", doom_status(g)[4])
        s2 = Shot(g, "83_menu")
        ok("doom: the menu is drawn", s2.differs(s1, VX0, 41, VX1, 423) > 3000)
        g.key("ret"); time.sleep(1.0); g.key("ret"); time.sleep(1.0); g.key("ret"); time.sleep(1.0)
        g.key("ret"); time.sleep(8.0)
        line, fr, tics, lvl, menu, hfree = doom_status(g)
        ok("doom: a new game is running (level, menu closed)", lvl and not menu, line)
        ok("doom: the engine heap has room left", hfree > 200, line)
        # a real game: the save menu opens (in the demo it refuses)
        g.key("f2"); time.sleep(1.0)
        ok("doom: F2 opens the save menu (a real game, not the demo)", doom_status(g)[4])
        g.key("ret"); time.sleep(0.8); g.key("ret"); time.sleep(2.0)
        ok("doom: the save is written (menu closed)", not doom_status(g)[4])
        out = g.type("ls /home/user/games/doom", 1.2)
        ok("doom: the savegame is a file in ~/games/doom", "dsg" in out, out[-200:])
        # touch: the stick walks
        a1 = Shot(g, "84_before_walk")
        g.move(388, 606); g.button(True); time.sleep(0.3); g.move(388, 540); time.sleep(2.0)
        a2 = Shot(g, "85_walking")
        ok("doom: the stick is drawn pulled up", a2.differs(a1, VX0 + 20, 500, VX0 + 250, 720) > 800)
        g.button(False); time.sleep(0.8)
        ok("doom: walking changes the picture", a2.differs(a1, VX0, 41, VX1, 330) > 3000)
        # touch: fire; the ammo number at the left of the status bar changes
        b1 = Shot(g, "86_before_fire")
        g.move(256 + 326, 536); g.button(True); time.sleep(0.6); g.button(False); time.sleep(0.8)
        b2 = Shot(g, "87_after_fire")
        ok("doom: TEMBAK fires (the ammo counter changed)", b2.differs(b1, VX0 + 4, 368, VX0 + 70, 404, 40) > 40)
        # the latch AUTO keeps firing without a finger
        g.tap(256 + 55, 449); time.sleep(1.5)
        c1 = Shot(g, "88_auto")
        time.sleep(1.5)
        c2 = Shot(g, "88_auto2")
        ok("doom: AUTO keeps firing (the ammo keeps dropping)", c2.differs(c1, VX0 + 4, 368, VX0 + 70, 404, 40) > 20)
        g.tap(256 + 55, 449); time.sleep(0.8)
        # MENU button opens Doom's menu, the stick moves the cursor, OK takes it
        g.tap(256 + 455, 449); time.sleep(1.0)
        ok("doom: MENU opens Doom's menu", doom_status(g)[4])
        d1 = Shot(g, "89_menu_cursor0")
        g.move(388, 606); g.button(True); time.sleep(0.2); g.move(388, 680); time.sleep(0.5); g.button(False); time.sleep(0.5)
        d2 = Shot(g, "89_menu_cursor1")
        ok("doom: the stick moves the menu cursor", d2.differs(d1, VX0 + 60, 80, VX0 + 340, 360) > 40)
        g.tap(256 + 304, 704); time.sleep(0.8)                # OK
        d3 = Shot(g, "89_menu_entered")
        ok("doom: OK enters the selected item (another menu)", d3.differs(d2, VX0, 41, VX1, 423) > 1500)
        g.key("esc"); time.sleep(0.8)
        ok("doom: Esc leaves the menu", not doom_status(g)[4])

        # close with the X: the game stays, but is not run; opening it again goes on
        g.tap(256 + 476, 20); time.sleep(2.0)
        s3 = Shot(g, "90_closed")
        ok("doom: X closes the window (home screen)", s3.differs(home, VX0, 100, VX1, 700, 40) < 3000)
        line, fr, tics1, *_ = doom_status(g)
        ok("doom: the game is still there while the window is closed", line.startswith("running"), line)
        time.sleep(2.0)
        tics2 = doom_status(g)[2]
        ok("doom: a closed window does not run the game", tics2 == tics1, "%d %d" % (tics1, tics2))
        g.tap(*DOOM_ICON); time.sleep(2.5)
        tics3 = doom_status(g)[2]
        time.sleep(1.5)
        tics4 = doom_status(g)[2]
        ok("doom: opening it again goes on where it was (no restart)", tics3 >= tics2 and tics4 > tics3 and tics4 < tics2 + 400, "%d %d %d" % (tics2, tics3, tics4))
        s4 = Shot(g, "91_reopened")
        ok("doom: the picture is there at once", s4.nonblack(VX0, 41, VX1, 423) > 512 * 380 * 0.9)

        # quit from Doom's own menu: F10, Y -> the end screen; Main lagi plays again
        doom_close_menu(g)
        g.key("f10"); time.sleep(1.0); g.key("y"); time.sleep(2.5)
        line = doom_status(g)[0]
        ok("doom: Quit game ends the engine", line.startswith("ended"), line)
        s5 = Shot(g, "92_ended")
        ok("doom: end screen with the Main lagi button", s5.nonblack(VX0 + 160, 292, VX0 + 360, 348) > 5000)
        out = g.type("ls /home/user/games/doom", 1.2)
        ok("doom: the savegame is still a file after the game ended", "dsg" in out, out[-200:])
        g.tap(512, 320); time.sleep(12.0)
        line, fr2, tics5, lvl, menu, hfree = doom_status(g)
        ok("doom: Main lagi starts the engine again", line.startswith("running") and tics5 > 30, line)
        s6 = Shot(g, "93_again")
        ok("doom: the second run draws a picture too", s6.nonblack(VX0, 41, VX1, 423) > 512 * 380 * 0.9)
        # the savegame of the first run loads in the second (F3, slot 1, Enter)
        g.key("f3"); time.sleep(1.2)
        ok("doom: F3 opens the load menu", doom_status(g)[4])
        g.key("ret"); time.sleep(5.0)
        line, _, _, lvl, menu, _ = doom_status(g)
        ok("doom: the saved game loads (menu closes, level)", lvl and not menu, line)

        # leaving the GUI with the game running gives its memory back; the GUI and Doom come back
        g.type("display terminal", 2.0)
        line = doom_status(g)[0]
        ok("doom: leaving the GUI stops the engine", line.startswith("off"), line)
        h2 = heap_numbers(g)
        ok("doom: the engine heap went back to the heap (within 1 MB of before)", h2[1] < text_heap[1] + 1024 * 1024, "%s %s" % (text_heap, h2))
        g.type("display gui", 7.0)
        unlock(g)
        g.tap(*DOOM_ICON); time.sleep(12.0)
        line = doom_status(g)[0]
        ok("doom: Doom starts again after a GUI restart", line.startswith("running"), line)
        bad = [w for w in ("[EL1]", "[EL0]", "UNHANDLED", "Execution stopped", "panic", "Not enough memory") if w in g.log]
        ok("doom: no CPU exception on the serial console", not bad, str(bad))
    finally:
        g.close()


def session_doomwad():
    print("== doomwad: a WAD of the user in ~/games/doom wins over the built-in one (order of the names), a broken WAD gives an error screen that can be left")
    g = boot("gui")
    try:
        time.sleep(2.0)
        g.type("display gui", 3.0)
        unlock(g)
        g.type("mkdir -p /home/user/games/doom", 1.0)
        g.type("echo this is not a WAD file at all > /home/user/games/doom/doom1.wad", 1.0)
        out = g.type("ls /home/user/games/doom", 1.0)
        ok("doomwad: the fake WAD is in the game folder", "doom1.wad" in out, out[-200:])
        g.tap(*DOOM_ICON); time.sleep(9.0)
        line = doom_status(g)[0]
        ok("doomwad: a WAD of the folder is used before the built-in one (error, not Freedoom)", line.startswith("error") and "doom1.wad" in line, line)
        s1 = Shot(g, "94_wad_error")
        ok("doomwad: the error screen is drawn with the restart button", s1.nonblack(VX0 + 160, 292, VX0 + 360, 348) > 5000)
        ok("doomwad: the controls are not drawn on the error screen (no picture)", s1.nonblack(VX0, 41, VX1, 250) < 512 * 209 * 0.5)
        # the order of the names: doom2.wad comes before doom1.wad
        g.type("echo this is also not a WAD file > /home/user/games/doom/doom2.wad", 1.0)
        g.tap(512, 320); time.sleep(8.0)
        line = doom_status(g)[0]
        ok("doomwad: doom2.wad is chosen before doom1.wad", line.startswith("error") and "doom2.wad" in line, line)
        # a file below 12 bytes is not a WAD: it is skipped
        g.type("rm /home/user/games/doom/doom2.wad", 1.0)
        g.type("rm /home/user/games/doom/doom1.wad", 1.0)
        g.type("echo tiny > /home/user/games/doom/doom.wad", 1.0)
        g.tap(512, 320); time.sleep(12.0)
        line = doom_status(g)[0]
        ok("doomwad: a file shorter than a WAD header is skipped (Freedoom runs)", line.startswith("running (freedoom1.wad, built in)"), line)
        s2 = Shot(g, "95_wad_builtin")
        ok("doomwad: and it draws the game", s2.nonblack(VX0, 41, VX1, 423) > 512 * 380 * 0.9)
        # the GUI and the shell are healthy
        st = status(g)
        ok("doomwad: GUI still running", "GUI          : running" in st)
        bad = [w for w in ("[EL1]", "[EL0]", "UNHANDLED", "Execution stopped", "panic") if w in g.log]
        ok("doomwad: no CPU exception on the serial console", not bad, str(bad))
        # a leave and a re-enter after the error path: no leak
        g.type("display terminal", 2.0)
        h = heap_numbers(g)
        ok("doomwad: heap numbers readable after leaving", h[0] > 0, str(h))
    finally:
        g.close()


SESSIONS = [("gui", session_gui), ("apps", session_apps), ("terminal", session_terminal), ("modes", session_modes),
            ("fallback", session_fallback), ("usb", session_usb), ("osk", session_osk), ("files", session_files), ("doom", session_doom), ("doomwad", session_doomwad)]

if __name__ == "__main__":
    for name, fn in SESSIONS:
        if ONLY and name not in ONLY: continue
        fn()
    print("screenshots: %s" % SHOTS)
    print("gui: %d checks, %d failed" % (total, fails))
    sys.exit(1 if fails else 0)
