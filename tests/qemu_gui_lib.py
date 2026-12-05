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

"""Helpers to drive RioOS on QEMU for the GUI tests: serial console on a pty, HMP monitor (screendump, sendkey) and
QMP (absolute pointer, wheel). Used by tests/qemu_gui.py and by hand."""
import json, os, pty, select, shutil, socket, struct, subprocess, sys, tempfile, time, tty, zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_QEMU = "/home/claude/work/qemu/qemu-src/b/qemu-system-aarch64"
FB_W, FB_H = 1024, 768


def find_qemu():
    if os.environ.get("QEMU"): return os.environ["QEMU"]
    if os.path.exists(DEFAULT_QEMU): return DEFAULT_QEMU
    return shutil.which("qemu-system-aarch64") or "qemu-system-aarch64"


def have_user_net(qemu):
    r = subprocess.run([qemu, "-netdev", "help"], capture_output=True, text=True)
    return "user" in (r.stdout + r.stderr).split()


def ppm_to_png(ppm_path, png_path):
    with open(ppm_path, "rb") as f: data = f.read()
    # P6\nW H\n255\n
    parts = data.split(b"\n", 3)
    w, h = map(int, parts[1].split())
    pix = parts[3]
    raw = b"".join(b"\x00" + pix[y * w * 3:(y + 1) * w * 3] for y in range(h))
    def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b"")
    with open(png_path, "wb") as f: f.write(png)


def read_ppm(path):
    with open(path, "rb") as f: data = f.read()
    parts = data.split(b"\n", 3)
    w, h = map(int, parts[1].split())
    return w, h, parts[3]


