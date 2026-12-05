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

"""Benchmark of a RioOS build on QEMU (TCG): boot to prompt, idle host CPU (terminal and GUI), command latency, shell
throughput, GUI cost per frame while the pointer keeps dragging. Prints `perf <name> <value> <unit>` lines (and a JSON file when
PERF_JSON is set) so two builds can be compared:  python3 tests/qemu_perf.py   (run from the tree of each build).
Host QEMU timing is noisy: every number is the median of PERF_RUNS runs (default 3)."""
import json, os, re, statistics, sys, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qemu_gui_lib import Guest  # noqa: E402

RUNS = int(os.environ.get("PERF_RUNS", "3"))
HZ = os.sysconf("SC_CLK_TCK")
PROMPT = "[user@RioOS"
res = {}


def cpu_s(pid):
    f = open("/proc/%d/stat" % pid).read().rsplit(")", 1)[1].split()
    return (int(f[11]) + int(f[12])) / HZ


def idle_cpu(g, secs=4.0):
    a = cpu_s(g.pid); t = time.time()
    g.read(secs)
    return 100.0 * (cpu_s(g.pid) - a) / (time.time() - t)


def frames(g):
    out = g.type("display", 1.2)
    m = re.search(r"frames (\d+)", out)
    return int(m.group(1)) if m else -1


def timed(g, cmd, marker, timeout=40):
    """seconds from sending the line to the marker showing up (twice when it is part of the typed command: once as echo)"""
    import select
    g.read(0.3)
    buf = ""
    need = 2 if marker in cmd else 1
    t = time.time()
    os.write(g.fd, (cmd + "\r").encode())
    while time.time() - t < timeout:
        r, _, _ = select.select([g.fd], [], [], 0.001)
        if r:
            try: buf += os.read(g.fd, 65536).decode(errors="replace")
            except OSError: break
            if buf.count(marker) >= need: break
    el = time.time() - t
    g.log += buf
    return el


def put(name, v, unit):
    res.setdefault(name, []).append(v)


def one_run(display):
    t0 = time.time()
    g = Guest(display=display)
    try:
        ok = g.wait_for(PROMPT, 60)
        boot = time.time() - t0
        if not ok:
            print("perf: no prompt (%s)" % display); return
        g.connect()
        put("boot_%s" % display, boot * 1000, "ms")
        g.read(2.0)
        put("idle_cpu_%s" % display, idle_cpu(g), "%")
        # echo round trip
        lat = []
        for i in range(8):
            lat.append(timed(g, "echo lat%d_probe" % i, "lat%d_probe" % i, 3))
        put("echo_latency_%s" % display, statistics.mean(lat) * 1000, "ms")
        put("seq_20000_%s" % display, timed(g, "seq 1 20000", "20000", 60) * 1000, "ms")
        put("find_root_%s" % display, timed(g, "find /", "[user@RioOS", 60) * 1000, "ms")
        put("ls_bin_%s" % display, timed(g, "ls /bin", "[user@RioOS", 60) * 1000, "ms")
        if display == "gui":
            # home screen, unlocked: still idle?
            g.drag(612, 650, 612, 150, 10); g.read(1.5)
            put("idle_cpu_gui_unlocked", idle_cpu(g), "%")
            # GUI cost per frame: the pointer drags across the home screen for ~6 s
            f0 = frames(g); a = cpu_s(g.pid); t = time.time()
            while time.time() - t < 6.0:
                g.drag(700, 400, 400, 400, 8, 0.02)
                g.drag(400, 400, 700, 400, 8, 0.02)
            f1 = frames(g); cpu = cpu_s(g.pid) - a
            fr = max(1, f1 - f0)
            put("gui_cpu_ms_per_frame_drag", cpu * 1000.0 / fr, "ms")
            put("gui_frames_per_s_drag", fr / (time.time() - t), "fps")
    finally:
        g.close()


def scroll_cost(g, name):
    """Settings list scrolled by the pointer for ~6 s: host CPU per GUI frame and frames per second"""
    f0 = frames(g); a = cpu_s(g.pid); t = time.time()
    while time.time() - t < 6.0:
        g.drag(512, 640, 512, 240, 10, 0.02)
        g.drag(512, 240, 512, 640, 10, 0.02)
    f1 = frames(g); cpu = cpu_s(g.pid) - a
    fr = max(1, f1 - f0)
    put("%s_cpu_ms_per_frame" % name, cpu * 1000.0 / fr, "ms")
    put("%s_fps" % name, fr / (time.time() - t), "fps")


def light_run():
    """v1.17: the same Settings scroll in the dark and in the light theme (the light theme converts every painted rectangle)"""
    g = Guest(display="gui")
    try:
        g.wait_for(PROMPT, 60); g.connect(); g.read(2.0)
        g.drag(512, 720, 512, 150, 12); g.read(1.6)
        g.tap(612, 725); g.read(2.2)                                     # Settings
        scroll_cost(g, "settings_scroll_dark")
        g.tap(512, 212); g.read(1.0)                                     # Layar
        g.tap(735, 125); g.read(1.0)                                     # the dark mode switch: light theme
        g.tap(273, 20); g.read(1.0)                                      # back
        scroll_cost(g, "settings_scroll_light")
    finally:
        g.close()


def main():
    if os.environ.get("PERF_LIGHT"):
        for _ in range(RUNS):
            light_run()
    for display in (() if os.environ.get("PERF_LIGHT") else ("terminal", "gui")):
        for _ in range(RUNS):
            one_run(display)
    out = {}
    for k in sorted(res):
        v = statistics.median(res[k])
        out[k] = round(v, 2)
        unit = "%" if "cpu" in k and "per_frame" not in k else ("fps" if k.endswith("fps") or "frames_per_s" in k else "ms")
        print("perf %-28s %10.2f %s   (runs: %s)" % (k, v, unit, ", ".join("%.1f" % x for x in res[k])))
    if os.environ.get("PERF_JSON"):
        json.dump(out, open(os.environ["PERF_JSON"], "w"), indent=1)


main()
