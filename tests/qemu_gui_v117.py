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

"""RioOS v1.17.0 on QEMU: the GUI keeps running during long shell commands (frame gap measured by `display status`),
Ctrl+C from the GUI Terminal / keyboard breaks a running command, settings survive a reboot (same disk image),
the alarm / volume sounds reach a real virtio-sound device (QEMU wav audiodev capture).
usage: python3 tests/qemu_gui_v117.py [session ...]     sessions: pump ctrlc persist sound
Prints PASS/FAIL lines and a final 'gui v1.17: N checks, M failed' line (exit 1 on any FAIL)."""
import os, re, struct, sys, tempfile, time, shutil

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qemu_gui_lib import Guest  # noqa: E402

ONLY = [a for a in sys.argv[1:] if a in ("pump", "ctrlc", "persist", "sound")]
SHOTS = os.environ.get("GUI_SHOTS") or tempfile.mkdtemp(prefix="rioos-v117-shots-")
os.makedirs(SHOTS, exist_ok=True)
fails = 0
total = 0


def ok(name, cond, detail=""):
    global fails, total
    total += 1
    if cond: print("  PASS  %s" % name)
    else:
        fails += 1
        print("  FAIL  %s %s" % (name, detail))


def boot(display="gui", wait=9, **kw):
    g = Guest(display=display, **kw)
    g.read(wait)
    g.connect()
    return g


def status(g):
    return g.type("display", 1.5)


def gap_of(text):
    m = re.search(r"longest gap (\d+) ms", text)
    return int(m.group(1)) if m else -1


def frames_of(text):
    m = re.search(r"frames (\d+)", text)
    return int(m.group(1)) if m else -1


def measure(g, cmd, wait):
    """run cmd on the serial shell with a fresh counter; returns (output, longest gap ms, frames run during the command)"""
    g.type("display resetstats", 0.8)
    f0 = frames_of(status(g))
    out = g.type(cmd, wait)
    st = status(g)
    return out, gap_of(st), frames_of(st) - f0


GAP_LIMIT = 400        # ms; the idle rate is one frame per 8..10 ms, QEMU TCG may stall a little


def session_pump():
    print("== pump: the GUI keeps running during long shell commands (longest gap between two frames)")
    g = boot("gui")
    try:
        time.sleep(2.0)
        st = status(g)
        ok("display status shows the longest gap", "longest gap" in st, st[-300:])
        out, gap, fr = measure(g, "sleep 3", 4.5)
        ok("sleep 3: gap stays small (%d ms)" % gap, 0 <= gap < GAP_LIMIT, out[-200:])
        ok("sleep 3: frames kept coming (%d)" % fr, fr > 100)
        out, gap, fr = measure(g, "ping 10.0.2.99", 9.0)
        ok("ping to a silent address (net wait loop): gap stays small (%d ms)" % gap, 0 <= gap < GAP_LIMIT, out[-300:])
        ok("ping: frames kept coming (%d)" % fr, fr > 100)
        out, gap, fr = measure(g, "seq 1 20000", 12.0)
        ok("long output (seq 1 20000): gap stays small (%d ms)" % gap, 0 <= gap < GAP_LIMIT, out[-200:])
        ok("seq output finished", "20000" in out, out[-100:])
        out, gap, fr = measure(g, "find /", 4.0)
        ok("find /: gap stays small (%d ms)" % gap, 0 <= gap < GAP_LIMIT, out[-200:])
        st = status(g)
        m = re.search(r"peak (\d+) of (\d+)", st)
        ok("shell stack with the pump inside deep commands: peak %s of %s" % (m.group(1) if m else "?", m.group(2) if m else "?"),
           bool(m) and int(m.group(1)) * 100 < int(m.group(2)) * 60, st[-300:])
        ok("no GUI error after the long commands", "cannot start" not in g.log and "Display: switch" not in g.log)
    finally:
        g.close()