class Guest:
    def __init__(self, display="gui", gpu="virtio", extra=(), tz=420, mem="128M", smp=None, fwcfg=True, keep_disk=False,
                 devices=True, serial_only=False, disk_from=None):
        self.tmp = tempfile.mkdtemp(prefix="rioos-gui-")
        self.disk = os.path.join(self.tmp, "disk.img")
        shutil.copy(disk_from or os.path.join(ROOT, "storage", "disk.img"), self.disk)
        self.mon = os.path.join(self.tmp, "mon.sock")
        self.qsock = os.path.join(self.tmp, "qmp.sock")
        args = [find_qemu(), "-M", "virt,gic-version=2,virtualization=on", "-global", "virtio-mmio.force-legacy=false",
                "-cpu", "cortex-a72", "-m", mem, "-display", "none", "-serial", "stdio",
                "-monitor", "unix:%s,server,nowait" % self.mon, "-qmp", "unix:%s,server,nowait" % self.qsock,
                "-kernel", os.path.join(ROOT, "build", "kernel.elf"), "-no-reboot",
                "-drive", "if=none,format=raw,file=%s,id=vd0" % self.disk, "-device", "virtio-blk-device,drive=vd0",
                "-device", "virtio-rng-device"]
        if have_user_net(args[0]): args += ["-netdev", "user,id=n1,ipv4=on,ipv6=off", "-device", "virtio-net-device,netdev=n1"]
        if gpu == "virtio": args += ["-device", "virtio-gpu-device"]
        elif gpu == "ramfb": args += ["-device", "ramfb"]
        if devices: args += ["-device", "virtio-keyboard-device", "-device", "virtio-tablet-device"]
        if fwcfg and display:
            args += ["-fw_cfg", "name=opt/rioos/display,string=%s" % display, "-fw_cfg", "name=opt/rioos/tz,string=%d" % tz]
        if smp: args += ["-smp", str(smp)]
        args += list(extra)
        self.log = ""
        self.pid, self.fd = pty.fork()
        if self.pid == 0:
            os.execv(args[0], args)
        tty.setraw(self.fd)
        self.ms = None; self.qs = None

    def read(self, t=1.0):
        out = b""; end = time.time() + t
        while time.time() < end:
            r, _, _ = select.select([self.fd], [], [], 0.1)
            if r:
                try: out += os.read(self.fd, 65536)
                except OSError: break
        s = out.decode(errors="replace")
        self.log += s
        return s

    def wait_for(self, text, timeout=30):
        end = time.time() + timeout
        start = len(self.log)
        while time.time() < end:
            self.read(0.3)
            if text in self.log[start:]: return True
        return False

    def connect(self):
        self.ms = socket.socket(socket.AF_UNIX)
        for _ in range(100):
            try: self.ms.connect(self.mon); break
            except OSError: time.sleep(0.1)
        time.sleep(0.4); self.ms.recv(4096)
        self.qs = socket.socket(socket.AF_UNIX); self.qs.connect(self.qsock)
        time.sleep(0.3); self.qs.recv(4096)
        self.qs.send(b'{"execute":"qmp_capabilities"}\n'); time.sleep(0.3); self.qs.recv(4096)

    def type(self, line, wait=1.0):
        os.write(self.fd, (line + "\r").encode())
        return self.read(wait)

    def hmp(self, cmd, wait=0.3):
        self.ms.send((cmd + "\n").encode()); time.sleep(wait)
        try:
            self.ms.settimeout(0.3); d = self.ms.recv(65536)
        except Exception: d = b""
        return d.decode(errors="replace")

    def qmp(self, obj):
        self.qs.send((json.dumps(obj) + "\n").encode()); time.sleep(0.05)
        try:
            self.qs.settimeout(0.3); d = self.qs.recv(65536)
        except Exception: d = b""
        return d

    def key(self, *names):
        for n in names: self.hmp("sendkey " + n, 0.15)

    def text(self, s):
        m = {" ": "spc", "\n": "ret", ".": "dot", ",": "comma", "-": "minus", "/": "slash", ":": "shift-semicolon", "+": "shift-equal"}
        for ch in s:
            if ch in m: self.key(m[ch])
            elif ch.isupper(): self.key("shift-" + ch.lower())
            else: self.key(ch)

    def move(self, px, py):
        """pointer to a physical frame buffer pixel"""
        ax = int(px * 32767 / (FB_W - 1)); ay = int(py * 32767 / (FB_H - 1))
        self.qmp({"execute": "input-send-event", "arguments": {"events": [
            {"type": "abs", "data": {"axis": "x", "value": ax}}, {"type": "abs", "data": {"axis": "y", "value": ay}}]}})

    def button(self, down):
        self.qmp({"execute": "input-send-event", "arguments": {"events": [{"type": "btn", "data": {"button": "left", "down": down}}]}})

    def tap(self, px, py, hold=0.08):
        self.move(px, py); time.sleep(0.1); self.button(True); time.sleep(hold); self.button(False); time.sleep(0.12)

    def drag(self, x0, y0, x1, y1, steps=12, step_delay=0.03):
        self.move(x0, y0); time.sleep(0.1); self.button(True); time.sleep(0.08)
        for i in range(1, steps + 1):
            self.move(x0 + (x1 - x0) * i // steps, y0 + (y1 - y0) * i // steps); time.sleep(step_delay)
        time.sleep(0.05); self.button(False); time.sleep(0.15)

    def wheel(self, up=True, n=1):
        for _ in range(n):
            for d in (True, False):
                self.qmp({"execute": "input-send-event", "arguments": {"events": [{"type": "btn", "data": {"button": "wheel-up" if up else "wheel-down", "down": d}}]}})
                time.sleep(0.03)

    def shot(self, path_png):
        ppm = os.path.join(self.tmp, "s.ppm")
        if os.path.exists(ppm): os.unlink(ppm)
        self.hmp("screendump " + ppm, 0.6)
        for _ in range(20):
            if os.path.exists(ppm) and os.path.getsize(ppm) > 100: break
            time.sleep(0.1)
        time.sleep(0.1)
        ppm_to_png(ppm, path_png)
        return read_ppm(ppm)

    def close(self):
        try: os.kill(self.pid, 9)
        except OSError: pass
        try: os.waitpid(self.pid, 0)
        except OSError: pass
        shutil.rmtree(self.tmp, ignore_errors=True)
