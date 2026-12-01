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

"""Idle behaviour of the kernel (v1.15.1): the shell thread sleeps in wfi when nothing is ready instead of spinning.
Measures the host CPU time of the QEMU process (/proc/<pid>/stat) in every display mode and in the waits that used to spin
(prompt, `sleep`, a foreground program blocked on input, password prompt), and checks that sleeping did not cost anything:
command latency, `sleep` accuracy, background tasks still get the CPU, the shell still answers with a stopped or slowed
tick (`irq off`, `irq stagec 1`), the GUI still runs at its polling rate and answers pointer input.
usage: python3 tests/qemu_idle.py [session ...]     sessions: serial terminal gui smp
Prints PASS/FAIL lines and a final 'idle: N checks, M failed' line (exit 1 on any FAIL)."""
import os, re, sys, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qemu_gui_lib import Guest  # noqa: E402

ONLY = [a for a in sys.argv[1:] if a in ("serial", "terminal", "gui", "smp")]
IDLE_MAX = 20.0          # % of one host core while the guest is idle (spinning kernels measure ~100, wfi ~1-3)
fails = 0
total = 0
HZ = os.sysconf("SC_CLK_TCK")


def ok(name, cond, detail=""):
    global fails, total
    total += 1
    if cond: print("  PASS  %s" % name)
    else:
        fails += 1
        print("  FAIL  %s %s" % (name, detail))


def cpu_s(pid):
    f = open("/proc/%d/stat" % pid).read().rsplit(")", 1)[1].split()
    return (int(f[11]) + int(f[12])) / HZ


def measure(g, secs=3.0):
    """host CPU use of the QEMU process while the guest does whatever it is doing, in % of one core"""
    a = cpu_s(g.pid); t = time.time()
    g.read(secs)
    return 100.0 * (cpu_s(g.pid) - a) / (time.time() - t)


def prompt(g, timeout=40):
    return g.wait_for("[user@RioOS", timeout)


def latency(g, n=10):
    """average time from sending a command line to seeing its output, seconds"""
    tot = 0.0
    for i in range(n):
        mark = "lat%d_probe" % i
        g.read(0.15)
        start = len(g.log)
        t = time.time()
        os_write(g, "echo %s\r" % mark)
        end = t + 3
        while time.time() < end:
            g.read(0.005)
            if g.log[start:].count(mark + "\r") >= 2: break
        tot += time.time() - t
    return tot / n


def os_write(g, s):
    os.write(g.fd, s.encode())


def stat_frames(g):
    out = g.type("display", 1.2)
    m = re.search(r"frames (\d+)", out)
    return int(m.group(1)) if m else -1


