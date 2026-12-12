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


def find_firmware():
    """UEFI firmware for the rioos.iso boot tests: $EDK2_FW, the copy next to the QEMU build, or a distribution package"""
    cands = [os.environ.get("EDK2_FW", ""), "/tmp/claude-0/iso/edk2-aarch64-code.fd",
             "/usr/share/qemu-efi-aarch64/QEMU_EFI.fd", "/usr/share/AAVMF/AAVMF_CODE.fd", "/usr/share/edk2/aarch64/QEMU_EFI.fd"]
    for c in cands:
        if c and os.path.exists(c): return c
    bz = "/home/claude/work/qemu/qemu-src/pc-bios/edk2-aarch64-code.fd.bz2"
    if os.path.exists(bz):
        import bz2
        out = os.path.join(tempfile.gettempdir(), "edk2-aarch64-code.fd")
        if not os.path.exists(out):
            with open(out, "wb") as f: f.write(bz2.open(bz).read())
        return out
    return None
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
    def __init__(self, display="gui", gpu="virtio", extra=(), tz=420, mem="256M", smp=None, fwcfg=True, keep_disk=False,
                 devices=True, serial_only=False, disk_from=None, touch=None, usernet=True, iso=None, el2=True, persist=None):
        self.tmp = tempfile.mkdtemp(prefix="rioos-gui-")
        self.disk = os.path.join(self.tmp, "disk.img")
        shutil.copy(disk_from or os.path.join(ROOT, "storage", "disk.img"), self.disk)
        self.mon = os.path.join(self.tmp, "mon.sock")
        self.qsock = os.path.join(self.tmp, "qmp.sock")
        # iso: boot rioos.iso through UEFI firmware instead of -kernel (the CD is the only boot medium; no virtio-blk root disk unless
        # persist=True, which attaches a copy of storage/disk.img the way a -kernel run would); el2=False starts at EL1 (no virtualization=on)
        self.iso = iso
        machine = "virt,gic-version=2" + (",virtualization=on" if el2 else "")
        args = [find_qemu(), "-M", machine, "-global", "virtio-mmio.force-legacy=false",
                "-cpu", "cortex-a72", "-m", mem, "-display", "none", "-serial", "stdio",
                "-monitor", "unix:%s,server,nowait" % self.mon, "-qmp", "unix:%s,server,nowait" % self.qsock, "-no-reboot"]
        if iso:
            fw = find_firmware()
            if not fw: raise RuntimeError("no UEFI firmware (set EDK2_FW)")
            args += ["-bios", fw, "-drive", "if=none,id=cd,media=cdrom,format=raw,readonly=on,file=%s" % iso,
                     "-device", "virtio-scsi-pci", "-device", "scsi-cd,drive=cd"]
            if persist: args += ["-drive", "if=none,format=raw,file=%s,id=vd0" % self.disk, "-device", "virtio-blk-device,drive=vd0"]
        else:
            args += ["-kernel", os.path.join(ROOT, "build", "kernel.elf"),
                     "-drive", "if=none,format=raw,file=%s,id=vd0" % self.disk, "-device", "virtio-blk-device,drive=vd0"]
        args += ["-device", "virtio-rng-device"]
        if usernet and have_user_net(args[0]): args += ["-netdev", "user,id=n1,ipv4=on,ipv6=off", "-device", "virtio-net-device,netdev=n1"]
        if gpu == "virtio": args += ["-device", "virtio-gpu-device"]
        elif gpu == "ramfb": args += ["-device", "ramfb"]
        # touch screen (virtio-multitouch), as the run scripts add it: after the tablet. Modes of RIOOS_TEST_TOUCH:
        #   1 / only: the device is there, taps and drags use the mouse / the fingers;  first / first-only: the same with the device BEFORE the tablet
        # (QEMU sends mouse buttons and the wheel to the input device it activated last, so both orders must work)
        # (default: the device is there, like the run scripts add it; RIOOS_TEST_TOUCH=0 leaves it out)
        mode = os.environ.get("RIOOS_TEST_TOUCH", "1")
        if touch is None: touch = mode != "0"
        self.touch_dev = bool(touch and devices)
        self.touch_first = bool(self.touch_dev and (touch == "first" or (touch is True and mode.startswith("first"))))
        self.touch_only = self.touch_dev and mode.endswith("only")
        if devices:
            args += ["-device", "virtio-keyboard-device"]
            if self.touch_first: args += ["-device", "virtio-multitouch-device"]
            args += ["-device", "virtio-tablet-device"]
            if self.touch_dev and not self.touch_first: args += ["-device", "virtio-multitouch-device"]
        self.fingers = {}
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
        m = {" ": "spc", "\n": "ret", ".": "dot", ",": "comma", "-": "minus", "/": "slash", ":": "shift-semicolon", "+": "shift-equal",
             "?": "shift-slash", "=": "equal", "&": "shift-7", "_": "shift-minus", "%": "shift-5", "#": "shift-3", "~": "shift-grave_accent"}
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
        if self.touch_only: return self.touch_tap(px, py, hold)
        self.move(px, py); time.sleep(0.1); self.button(True); time.sleep(hold); self.button(False); time.sleep(0.12)

    def drag(self, x0, y0, x1, y1, steps=12, step_delay=0.03):
        if self.touch_only: return self.touch_drag(x0, y0, x1, y1, steps, step_delay)
        self.move(x0, y0); time.sleep(0.1); self.button(True); time.sleep(0.08)
        for i in range(1, steps + 1):
            self.move(x0 + (x1 - x0) * i // steps, y0 + (y1 - y0) * i // steps); time.sleep(step_delay)
        time.sleep(0.05); self.button(False); time.sleep(0.15)

    # ---- touch (what QEMU's GTK window sends for fingers: one frame per change, all active slots every time) ----
    def _touch_frame(self, num_slot, kind):
        """kind: begin | update | end for slot num_slot; the other active slots are re-sent as updates, like console_handle_touch_event"""
        ev = []
        for i in range(10):
            f = self.fingers.get(i)
            if f is None: continue
            t = kind if i == num_slot else "update"
            if t == "end":
                ev.append({"type": "mtt", "data": {"type": "end", "slot": i, "tracking-id": -1, "axis": "x", "value": 0}})
                continue
            ev.append({"type": "mtt", "data": {"type": t, "slot": i, "tracking-id": f[2], "axis": "x", "value": 0}})
            ev.append({"type": "btn", "data": {"button": "touch", "down": True}})
            ev.append({"type": "mtt", "data": {"type": "data", "slot": i, "tracking-id": f[2], "axis": "x", "value": f[0]}})
            ev.append({"type": "mtt", "data": {"type": "data", "slot": i, "tracking-id": f[2], "axis": "y", "value": f[1]}})
        if ev: self.qmp({"execute": "input-send-event", "arguments": {"events": ev}})

    @staticmethod
    def _norm(px, py):
        return int(px * 32767 / (FB_W - 1)), int(py * 32767 / (FB_H - 1))

    def touch_down(self, px, py, slot=0):
        ax, ay = self._norm(px, py)
        self.fingers[slot] = [ax, ay, slot]
        self._touch_frame(slot, "begin")

    def touch_move(self, px, py, slot=0):
        if slot not in self.fingers: return
        ax, ay = self._norm(px, py)
        self.fingers[slot][0] = ax; self.fingers[slot][1] = ay
        self._touch_frame(slot, "update")

    def touch_up(self, slot=0):
        if slot not in self.fingers: return
        self._touch_frame(slot, "end")
        del self.fingers[slot]

    def touch_tap(self, px, py, hold=0.08):
        self.touch_down(px, py); time.sleep(hold); self.touch_up(); time.sleep(0.12)

    def touch_drag(self, x0, y0, x1, y1, steps=12, step_delay=0.03):
        self.touch_down(x0, y0); time.sleep(0.08)
        for i in range(1, steps + 1):
            self.touch_move(x0 + (x1 - x0) * i // steps, y0 + (y1 - y0) * i // steps); time.sleep(step_delay)
        time.sleep(0.05); self.touch_up(); time.sleep(0.15)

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
