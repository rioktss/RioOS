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
#

"""Smoke test for rioos.iso (used by CI before the image is published): QEMU "virt" + UEFI firmware + the ISO as the only
medium; passes when the UEFI loader starts the kernel, the root disk comes from the ISO and the shell prompt appears.
usage: python3 tests/iso_smoke.py [rioos.iso] [timeout-seconds]        env: QEMU (default: qemu-system-aarch64), EDK2_FW (firmware file)"""
import os, select, shutil, subprocess, sys, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qemu_gui_lib import find_firmware, find_qemu, ROOT  # noqa: E402


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build", "rioos.iso")
    limit = float(sys.argv[2]) if len(sys.argv) > 2 else 300.0
    fw = find_firmware()
    qemu = find_qemu()
    if not os.path.isfile(iso): print("ISO smoke: FAIL - %s not found" % iso); return 1
    if not fw: print("ISO smoke: FAIL - no UEFI firmware (install qemu-efi-aarch64 or set EDK2_FW)"); return 1
    if not shutil.which(qemu) and not os.path.exists(qemu): print("ISO smoke: FAIL - qemu-system-aarch64 not found"); return 1
    args = [qemu, "-M", "virt,gic-version=2,virtualization=on", "-global", "virtio-mmio.force-legacy=false", "-cpu", "cortex-a72", "-m", "256M",
            "-bios", fw, "-nographic", "-monitor", "none", "-no-reboot",
            "-drive", "if=none,id=cd0,media=cdrom,format=raw,readonly=on,file=" + iso,
            "-device", "virtio-scsi-pci", "-device", "scsi-cd,drive=cd0", "-device", "virtio-rng-device"]
    p = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    log = b""
    start = time.time()
    steps = [b"RioOS UEFI loader", b"kernel.elf loaded", b"disk.img loaded", b"Starting the kernel...",
             b"Storage: root disk is the RAM disk loaded from rioos.iso", b"FS: filesystem mounted", b"Welcome to RioOS!", b"[user@RioOS"]
    done = False
    try:
        while time.time() - start < limit and p.poll() is None:
            r, _, _ = select.select([p.stdout], [], [], 1.0)
            if r:
                chunk = os.read(p.stdout.fileno(), 65536)
                if not chunk: break
                log += chunk
            if all(s in log for s in steps): done = True; break
        if done:
            try:
                p.stdin.write(b"poweroff\r"); p.stdin.flush()
                p.wait(timeout=30)
            except Exception:
                pass
    finally:
        if p.poll() is None: p.kill()
        p.wait()
    text = log.decode(errors="replace")
    if done:
        print("ISO smoke: OK (%.0f s) - UEFI loader -> kernel -> RAM-disk root -> shell" % (time.time() - start))
        return 0
    missing = [s.decode() for s in steps if s not in log]
    print("ISO smoke: FAIL - missing: %s\n---- last output ----\n%s" % (", ".join(missing), text[-2500:]))
    return 1


if __name__ == "__main__":
    sys.exit(main())