def shell_checks(g, tag, with_input_programs=True):
    ok("%s: shell prompt reached" % tag, prompt(g), g.log[-200:])
    g.read(2.0)
    c = measure(g, 4.0)
    ok("%s: idle at the prompt uses little host CPU (%.1f%%)" % (tag, c), c < IDLE_MAX)
    lat = latency(g)
    ok("%s: command round trip stays fast while idle (%.0f ms)" % (tag, lat * 1000), lat < 0.25)

    # a pasted line reaches the guest one byte at a time: sleeping a whole tick per byte would make a paste 10 ms per character
    g.read(0.3)
    start = len(g.log)
    t = time.time()
    os_write(g, "echo " + "p" * 150 + "\r")
    while time.time() - t < 10:
        g.read(0.01)
        if g.log[start:].count("p" * 150) >= 2: break
    el = time.time() - t
    ok("%s: pasting a 150-character line takes under 1 s (%.2f s)" % (tag, el), el < 1.0)

    # sleep: accurate, and idle while it waits
    g.read(0.3)
    start = len(g.log)
    t = time.time()
    os_write(g, "sleep 2\r")
    g.read(0.5)
    cs = measure(g, 1.0)
    done = False
    while time.time() - t < 6:
        g.read(0.05)
        if "[user@RioOS" in g.log[start + 12:]: done = True; break
    el = time.time() - t
    ok("%s: sleep 2 takes 2.0-2.6 s (%.2f s)" % (tag, el), done and 1.95 <= el <= 2.6)
    ok("%s: idle while `sleep` waits (%.1f%%)" % (tag, cs), cs < IDLE_MAX)

    # background CPU-bound tasks still get the CPU (the shell must not sleep while another task is ready)
    g.type("spin 1500 &", 0.3); g.type("spin 1500 &", 0.3); g.type("spin 1500 &", 0.3)
    g.read(0.5)
    cb = measure(g, 1.0)
    log0 = len(g.log)
    g.type("wait", 6.0)
    seg = g.log[log0 - 4000:] if log0 > 4000 else g.log
    pids = set(re.findall(r"\[spin (\d+)\] \d+ ms", g.log[-6000:]))
    ok("%s: 3 background spin tasks all progress (%d pids)" % (tag, len(pids)), len(pids) >= 3, g.log[-300:])
    ok("%s: ... and finish" % tag, g.log[-6000:].count("done (") >= 3, g.log[-300:])
    ok("%s: busy tasks use the CPU (%.0f%%)" % (tag, cb), cb > 50.0)
    g.type("spin 2500 &", 0.3)
    g.read(0.4)
    lat2 = latency(g, 5)
    ok("%s: shell answers while a task spins (%.0f ms)" % (tag, lat2 * 1000), lat2 < 0.5)
    g.type("wait", 5.0)
    g.read(0.5)
    c2 = measure(g, 3.0)
    ok("%s: idle again after the tasks ended (%.1f%%)" % (tag, c2), c2 < IDLE_MAX)

    if with_input_programs:
        # foreground program blocked on input (block_step: 1 ms sleeps) -> idle, still answers, still exits
        g.type("nano /tmp/idle.txt", 1.5)
        cn = measure(g, 3.0)
        ok("%s: idle while a foreground program waits for a key (%.1f%%)" % (tag, cn), cn < IDLE_MAX)
        g.read(0.2)
        os_write(g, "hello")
        g.read(0.8)
        ok("%s: foreground program receives keys while idle" % tag, "hello" in g.log[-1500:], g.log[-300:])
        start = len(g.log)
        t = time.time()
        os_write(g, "q" * 100)
        while time.time() - t < 10:
            g.read(0.01)
            if g.log[start:].count("q") >= 100: break
        el = time.time() - t
        ok("%s: pasting 100 characters into a foreground program takes under 1.5 s (%.2f s)" % (tag, el), el < 1.5)
        os_write(g, "\x18")
        g.read(0.8)
        os_write(g, "n")
        g.read(1.0)
        ok("%s: back at the prompt after the program" % tag, prompt(g, 8) or "[user@RioOS" in g.log[-400:], g.log[-300:])

    # a stopped or slowed tick must neither hang the shell nor make it sluggish
    g.type("irq stagec 1", 1.5)
    t = time.time()
    lat3 = latency(g, 3)
    ok("%s: 1 Hz tick: shell still answers quickly (%.0f ms)" % (tag, lat3 * 1000), lat3 < 0.3)
    g.type("irq on", 0.8)
    st = g.type("irq status", 1.0)
    ok("%s: irq on restores a periodic 100 Hz tick" % tag, "Timer mode     : periodic" in st and "Timer Hz       : 100" in st, st[-300:])
    g.type("irq off", 0.8)
    t = time.time()
    lat4 = latency(g, 3)
    ok("%s: tick stopped (irq off): shell still answers (%.0f ms)" % (tag, lat4 * 1000), lat4 < 0.3)
    g.type("irq on", 0.8)
    g.read(1.0)
    c3 = measure(g, 3.0)
    ok("%s: idle again after irq on (%.1f%%)" % (tag, c3), c3 < IDLE_MAX)
    st = g.type("irq selftest", 3.0)
    ok("%s: irq selftest passes" % tag, "IRQ self-test: 4/4 passed" in st, st[-300:])


def session_serial():
    print("== serial: no display device (run.sh)")
    g = Guest(display=None, gpu=None, devices=False)
    try:
        shell_checks(g, "serial")
        # password prompt (su): idle while it waits, wrong password is refused, the shell comes back
        g.type("su", 0.8)
        cp = measure(g, 2.5)
        ok("serial: idle at a password prompt (%.1f%%)" % cp, cp < IDLE_MAX)
        g.type("wrong-password", 1.5)
        g.read(1.0)
        ok("serial: shell usable after the password prompt", "[user@RioOS" in g.log[-600:] or "#" in g.log[-100:], g.log[-300:])
    finally:
        g.close()


def session_terminal():
    print("== terminal: text terminal on the frame buffer (run-terminal.sh)")
    g = Guest(display="terminal")
    try:
        shell_checks(g, "terminal", with_input_programs=False)
        g.connect()
        g.key("e", "c", "h", "o", "spc", "k", "e", "y", "ret")
        g.read(1.0)
        ok("terminal: window keyboard still reaches the shell while idle", bool(re.search(r"echo key[\r\n]+key[\r\n]", g.log)), g.log[-300:])
    finally:
        g.close()


