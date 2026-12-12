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
#
"""mkiso.py - build rioos.iso without xorriso/mtools: an ISO 9660 image with one El Torito UEFI boot entry.

The boot image is a FAT16 volume (the "EFI System Partition" of the CD) that holds
    /EFI/BOOT/BOOTAA64.EFI   the RioOS UEFI loader (boot/uefi/loader.c)
    /RIOOS/KERNEL.ELF        build/kernel.elf
    /RIOOS/DISK.IMG          storage/disk.img  (becomes the RAM-disk root filesystem)
so the CD is the only thing a UEFI machine (QEMU "virt" + EDK II) needs to boot RioOS.

Usage:  mkiso.py -o rioos.iso --loader BOOTAA64.EFI --kernel kernel.elf --disk disk.img [--label RIOOS]
Output is deterministic (fixed timestamps), standard library only."""

import argparse
import os
import struct
import sys

SECTOR = 512
CD_SECTOR = 2048
FIXED_DATE = (2026, 1, 1, 0, 0, 0)          # reproducible builds


# ---------------------------------------------------------------------------------------------------------------- FAT16
class Fat16:
    """Tiny FAT16 writer: every file is stored contiguously, names must be valid 8.3 (upper case)."""

    def __init__(self, files, label="RIOOS"):
        # files: {"EFI/BOOT/BOOTAA64.EFI": bytes-like or path}; sizes are taken before building
        self.label = label.upper()[:11].ljust(11)
        self.entries = {}
        for path, src in files.items():
            size = src[1] if isinstance(src, tuple) else len(src)
            self.entries[path] = (src, size)
        dirs = {""}
        for path in self.entries:
            parts = path.split("/")
            for i in range(1, len(parts)):
                dirs.add("/".join(parts[:i]))
        self.dirs = sorted(dirs, key=lambda d: (d.count("/"), d)) if dirs else [""]

    @staticmethod
    def short_name(name):
        base, dot, ext = name.partition(".")
        if not (1 <= len(base) <= 8 and len(ext) <= 3) or name != name.upper():
            raise ValueError("not an upper-case 8.3 name: " + name)
        return (base.ljust(8) + ext.ljust(3)).encode("ascii")

    def build(self):
        # pick the cluster size so that the cluster count stays inside the FAT16 range [4096, 65000]
        for spc in (1, 2, 4, 8, 16, 32, 64):
            csize = spc * SECTOR
            need = sum(-(-size // csize) for _, size in self.entries.values())
            need += len([d for d in self.dirs if d]) + 8
            clusters = max(need + need // 50 + 64, 4096)
            if clusters <= 65000:
                break
        else:
            raise SystemExit("mkiso: contents too large for a FAT16 boot image")
        fat_sectors = -(-((clusters + 2) * 2) // SECTOR)
        reserved, nfats, root_entries = 4, 2, 512
        root_sectors = root_entries * 32 // SECTOR
        data_start = reserved + nfats * fat_sectors + root_sectors
        total = data_start + clusters * spc
        img = bytearray(total * SECTOR)
        fat = [0] * (clusters + 2)
        fat[0], fat[1] = 0xFFF8, 0xFFFF

        # boot sector
        bs = bytearray(SECTOR)
        bs[0:3] = b"\xEB\x3C\x90"
        bs[3:11] = b"RIOOS   "
        struct.pack_into("<HBHBHHBHHHII", bs, 11, SECTOR, spc, reserved, nfats, root_entries,
                         total if total < 65536 else 0, 0xF8, fat_sectors, 63, 255, 0, 0 if total < 65536 else total)
        struct.pack_into("<BBBI", bs, 36, 0x80, 0, 0x29, 0x52494F53)
        bs[43:54] = self.label.encode("ascii")
        bs[54:62] = b"FAT16   "
        bs[510:512] = b"\x55\xAA"
        img[0:SECTOR] = bs

        next_cluster = [2]

        def alloc(count):
            first = next_cluster[0]
            if first - 2 + count > clusters:
                raise SystemExit("mkiso: FAT image overflow")
            for i in range(count):
                fat[first + i] = first + i + 1 if i + 1 < count else 0xFFFF
            next_cluster[0] += count
            return first

        def cluster_off(c):
            return (data_start + (c - 2) * spc) * SECTOR

        y, mo, d, hh, mi, ss = FIXED_DATE
        fdate = ((y - 1980) << 9) | (mo << 5) | d
        ftime = (hh << 11) | (mi << 5) | (ss // 2)

        def dirent(name11, attr, cluster, size):
            return struct.pack("<11sBBBHHHHHHHI", name11, attr, 0, 0, ftime, fdate, fdate, 0, ftime, fdate, cluster, size)

        # directories first (one cluster each is plenty: a handful of entries)
        dir_cluster = {"": 0}
        dir_data = {"": bytearray()}
        for dname in self.dirs:
            if dname == "":
                continue
            dir_cluster[dname] = alloc(1)
            dir_data[dname] = bytearray()
        for dname in self.dirs:
            parent = dname.rpartition("/")[0] if dname else ""
            if dname:
                dir_data[dname] += dirent(b".          ", 0x10, dir_cluster[dname], 0)
                dir_data[dname] += dirent(b"..         ", 0x10, dir_cluster[parent], 0)
        for dname in self.dirs:
            if not dname:
                continue
            parent, _, leaf = dname.rpartition("/")
            dir_data[parent] += dirent(self.short_name(leaf), 0x10, dir_cluster[dname], 0)

        # files
        for path in sorted(self.entries):
            src, size = self.entries[path]
            parent, _, leaf = path.rpartition("/")
            count = max(1, -(-size // (spc * SECTOR))) if size else 0
            first = alloc(count) if count else 0
            if size:
                off = cluster_off(first)
                if isinstance(src, tuple):
                    with open(src[0], "rb") as f:
                        data = f.read()
                    if len(data) != size:
                        raise SystemExit("mkiso: file changed while building: " + src[0])
                else:
                    data = src
                img[off:off + size] = data
            dir_data[parent] += dirent(self.short_name(leaf), 0x20, first, size)

        # volume label entry in the root directory, then write the directories out
        root = bytearray(dirent(self.label.encode("ascii"), 0x08, 0, 0)) + dir_data[""]
        if len(root) > root_entries * 32:
            raise SystemExit("mkiso: root directory overflow")
        root_off = (reserved + nfats * fat_sectors) * SECTOR
        img[root_off:root_off + len(root)] = root
        for dname in self.dirs:
            if dname:
                data = dir_data[dname]
                if len(data) > spc * SECTOR:
                    raise SystemExit("mkiso: directory overflow: " + dname)
                off = cluster_off(dir_cluster[dname])
                img[off:off + len(data)] = data

        fat_bytes = struct.pack("<%dH" % len(fat), *fat) + b"\x00" * (fat_sectors * SECTOR - len(fat) * 2)
        for i in range(nfats):
            off = (reserved + i * fat_sectors) * SECTOR
            img[off:off + len(fat_bytes)] = fat_bytes
        return bytes(img)


# ------------------------------------------------------------------------------------------------------------- ISO 9660
def both16(v):
    return struct.pack("<H", v) + struct.pack(">H", v)


def both32(v):
    return struct.pack("<I", v) + struct.pack(">I", v)


def dtime7():
    y, mo, d, hh, mi, ss = FIXED_DATE
    return bytes([y - 1900, mo, d, hh, mi, ss, 0])


def dtime17():
    y, mo, d, hh, mi, ss = FIXED_DATE
    return ("%04d%02d%02d%02d%02d%02d00" % (y, mo, d, hh, mi, ss)).encode("ascii") + b"\x00"


def dir_record(name, lba, size, is_dir):
    fi = name if isinstance(name, bytes) else name.encode("ascii")
    length = 33 + len(fi)
    pad = length & 1
    rec = struct.pack("<BB", length + pad, 0) + both32(lba) + both32(size) + dtime7()
    rec += struct.pack("<BBB", 2 if is_dir else 0, 0, 0) + both16(1) + struct.pack("<B", len(fi)) + fi + (b"\x00" if pad else b"")
    return rec


def pad_text(text, n):
    return text.encode("ascii").ljust(n, b" ")[:n]


def build_iso(efi_image, label, readme):
    sectors = lambda n: -(-n // CD_SECTOR)
    # fixed layout (LBA in 2048-byte sectors)
    lba_pvd, lba_boot, lba_term = 16, 17, 18
    lba_ptl, lba_ptm, lba_root, lba_bootdir, lba_cat, lba_readme = 19, 20, 21, 22, 23, 24
    lba_efi = 32
    efi_secs = sectors(len(efi_image))
    total = lba_efi + efi_secs

    out = bytearray(total * CD_SECTOR)

    def put(lba, data):
        out[lba * CD_SECTOR:lba * CD_SECTOR + len(data)] = data

    # directories
    root = dir_record(b"\x00", lba_root, CD_SECTOR, True) + dir_record(b"\x01", lba_root, CD_SECTOR, True)
    root += dir_record("BOOT", lba_bootdir, CD_SECTOR, True)
    root += dir_record("README.TXT;1", lba_readme, len(readme), False)
    bootd = dir_record(b"\x00", lba_bootdir, CD_SECTOR, True) + dir_record(b"\x01", lba_root, CD_SECTOR, True)
    bootd += dir_record("EFIBOOT.IMG;1", lba_efi, len(efi_image), False)
    put(lba_root, root)
    put(lba_bootdir, bootd)
    put(lba_readme, readme)

    # path tables
    def ptable(little):
        e = b""
        for name, ext, parent in ((b"\x00", lba_root, 1), (b"BOOT", lba_bootdir, 1)):
            rec = struct.pack("<BB", len(name), 0) if little else struct.pack(">BB", len(name), 0)
            rec = struct.pack("B", len(name)) + b"\x00" + (struct.pack("<I", ext) if little else struct.pack(">I", ext))
            rec += struct.pack("<H", parent) if little else struct.pack(">H", parent)
            rec += name + (b"\x00" if len(name) & 1 else b"")
            e += rec
        return e

    ptl, ptm = ptable(True), ptable(False)
    put(lba_ptl, ptl)
    put(lba_ptm, ptm)

    # primary volume descriptor
    pvd = bytearray(CD_SECTOR)
    pvd[0:8] = b"\x01CD001\x01\x00"
    pvd[8:40] = pad_text("RIOOS", 32)
    pvd[40:72] = pad_text(label, 32)
    pvd[80:88] = both32(total)
    pvd[120:124] = both16(1)
    pvd[124:128] = both16(1)
    pvd[128:132] = both16(CD_SECTOR)
    pvd[132:140] = both32(len(ptl))
    pvd[140:144] = struct.pack("<I", lba_ptl)
    pvd[148:152] = struct.pack(">I", lba_ptm)
    pvd[156:190] = dir_record(b"\x00", lba_root, CD_SECTOR, True)
    pvd[190:318] = pad_text("", 128)
    pvd[318:446] = pad_text("", 128)
    pvd[446:574] = pad_text("", 128)
    pvd[574:702] = pad_text("RioOS build tools (tools/mkiso.py)", 128)
    pvd[702:739] = pad_text("", 37)
    pvd[739:776] = pad_text("", 37)
    pvd[776:813] = pad_text("", 37)
    pvd[813:830] = dtime17()
    pvd[830:847] = dtime17()
    pvd[847:864] = b"0000000000000000\x00"
    pvd[864:881] = dtime17()
    pvd[881] = 1
    put(lba_pvd, pvd)

    # El Torito boot record + terminator
    br = bytearray(CD_SECTOR)
    br[0:7] = b"\x00CD001\x01"
    br[7:39] = b"EL TORITO SPECIFICATION".ljust(32, b"\x00")
    br[71:75] = struct.pack("<I", lba_cat)
    put(lba_boot, br)
    term = bytearray(CD_SECTOR)
    term[0:7] = b"\xFFCD001\x01"
    put(lba_term, term)

    # boot catalog: validation entry (platform 0xEF = UEFI) + one bootable no-emulation entry -> the FAT image
    cat = bytearray(CD_SECTOR)
    cat[0] = 1
    cat[1] = 0xEF
    cat[4:28] = b"RIOOS UEFI".ljust(24, b"\x00")
    cat[30], cat[31] = 0x55, 0xAA
    s = sum(struct.unpack("<16H", bytes(cat[0:32]))) & 0xFFFF
    struct.pack_into("<H", cat, 28, (-s) & 0xFFFF)
    cat[32] = 0x88
    cat[33] = 0
    struct.pack_into("<HBBHI", cat, 34, 0, 0, 0, min(len(efi_image) // SECTOR, 0xFFFF), lba_efi)
    put(lba_cat, cat)

    put(lba_efi, efi_image)
    return bytes(out)


def main():
    ap = argparse.ArgumentParser(description="build rioos.iso (UEFI-bootable El Torito ISO, no external tools)")
    ap.add_argument("-o", "--output", required=True)
    ap.add_argument("--loader", required=True, help="BOOTAA64.EFI (UEFI loader)")
    ap.add_argument("--kernel", required=True, help="build/kernel.elf")
    ap.add_argument("--disk", required=True, help="storage/disk.img")
    ap.add_argument("--label", default="RIOOS")
    a = ap.parse_args()

    for p in (a.loader, a.kernel, a.disk):
        if not os.path.isfile(p) or os.path.getsize(p) == 0:
            sys.exit("mkiso: missing or empty input: " + p)
    if os.path.getsize(a.disk) % 512:
        sys.exit("mkiso: disk image size must be a multiple of 512")

    files = {
        "EFI/BOOT/BOOTAA64.EFI": (a.loader, os.path.getsize(a.loader)),
        "RIOOS/KERNEL.ELF": (a.kernel, os.path.getsize(a.kernel)),
        "RIOOS/DISK.IMG": (a.disk, os.path.getsize(a.disk)),
    }
    fat = Fat16(files, a.label).build()
    readme = (b"RioOS bootable image (UEFI, AArch64)\r\n"
              b"Boot it with QEMU virt + EDK II firmware; see docs/BUILD_AND_RUN.md (linux/run-iso.sh).\r\n"
              b"The boot image is the El Torito FAT volume: EFI/BOOT/BOOTAA64.EFI, RIOOS/KERNEL.ELF, RIOOS/DISK.IMG.\r\n")
    iso = build_iso(fat, a.label.upper(), readme)
    tmp = a.output + ".tmp"
    with open(tmp, "wb") as f:
        f.write(iso)
    os.replace(tmp, a.output)
    print("mkiso: %s (%d MiB): loader %d B, kernel %d B, disk %d B" % (a.output, len(iso) >> 20,
          os.path.getsize(a.loader), os.path.getsize(a.kernel), os.path.getsize(a.disk)))


if __name__ == "__main__":
    main()
