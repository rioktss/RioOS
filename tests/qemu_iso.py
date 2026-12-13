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

"""rioos.iso on QEMU: the image must boot RioOS by itself through UEFI firmware (EDK II), with no -kernel and no disk.
Host side: the ISO 9660 / El Torito / FAT16 structure is parsed back and the files in it compared with build/kernel.elf and
storage/disk.img; the build is reproducible; a broken kernel is refused by the loader.  Guest side: boot (QEMU "virt" with virtualization=on, like the run scripts: the kernel talks PSCI over smc),
with SMP, with a persistent MyFS disk attached (wins over the RAM disk) and with a blank disk attached (does not), shell,
file system, a user program, the GUI frame buffer, and poweroff.
needs: build/kernel.elf, storage/disk.img (bash linux/build.sh), clang + lld-link, a UEFI firmware (qemu-efi-aarch64 / EDK2_FW)
usage: python3 tests/qemu_iso.py [session ...]       sessions: image main smp persist blank bad
Prints PASS/FAIL lines and a final 'iso qemu: N checks, M failed' line (exit 1 on any FAIL)."""
import hashlib, os, re, struct, subprocess, sys, tempfile, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qemu_gui_lib import Guest, ROOT, find_firmware  # noqa: E402

KERNEL = os.path.join(ROOT, "build", "kernel.elf")
DISK = os.path.join(ROOT, "storage", "disk.img")
ONLY = [a for a in sys.argv[1:] if a in ("image", "main", "smp", "persist", "blank", "bad")]
TMP = tempfile.mkdtemp(prefix="rioos-iso-")
fails = 0
total = 0


def ok(name, cond, detail=""):
    global fails, total
    total += 1
    if cond: print("  PASS  %s" % name)
    else:
        fails += 1
        print("  FAIL  %s %s" % (name, str(detail)[-500:]))


def want(name):
    return not ONLY or name in ONLY


def sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""): h.update(chunk)
    return h.hexdigest()


def build_iso(out, kernel=KERNEL, disk=DISK, extra=()):
    """the same two steps linux/build-iso.sh does, with other inputs for the negative tests"""
    if kernel == KERNEL and disk == DISK and not extra:
        r = subprocess.run(["bash", os.path.join(ROOT, "linux", "build-iso.sh"), "-o", out], capture_output=True, text=True)
        return r.returncode, r.stdout + r.stderr
    efi = os.path.join(ROOT, "build", "uefi", "BOOTAA64.EFI")
    r = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "mkiso.py"), "-o", out, "--loader", efi, "--kernel", kernel, "--disk", disk, *extra],
                       capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


# ---------------------------------------------------------------------------------------------------------------------------------
# reading the image back: ISO 9660 -> El Torito -> FAT16 -> files
# ---------------------------------------------------------------------------------------------------------------------------------
def parse_iso(path):
    """returns (info dict, fat image bytes)"""
    with open(path, "rb") as f: data = f.read()
    info = {}
    pvd = data[16 * 2048:17 * 2048]
    info["pvd"] = pvd[0] == 1 and pvd[1:6] == b"CD001" and pvd[6] == 1
    info["blocks"] = struct.unpack_from("<I", pvd, 80)[0]
    info["size_ok"] = info["blocks"] * 2048 == len(data) and struct.unpack_from(">I", pvd, 84)[0] == info["blocks"]
    br = data[17 * 2048:18 * 2048]
    info["boot_record"] = br[0] == 0 and br[1:6] == b"CD001" and br[7:30] == b"EL TORITO SPECIFICATION"
    info["terminator"] = data[18 * 2048] == 255 and data[18 * 2048 + 1:18 * 2048 + 6] == b"CD001"
    cat_lba = struct.unpack_from("<I", br, 71)[0]
    cat = data[cat_lba * 2048:cat_lba * 2048 + 64]
    info["val_header"] = cat[0] == 1 and cat[30:32] == b"\x55\xAA"
    info["platform_efi"] = cat[1] == 0xEF
    info["checksum"] = sum(struct.unpack("<16H", cat[0:32])) & 0xFFFF
    info["bootable"] = cat[32] == 0x88 and cat[33] == 0
    efi_lba = struct.unpack_from("<I", cat, 40)[0]
    info["efi_lba"] = efi_lba
    # the same image is reachable as /BOOT/EFIBOOT.IMG;1 through the directory tree
    root_lba = struct.unpack_from("<I", pvd, 156 + 2)[0]
    root = data[root_lba * 2048:(root_lba + 1) * 2048]
    names = []
    pos = 0
    while pos < len(root) and root[pos]:
        ln = root[pos]
        names.append(root[pos + 33:pos + 33 + root[pos + 32]])
        pos += ln
    info["root_names"] = names
    fat = data[efi_lba * 2048:]
    return info, fat