def drag(g, x0, y0, x1, y1):
    g.drag(x0, y0, x1, y1, steps=8)


def session_gui():
    print("== gui: native GUI (run-gui.sh)")
    g = Guest(display="gui")
    try:
        ok("gui: shell prompt reached", prompt(g), g.log[-200:])
        g.read(3.0)
        g.connect()
        c = measure(g, 4.0)
        ok("gui: idle on the lock screen uses little host CPU (%.1f%%)" % c, c < IDLE_MAX)
        f0 = stat_frames(g); t0 = time.time(); g.read(3.0); f1 = stat_frames(g); dt = time.time() - t0
        rate = (f1 - f0) / dt
        ok("gui: still polled at tick rate while idle (%.0f frames/s)" % rate, 40 <= rate <= 130, "%d -> %d" % (f0, f1))
        drag(g, 512, 720, 512, 150)
        time.sleep(1.6)
        st = g.type("display", 1.2)
        ok("gui: pointer swipe unlocks (pointer events counted)", re.search(r"pointer events (\d+)", st) and int(re.search(r"pointer events (\d+)", st).group(1)) > 10, st[-300:])
        c = measure(g, 4.0)
        ok("gui: idle on the home screen uses little host CPU (%.1f%%)" % c, c < IDLE_MAX)
        # an animating app: Clock > Stopwatch running
        g.tap(545, 725); time.sleep(2.2)
        g.tap(704, 735); time.sleep(1.0)
        g.tap(551, 177); time.sleep(1.0)
        c = measure(g, 3.0)
        ok("gui: running stopwatch (redraws every frame) stays below 70%% of a core (%.1f%%)" % c, c < 70.0)
        f0 = stat_frames(g); t0 = time.time(); g.read(2.0); f1 = stat_frames(g); dt = time.time() - t0
        ok("gui: stopwatch frames keep coming (%.0f frames/s)" % ((f1 - f0) / dt), (f1 - f0) / dt >= 40)
        shot = os.path.join(g.tmp, "idle_gui.png")
        w, h, px = g.shot(shot)
        ok("gui: stopwatch screen is drawn", w == 1024 and h == 768 and sum(px[(300 * w + x) * 3] for x in range(256, 768)) > 0)
        drag(g, 512, 765, 512, 300)
        time.sleep(1.3)
        # back to the text terminal and the shell
        g.key("ctrl-alt-f1")
        time.sleep(1.5)
        st = g.type("display", 1.2)
        ok("gui: Ctrl+Alt+F1 still switches to the terminal while idle", "Display mode : terminal" in st, st[-300:])
        c = measure(g, 3.0)
        ok("gui: idle in terminal mode after the GUI (%.1f%%)" % c, c < IDLE_MAX)
        g.type("display gui", 6.0)                     # loading screen + lock screen animation first
        c = measure(g, 3.0)
        ok("gui: idle after switching back to the GUI (%.1f%%)" % c, c < IDLE_MAX)
        st = g.type("display", 1.2)
        ok("gui: GUI running after the switch", "GUI          : running" in st, st[-300:])
    finally:
        g.close()


def session_smp():
    print("== smp: -smp 2 (the several-CPU idle path is unchanged)")
    g = Guest(display=None, gpu=None, devices=False, smp=2, extra=("-accel", "tcg,thread=single"))
    try:
        ok("smp: shell prompt reached", prompt(g), g.log[-200:])
        g.read(2.0)
        c = measure(g, 4.0)
        ok("smp: idle at the prompt uses little host CPU (%.1f%%)" % c, c < 40.0)
        lat = latency(g, 5)
        ok("smp: command round trip stays fast (%.0f ms)" % (lat * 1000), lat < 0.3)
        g.type("spin 1200 &", 0.3); g.type("spin 1200 &", 0.3)
        g.type("wait", 5.0)
        ok("smp: background tasks finish", g.log[-4000:].count("done (") >= 2, g.log[-300:])
    finally:
        g.close()


SESSIONS = (("serial", session_serial), ("terminal", session_terminal), ("gui", session_gui), ("smp", session_smp))
for name, fn in SESSIONS:
    if ONLY and name not in ONLY: continue
    fn()
print("\nidle: %d checks, %d failed" % (total, fails))
sys.exit(1 if fails else 0)