def session_ctrlc():
    print("== ctrlc: Ctrl+C breaks a running command from the serial console, the virtio keyboard and the GUI Terminal")
    g = boot("gui")
    try:
        time.sleep(2.0)
        # serial
        g.type("sleep 30", 1.0)
        t0 = time.time()
        os.write(g.fd, b"\x03")
        out = g.read(2.0)
        ok("serial Ctrl+C interrupts sleep (%.1f s)" % (time.time() - t0), "sleep: interrupted" in out, out[-200:])
        # virtio keyboard in text mode (key queue)
        g.type("display terminal", 2.0)
        g.type("sleep 30", 1.0)
        g.key("ctrl-c")
        out = g.read(2.5)
        ok("virtio keyboard Ctrl+C interrupts sleep (text mode)", "sleep: interrupted" in out, out[-300:])
        # ping broken by the keyboard
        g.type("ping 10.0.2.99", 1.5)
        mark = len(g.log)
        g.key("ctrl-c")
        out = g.read(3.0)
        out += g.type("echo AFTER-PING", 1.5)
        ok("shell answers after Ctrl+C on ping (echo + output)", out.count("AFTER-PING") >= 2, g.log[mark:][-300:])
        # GUI Terminal app: keys travel GUI -> Terminal app -> shell
        g.type("display gui", 3.0)
        time.sleep(1.5)
        g.drag(512, 720, 512, 150); time.sleep(1.6)
        g.tap(339, 455); time.sleep(2.2)
        g.text("sleep 30\n"); time.sleep(1.5)
        g.key("ctrl-c"); time.sleep(2.0)
        out = g.read(1.0)
        ok("GUI Terminal Ctrl+C interrupts sleep", "sleep: interrupted" in g.log[-600:], g.log[-400:])
        g.text("echo TERM-ALIVE\n"); time.sleep(1.5); g.read(0.5)
        ok("GUI Terminal still works after Ctrl+C", g.log.count("TERM-ALIVE") >= 2, g.log[-300:])
        st = status(g)
        ok("dropped keys none", "dropped keys 0" in st, st[-300:])
    finally:
        g.close()


CONF = "/home/user/.config/rioos/gui.conf"
DOCK_SETTINGS = (612, 725)


def unlock(g):
    g.drag(512, 720, 512, 150)
    time.sleep(1.6)


def lum(shot, x0, y0, x1, y1):
    w, h, px = shot
    n = 0; tot = 0
    for y in range(y0, y1, 3):
        for x in range(x0, x1, 3):
            i = (y * w + x) * 3
            tot += (px[i] * 30 + px[i + 1] * 59 + px[i + 2] * 11) // 100
            n += 1
    return tot / n


def rgb_avg(shot, x0, y0, x1, y1):
    w, h, px = shot
    n = 0; r = gg = b = 0
    for y in range(y0, y1, 3):
        for x in range(x0, x1, 3):
            i = (y * w + x) * 3
            r += px[i]; gg += px[i + 1]; b += px[i + 2]; n += 1
    return r / n, gg / n, b / n


def conf_of(text):
    d = {}
    for line in text.replace("\r", "").split("\n"):
        m = re.match(r"^([a-z_]+)=(.*)$", line.strip())
        if m: d.setdefault(m.group(1), m.group(2))
    return d