def fat16_read(img, path):
    bps, spc, rsv, nfats, rootent = struct.unpack_from("<HBHBH", img, 11)
    tot16, _, fatsz = struct.unpack_from("<HBH", img, 19)
    tot32 = struct.unpack_from("<I", img, 32)[0]
    total = tot16 or tot32
    root_sectors = rootent * 32 // bps
    data_start = rsv + nfats * fatsz + root_sectors
    clusters = (total - data_start) // spc
    assert 4085 <= clusters < 65525, "not FAT16: %d clusters" % clusters
    fat = struct.unpack_from("<%dH" % (fatsz * bps // 2), img, rsv * bps)

    def chain(c):
        out = []
        while 2 <= c < 0xFFF8:
            out.append(c)
            c = fat[c]
        return out

    def read_dir(raw):
        ents = {}
        for i in range(0, len(raw), 32):
            e = raw[i:i + 32]
            if e[0] == 0: break
            if e[0] == 0xE5 or e[11] == 0x0F or e[11] & 8: continue
            nm = e[:8].decode().rstrip() + ("." + e[8:11].decode().rstrip() if e[8:11].strip() else "")
            ents[nm] = (struct.unpack_from("<H", e, 26)[0], struct.unpack_from("<I", e, 28)[0], bool(e[11] & 0x10))
        return ents

    def cluster_bytes(c): return img[(data_start + (c - 2) * spc) * bps:(data_start + (c - 2) * spc + spc) * bps]

    cur = read_dir(img[(rsv + nfats * fatsz) * bps:data_start * bps])
    parts = path.split("/")
    for i, p in enumerate(parts):
        c, size, isdir = cur[p]
        if i == len(parts) - 1:
            return b"".join(cluster_bytes(x) for x in chain(c))[:size]
        cur = read_dir(b"".join(cluster_bytes(x) for x in chain(c)))
    raise KeyError(path)


# ---------------------------------------------------------------------------------------------------------------------------------
def boot(iso, **kw):
    g = Guest(display="gui", iso=iso, **kw)
    up = g.wait_for("[user@RioOS", 240)
    return g, up


def power_off(g, name):
    g.type("poweroff", 1.0)
    end = time.time() + 40
    done = False
    while time.time() < end:
        g.read(0.3)
        try:
            pid, _ = os.waitpid(g.pid, os.WNOHANG)
        except OSError:
            pid = g.pid
        if pid == g.pid: done = True; break
    ok(name + ": poweroff ends QEMU", done)


def main():
    if not (os.path.exists(KERNEL) and os.path.exists(DISK)):
        print("SKIP: build/kernel.elf or storage/disk.img missing (bash linux/build.sh)"); return 0
    if not find_firmware():
        print("SKIP: no UEFI firmware (qemu-efi-aarch64 / EDK2_FW)"); return 0
    iso = os.path.join(TMP, "rioos.iso")
    rc, out = build_iso(iso)
    ok("build-iso.sh succeeds", rc == 0 and os.path.exists(iso), out)
    if rc != 0: return 1

    if want("image"):
        print("== image structure")
        info, fat = parse_iso(iso)
        ok("ISO 9660 volume descriptor and size", info["pvd"] and info["size_ok"], info)
        ok("El Torito boot record + terminator", info["boot_record"] and info["terminator"], info)
        ok("boot catalog: validation entry, UEFI platform, checksum 0", info["val_header"] and info["platform_efi"] and info["checksum"] == 0, info)
        ok("boot catalog: bootable no-emulation entry", info["bootable"], info)
        ok("ISO tree lists BOOT and README.TXT", b"BOOT" in info["root_names"] and b"README.TXT;1" in info["root_names"], info["root_names"])
        ok("boot image starts with a FAT boot sector", fat[510:512] == b"\x55\xAA" and fat[54:59] == b"FAT16", fat[:64])
        ok("EFI/BOOT/BOOTAA64.EFI is a PE image", fat16_read(fat, "EFI/BOOT/BOOTAA64.EFI")[:2] == b"MZ")
        k = fat16_read(fat, "RIOOS/KERNEL.ELF")
        ok("RIOOS/KERNEL.ELF == build/kernel.elf", hashlib.sha256(k).hexdigest() == sha(KERNEL))
        d = fat16_read(fat, "RIOOS/DISK.IMG")
        ok("RIOOS/DISK.IMG == storage/disk.img", hashlib.sha256(d).hexdigest() == sha(DISK))
        iso2 = os.path.join(TMP, "rioos2.iso")
        rc2, out2 = build_iso(iso2)
        ok("the build is reproducible (same sha256)", rc2 == 0 and sha(iso) == sha(iso2), out2)
        bad_disk = os.path.join(TMP, "odd.img")
        with open(bad_disk, "wb") as f: f.write(b"\0" * 1000)
        rc3, out3 = build_iso(os.path.join(TMP, "odd.iso"), disk=bad_disk)
        ok("mkiso refuses a disk image that is not a multiple of 512 bytes", rc3 != 0 and "multiple of 512" in out3, out3)
        # the reported failure: a kernel.elf of the right size whose head is zero (interrupted link) must never be packed into an ISO
        with open(KERNEL, "rb") as f: kdata = f.read()
        zhead = os.path.join(TMP, "zero-head.elf")
        with open(zhead, "wb") as f: f.write(b"\0" * (3 << 20) + kdata[3 << 20:])
        zout = os.path.join(TMP, "zero-head.iso")
        rc4, out4 = build_iso(zout, kernel=zhead)
        ok("mkiso refuses a kernel.elf whose first 3 MiB are zero", rc4 != 0 and "ELF magic" in out4 and not os.path.exists(zout), out4)
        trunc = os.path.join(TMP, "trunc.elf")
        with open(trunc, "wb") as f: f.write(kdata[:len(kdata) // 2])
        rc5, out5 = build_iso(os.path.join(TMP, "trunc.iso"), kernel=trunc)
        ok("mkiso refuses a truncated kernel.elf", rc5 != 0 and "truncated" in out5, out5)
        ztail = os.path.join(TMP, "zero-tail.elf")
        with open(ztail, "wb") as f: f.write(kdata[:len(kdata) - (1 << 20)] + b"\0" * (1 << 20))
        rc6, out6 = build_iso(os.path.join(TMP, "zero-tail.iso"), kernel=ztail)
        ok("mkiso refuses a kernel.elf whose tail (section headers) is zero", rc6 != 0 and "section" in out6, out6)
        ok("mkiso tells how to rebuild", "linux/build.sh --clean" in out4)
        ok("mkiso reports what it verified inside the image (kernel size + sha256)", "verified inside the image: KERNEL.ELF %d B (%s)" % (len(kdata), hashlib.sha256(kdata).hexdigest()[:16]) in out2, out2)

    if want("main"):
        print("== boot from rioos.iso only (EL2, virtio-gpu)")
        g, up = boot(iso)
        try:
            ok("firmware starts the loader, which loads kernel and disk", all(s in g.log for s in ("RioOS UEFI loader", "kernel.elf loaded", "disk.img loaded", "Starting the kernel...")), g.log[-800:])
            ok("kernel banner after the loader", "RioOS v1." in g.log and up, g.log[-800:])
            ok("root disk is the RAM disk from the ISO", "Storage: root disk is the RAM disk loaded from rioos.iso" in g.log)
            ok("file system mounted from the RAM disk", "FS: filesystem mounted" in g.log)
            ok("no virtio-blk disk was needed", "no modern virtio-blk device found" in g.log)
            out = g.type("mount", 2.0)
            ok("mount: block device is the RAM disk, session is live", "RAM disk from rioos.iso (ready)" in out and "live (RAM disk from rioos.iso" in out, out)
            out = g.type("echo iso-hello > /home/user/iso.txt", 1.5) + g.type("cat /home/user/iso.txt", 1.5)
            ok("write + read a file on the RAM disk", "iso-hello" in out.split("cat /home/user/iso.txt")[-1], out)
            out = g.type("ls /bin | grep elf | wc -l", 2.0)
            n = re.findall(r"\n(\d+)\r", out)
            ok("the application programs from disk.img are present", bool(n) and int(n[-1]) >= 20, out)
            out = g.type("hello | upper", 3.0)
            ok("a user program runs (hello | upper)", "HELLO" in out.upper() and "Unknown command" not in out, out)
            out = g.type("display status", 2.0)
            m = re.search(r"frames (\d+)", out)
            ok("GUI is running on the virtio-gpu frame buffer", "virtio-gpu 1024x768" in out and m and int(m.group(1)) > 0, out)
            g.connect()
            time.sleep(1.0)
            w, h, pix = g.shot(os.path.join(TMP, "iso-gui.png"))
            ok("the screen shows a picture (not blank)", w == 1024 and h == 768 and len(set(pix[:60000])) > 3, (w, h))
            power_off(g, "main")
        finally:
            g.close()

    if want("smp"):
        print("== boot with 4 CPUs")
        g, up = boot(iso, smp=4)
        try:
            ok("secondary CPUs released via PSCI after a firmware boot", up and "SMP: secondary CPUs released via PSCI." in g.log, g.log[-600:])
            out = g.type("hello | upper", 3.0)
            ok("shell works with SMP", "HELLO" in out.upper(), out)
            power_off(g, "smp")
        finally:
            g.close()

    if want("persist"):
        print("== a disk with a MyFS attached to the ISO boot")
        g, up = boot(iso, persist=True)
        try:
            ok("the attached MyFS disk wins over the RAM disk", up and "an attached disk already holds a MyFS" in g.log and "root disk is the RAM disk" not in g.log, g.log[-700:])
            out = g.type("mount", 2.0)
            ok("mount: virtio-blk, persistent", "virtio-blk (ready)" in out and "persistent (disk-backed)" in out, out)
            g.type("echo kept > /home/user/keep.txt", 1.5)
            g.type("sync", 1.5)
            power_off(g, "persist")
            with open(g.disk, "rb") as f: raw = f.read()
            ok("the write reached the attached disk image", b"kept" in raw)
        finally:
            g.close()

    if want("blank"):
        print("== a blank disk attached to the ISO boot")
        blank = os.path.join(TMP, "blank.img")
        with open(blank, "wb") as f: f.write(b"\0" * (16 * 1024 * 1024))
        g, up = boot(iso, persist=True, disk_from=blank)
        try:
            ok("a disk without MyFS does not replace the RAM disk", up and "Storage: root disk is the RAM disk loaded from rioos.iso" in g.log, g.log[-700:])
            out = g.type("ls /bin | grep elf | wc -l", 2.0)
            n = re.findall(r"\n(\d+)\r", out)
            ok("applications still available", bool(n) and int(n[-1]) >= 20, out)
            power_off(g, "blank")
        finally:
            g.close()

    if want("bad"):
        print("== loader refuses a broken kernel")
        fake = os.path.join(TMP, "fake.elf")
        with open(fake, "wb") as f: f.write(b"not an elf file " * 100)
        bad = os.path.join(TMP, "bad.iso")
        rc, out = build_iso(bad, kernel=fake, extra=("--skip-elf-check",))
        ok("ISO with a fake kernel builds", rc == 0, out)
        g = Guest(display="gui", iso=bad)
        try:
            found = g.wait_for("is not a little-endian AArch64 ELF64", 120)
            ok("loader shows the first bytes it found", "first bytes of" in g.log and "6e 6f 74 20" in g.log, g.log[-600:])
            ok("loader reports the broken KERNEL.ELF", found, g.log[-600:])
            ok("the kernel was not started", "RioOS v1." not in g.log and "Starting the kernel..." not in g.log)
        finally:
            g.close()

    print("\niso qemu: %d checks, %d failed" % (total, fails))
    return 1 if fails else 0


if __name__ == "__main__":
    try:
        rc = main()
    finally:
        import shutil
        shutil.rmtree(TMP, ignore_errors=True)
    sys.exit(rc)