def session_persist():
    print("== persist: dark mode, brightness, wallpaper and time zone are written to disk and come back after a reboot")
    saved = os.path.join(tempfile.mkdtemp(prefix="rioos-v117-disk-"), "disk.img")
    g = boot("gui")
    try:
        time.sleep(2.0)
        unlock(g)
        g.tap(*DOCK_SETTINGS); time.sleep(2.2)
        g.tap(512, 212); time.sleep(1.6)                                   # Layar
        g.drag(748, 82, 400, 82, steps=10); time.sleep(0.8)                # brightness about 27 %
        g.tap(735, 125); time.sleep(1.0)                                   # dark mode off
        s_light = g.shot(os.path.join(SHOTS, "v117_light_dim.png"))
        ok("light theme + dimming: window background is light but dimmed (lum %.0f)" % lum(s_light, 400, 400, 700, 700),
           80 <= lum(s_light, 400, 400, 700, 700) <= 140)
        g.tap(512, 178); time.sleep(1.6)                                   # Wallpaper page
        g.tap(512, 400); time.sleep(1.2)                                   # Senja
        g.tap(273, 20); time.sleep(1.2); g.tap(273, 20); time.sleep(1.2)
        g.tap(512, 365); time.sleep(1.6)                                   # Sistem
        g.tap(512, 478); time.sleep(1.6)                                   # Zona waktu
        g.tap(512, 618); time.sleep(1.2)                                   # Jayapura (WIT) UTC+9
        s_tz = g.shot(os.path.join(SHOTS, "v117_tz_jayapura.png"))
        time.sleep(2.0)
        st = status(g)
        ok("time zone change reaches the kernel clock (UTC+09:00)", "Time zone    : UTC+09:00" in st, st[-300:])
        out = g.type("cat " + CONF, 1.5)
        c1 = conf_of(out)
        ok("gui.conf written: dark=0", c1.get("dark") == "0", out[-300:])
        ok("gui.conf written: wallpaper=4 (Senja)", c1.get("wallpaper") == "4", out[-300:])
        ok("gui.conf written: tz=540", c1.get("tz") == "540", out[-300:])
        b1 = int(c1.get("brightness", "-1"))
        ok("gui.conf written: brightness about 27 (%d)" % b1, 20 <= b1 <= 35)
        ok("gui.conf lists the alarms", c1.get("alarms", "") != "" and "alarm" in out, out[-300:])
        shutil.copy(g.disk, saved)
    finally:
        g.close()
    g = boot("gui", disk_from=saved, tz=420)
    try:
        time.sleep(2.0)
        st = status(g)
        ok("after reboot: time zone UTC+09:00 although fw_cfg says UTC+7", "Time zone    : UTC+09:00" in st, st[-300:])
        out = g.type("cat " + CONF, 1.5)
        c2 = conf_of(out)
        ok("after reboot: gui.conf identical", all(c2.get(k) == c1.get(k) for k in ("dark", "brightness", "wallpaper", "tz", "alarms")), out[-300:])
        lock = g.shot(os.path.join(SHOTS, "v117_lock_senja.png"))
        r, gg, b = rgb_avg(lock, 300, 400, 700, 600)
        ok("after reboot: lock screen shows the Senja wallpaper (r %.0f g %.0f b %.0f)" % (r, gg, b), r > b + 25 and r > 50)
        ok("after reboot: lock screen is dimmed (lum %.0f)" % lum(lock, 300, 100, 700, 700), lum(lock, 300, 100, 700, 700) < 110)
        unlock(g)
        g.tap(*DOCK_SETTINGS); time.sleep(2.2)
        g.tap(512, 212); time.sleep(1.6)
        s = g.shot(os.path.join(SHOTS, "v117_layar_after_reboot.png"))
        ok("after reboot: Settings is light and dimmed (lum %.0f)" % lum(s, 400, 400, 700, 700), 80 <= lum(s, 400, 400, 700, 700) <= 140)
        g.tap(512, 178); time.sleep(1.6)
        s2 = g.shot(os.path.join(SHOTS, "v117_wall_after_reboot.png"))
        w2, _, px2 = s2
        blue = [x for x in range(434, 450) if px2[(400 * w2 + x) * 3 + 2] > px2[(400 * w2 + x) * 3] + 12]
        ok("after reboot: the Wallpaper page marks Senja (accent border on its left edge: %d blue pixels)" % len(blue), len(blue) >= 1)
        # the file is written again after a change, also with the reloaded state
        g.tap(350, 170); time.sleep(2.0)                                   # Bawaan
        out = g.type("cat " + CONF, 1.5)
        ok("wallpaper back to Bawaan is saved (wallpaper=0)", conf_of(out).get("wallpaper") == "0", out[-300:])
        st = status(g)
        ok("no GUI error after reboot sessions", "cannot start" not in g.log and "Display: switch" not in g.log)
    finally:
        g.close()
        shutil.rmtree(os.path.dirname(saved), ignore_errors=True)


def quit_guest(g):
    """leave QEMU cleanly so that the wav audiodev can finish the file"""
    try: g.hmp("quit", 0.5)
    except Exception: pass
    for _ in range(50):
        try:
            pid, _ = os.waitpid(g.pid, os.WNOHANG)
            if pid: break
        except OSError: break
        time.sleep(0.2)


def read_wav(path):
    """(rate, channels, [left channel samples]) of what QEMU captured; the header sizes may be unfinished, so the data after the
    44 byte header is used as it is"""
    with open(path, "rb") as f: d = f.read()
    ch = struct.unpack_from("<H", d, 22)[0]; rate = struct.unpack_from("<I", d, 24)[0]
    n = (len(d) - 44) // (2 * ch)
    allv = struct.unpack_from("<%dh" % (n * ch), d, 44)
    return rate, ch, allv[0::ch]


def bursts(rate, left, win_ms=20, thr=200, merge_ms=600):
    """[(start_s, end_s, peak, hz)]: stretches of sound separated by more than merge_ms of silence; hz from the zero crossings of
    the loud windows only"""
    w = rate * win_ms // 1000
    act = []
    for i in range(0, len(left) - w, w):
        seg = left[i:i + w]
        act.append(max(abs(v) for v in seg) > thr)
    out = []; i = 0; gap = merge_ms // win_ms
    while i < len(act):
        if not act[i]: i += 1; continue
        j = i; last = i
        while j < len(act) and j - last <= gap:
            if act[j]: last = j
            j += 1
        out.append((i, last + 1))
        i = last + 1
    res = []
    for a, b in out:
        seg = left[a * w:b * w]
        lo = a * w + (b - a) * w // 5
        hi = b * w - (b - a) * w // 5                 # the central 60 %: no attack / release / pauses of the edges
        zc = 0
        for t in range(lo + 1, hi):
            if (left[t - 1] < 0) != (left[t] < 0): zc += 1
        hz = zc / 2.0 / ((hi - lo) / float(rate)) if hi > lo else 0
        res.append((a * w / float(rate), b * w / float(rate), max(abs(v) for v in seg), hz))
    return res


SOUND_ARGS = ["-device", "virtio-sound-device,audiodev=a"]


def session_sound():
    print("== sound: slider previews, alarm and timer reach a real virtio-sound device (wav capture), volume is the amplitude")
    wav = os.path.join(tempfile.mkdtemp(prefix="rioos-v117-wav-"), "out.wav")
    g = boot("gui", extra=["-audiodev", "wav,id=a,path=%s" % wav] + SOUND_ARGS)
    try:
        time.sleep(2.0)
        unlock(g)
        g.tap(*DOCK_SETTINGS); time.sleep(2.2)
        g.tap(512, 263); time.sleep(1.6)                                   # Suara & getaran
        g.tap(606, 82); time.sleep(2.5)                                    # media slider released: ding
        g.tap(653, 135); time.sleep(3.5)                                   # alarm slider released: the alarm tone once
        g.tap(512, 189); time.sleep(2.5)                                   # ring slider released: ring-back tone once
        st = status(g)
        ok("no GUI error during the previews", "cannot start" not in g.log and "Display: switch" not in g.log)
    finally:
        quit_guest(g)
        g.close()
    ok("QEMU wrote the captured audio", os.path.exists(wav) and os.path.getsize(wav) > 44)
    try:
        rate, ch, left = read_wav(wav)
    except Exception as e:
        ok("captured wav readable", False, str(e)); return
    # QEMU's wav backend records only the time a stream is open, so the three previews follow each other without the pauses between
    # them: ding (one 420 ms stretch), the alarm (four 120 ms beeps with 80 ms gaps), the ring-back tone (about 1 s)
    b = bursts(rate, left, win_ms=10, thr=200, merge_ms=50)
    desc = ", ".join("%.2f-%.2fs %dpk %dHz" % x for x in b)
    ok("five stretches of sound: ding + first beep, three more beeps, ring-back (%s)" % desc, len(b) == 5, str(b))
    if len(b) == 5:
        first, beeps, ring = b[0], b[1:4], b[4]
        ok("ding (420 ms) + first beep (120 ms): 0.5 to 0.65 s (%.2f s)" % (first[1] - first[0]), 0.5 < first[1] - first[0] < 0.65)
        n_ding = int(0.40 * rate)
        zc = sum(1 for t in range(1, n_ding) if (left[t - 1] < 0) != (left[t] < 0))
        hz_ding = zc / 2.0 / (n_ding / float(rate))
        ok("ding: pitch between 640 and 900 Hz over its first 400 ms (%d Hz)" % hz_ding, 640 <= hz_ding <= 900)
        ok("alarm: three more beeps of 1046 Hz (%s)" % ", ".join("%dHz" % x[3] for x in beeps), all(1020 <= x[3] <= 1075 for x in beeps))
        ok("alarm: every beep 90 to 160 ms", all(0.09 < x[1] - x[0] < 0.16 for x in beeps), str(beeps))
        ok("alarm: gaps between the beeps 60 to 110 ms", all(0.06 < b[k + 1][0] - b[k][1] < 0.11 for k in range(3)), str(b))
        ok("ring-back: about 1 s (%.2f s)" % (ring[1] - ring[0]), 0.8 < ring[1] - ring[0] < 1.3)
        ok("ring-back: 425 Hz (%d Hz)" % ring[3], 410 <= ring[3] <= 440)
        pa = max(x[2] for x in beeps)
        ok("volume is the amplitude: ring (50) < media (70) < alarm (80): %d < %d < %d" % (ring[2], max(abs(v) for v in left[:int(0.1 * rate)]), pa),
           ring[2] < max(abs(v) for v in left[:int(0.1 * rate)]) < pa)
        ok("alarm peak near gain 0.64 x 12000 (%d)" % pa, 6000 <= pa <= 9000)
        ok("ring peak near gain 0.25 x 12000 (%d)" % ring[2], 2200 <= ring[2] <= 3900)
    # an alarm rings at its minute: the guest clock starts 35 s before 07:00 local (UTC+7)
    wav2 = os.path.join(os.path.dirname(wav), "alarm.wav")
    g = boot("gui", extra=["-audiodev", "wav,id=a,path=%s" % wav2] + SOUND_ARGS + ["-rtc", "base=2026-12-03T23:59:30,clock=vm"])
    try:
        out = g.type("date", 1.0)
        ok("guest clock starts shortly before 07:00 local", "23:59" in out or "06:59" in out or "07:00" in out, out[-200:])
        before = g.shot(os.path.join(SHOTS, "v117_alarm_before.png"))
        t0 = time.time()
        rung = False
        t_detect = time.time()
        while time.time() - t0 < 80:
            time.sleep(1.0)
            sh = g.shot(os.path.join(SHOTS, "v117_alarm_ring.png"))
            if lum(sh, 300, 150, 700, 600) < lum(before, 300, 150, 700, 600) - 6 or abs(lum(sh, 300, 300, 700, 500) - lum(before, 300, 300, 700, 500)) > 12:
                rung = True; t_detect = time.time(); break
        ok("the alarm ring screen appears at 07:00 (%.0f s after boot)" % (time.time() - t0), rung)
        time.sleep(3.0)
        ring_shot = g.shot(os.path.join(SHOTS, "v117_alarm_ring2.png"))
        ok("ring screen is on top (differs from the lock screen)", abs(lum(ring_shot, 300, 300, 700, 500) - lum(before, 300, 300, 700, 500)) > 5 or rung)
        t_esc = time.time()
        g.key("esc"); time.sleep(2.0)
        after = g.shot(os.path.join(SHOTS, "v117_alarm_after.png"))
        ok("Esc stops the alarm: lock screen is back", abs(lum(after, 300, 150, 700, 600) - lum(before, 300, 150, 700, 600)) < 12,
           "%.1f vs %.1f" % (lum(after, 300, 150, 700, 600), lum(before, 300, 150, 700, 600)))
        time.sleep(5.0)                                                   # a sound that kept going would add these seconds to the capture
        t_ring_max = t_esc - t_detect + 3.0
    finally:
        quit_guest(g)
        g.close()
    try:
        rate, ch, left = read_wav(wav2)
        b2 = bursts(rate, left, win_ms=10, thr=200, merge_ms=50)
    except Exception as e:
        ok("alarm wav readable", False, str(e)); b2 = []; rate = 1; left = []
    beeps = [x for x in b2 if 1020 <= x[3] <= 1075 and x[2] > 6000 and 0.09 < x[1] - x[0] < 0.16]
    ok("the alarm beeps were captured (%d beeps of 1046 Hz at full alarm volume)" % len(beeps), len(beeps) >= 8, str(b2[:12]))
    dur = len(left) / float(rate)
    ok("the alarm stopped when dismissed (captured %.1f s, at most %.1f s)" % (dur, t_ring_max), 0 < dur <= t_ring_max)
    shutil.rmtree(os.path.dirname(wav), ignore_errors=True)


def run(name, fn):
    if ONLY and name not in ONLY: return
    fn()


if __name__ == "__main__":
    run("pump", session_pump)
    run("ctrlc", session_ctrlc)
    run("persist", session_persist)
    run("sound", session_sound)
    print("gui v1.17: %d checks, %d failed" % (total, fails))
    sys.exit(1 if fails else 0)
