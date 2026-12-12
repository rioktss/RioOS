#!/usr/bin/env bash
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
# Boot RioOS from build/rioos.iso ONLY (the CD holds the kernel and the disk image): QEMU "virt" + UEFI firmware (EDK II) + the ISO as a
# CD-ROM. Nothing else is needed: no -kernel, no disk file. The root file system is the disk image inside the ISO, loaded into RAM by
# the UEFI loader, so it is a live session (changes are lost at power-off); see RIOOS_DISK for a persistent disk.
#
#   bash linux/build.sh && bash linux/build-iso.sh     build/rioos.iso  (CI publishes the same file in the GitHub release)
#   bash linux/run-iso.sh [path/to/rioos.iso]          serial console in this terminal (like run.sh)
#   RIOOS_GUI=1 bash linux/run-iso.sh                  GUI window (like run-gui.sh; needs a desktop session)
#
#   RIOOS_FW=<file>      UEFI firmware (edk2-aarch64-code.fd / QEMU_EFI.fd / AAVMF_CODE.fd); found automatically in the usual places
#   RIOOS_DISK=<img>     attach a disk image: if it already holds a RioOS file system (e.g. a copy of storage/disk.img) it becomes "/"
#                        and everything is saved on it; a blank image is ignored (the RAM disk of the ISO is used)
#   RIOOS_FWD, RIOOS_MEM, RIOOS_CPU, QEMU: as in run.sh        RIOOS_DISPLAY=gtk|sdl, RIOOS_TZ: as in run-gui.sh
# The kernel is built for QEMU "virt" with virtualization=on and 256 MiB of RAM (PSCI over smc); do not change those.
set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
cd "$PROJECT_ROOT"

QEMU="${QEMU:-qemu-system-aarch64}"
ISO="${1:-${RIOOS_ISO:-build/rioos.iso}}"
MEM="${RIOOS_MEM:-256M}"
CPU="${RIOOS_CPU:-cortex-a72}"
NETFWD=""
if [ -n "${RIOOS_FWD-tcp::8080-:8080,tcp::2121-:21}" ]; then
    IFS=',' read -ra _fw <<< "${RIOOS_FWD-tcp::8080-:8080,tcp::2121-:21}"
    for _r in "${_fw[@]}"; do NETFWD="${NETFWD},hostfwd=${_r}"; done
fi

command -v "$QEMU" >/dev/null 2>&1 || {
    echo "ERROR: qemu-system-aarch64 not found." >&2
    echo "  Debian/Ubuntu: sudo apt install qemu-system-arm qemu-efi-aarch64     Arch: sudo pacman -S qemu-system-aarch64 edk2-aarch64" >&2
    exit 1
}
[[ -f "$ISO" ]] || { echo "ERROR: $ISO not found. Run: bash linux/build.sh && bash linux/build-iso.sh (or download rioos.iso from the GitHub release)." >&2; exit 1; }

find_fw() {
    local c qdir
    if [ -n "${RIOOS_FW:-}" ]; then printf '%s' "$RIOOS_FW"; return; fi
    qdir="$(dirname "$(command -v "$QEMU")")/.."
    for c in "$qdir/share/qemu/edk2-aarch64-code.fd" /usr/share/qemu/edk2-aarch64-code.fd /usr/share/qemu-efi-aarch64/QEMU_EFI.fd \
             /usr/share/AAVMF/AAVMF_CODE.fd /usr/share/edk2/aarch64/QEMU_EFI.fd /usr/share/edk2/aarch64/QEMU_CODE.fd \
             /usr/local/share/qemu/edk2-aarch64-code.fd /opt/homebrew/share/qemu/edk2-aarch64-code.fd \
             "${PREFIX:-/nonexistent}/share/qemu/edk2-aarch64-code.fd"; do
        [ -f "$c" ] && { printf '%s' "$c"; return; }
    done
    return 1
}
FW="$(find_fw || true)"
[ -n "$FW" ] && [ -f "$FW" ] || {
    echo "ERROR: no UEFI firmware for aarch64 found. Install one (Debian/Ubuntu: qemu-efi-aarch64, Arch: edk2-aarch64) or set RIOOS_FW=<file>." >&2
    exit 1
}

ARGS=(-M virt,gic-version=2,virtualization=on -global virtio-mmio.force-legacy=false -cpu "$CPU" -m "$MEM" -bios "$FW" -monitor none
      -drive "if=none,id=cd0,media=cdrom,format=raw,readonly=on,file=$ISO" -device virtio-scsi-pci,id=scsi0 -device scsi-cd,drive=cd0,bus=scsi0.0
      -device virtio-rng-device)
if "$QEMU" -netdev help 2>&1 | grep -qw user; then
    ARGS+=(-netdev "user,id=n1,ipv4=on,ipv6=off${NETFWD}" -device virtio-net-device,netdev=n1)
else
    echo "NOTE: this QEMU build has no user-mode network (slirp): starting without a network card." >&2
fi

if [ -n "${RIOOS_DISK:-}" ]; then
    [ -f "$RIOOS_DISK" ] || { echo "ERROR: RIOOS_DISK '$RIOOS_DISK' not found." >&2; exit 1; }
    ARGS+=(-drive "if=none,format=raw,file=$RIOOS_DISK,id=vd0" -device virtio-blk-device,drive=vd0)
fi

if [ "${RIOOS_GUI:-0}" != "0" ]; then
    backend_ok() { "$QEMU" -display help 2>&1 | grep -qw -- "$1"; }
    BACKEND="${RIOOS_DISPLAY:-gtk}"
    if ! backend_ok "$BACKEND"; then
        for c in gtk sdl; do backend_ok "$c" && { BACKEND="$c"; break; }; done
    fi
    if [ -n "${RIOOS_TZ:-}" ]; then
        TZ_MIN="$RIOOS_TZ"
    else
        _z="$(date +%z 2>/dev/null || echo +0000)"
        TZ_MIN=$(( 10#${_z:1:2} * 60 + 10#${_z:3:2} ))
        [ "${_z:0:1}" = "-" ] && TZ_MIN=$(( -TZ_MIN ))
    fi
    echo "RioOS from ISO, GUI window ($BACKEND). The shell also works on this serial console." >&2
    exec "$QEMU" "${ARGS[@]}" -display "$BACKEND" -serial stdio \
        -device virtio-gpu-device -device virtio-keyboard-device -device virtio-tablet-device \
        -fw_cfg "name=opt/rioos/display,string=${RIOOS_MODE:-gui}" -fw_cfg "name=opt/rioos/tz,string=${TZ_MIN}"
fi

echo "RioOS from ISO, serial console (firmware messages first, then the kernel; poweroff ends QEMU)." >&2
exec "$QEMU" "${ARGS[@]}" -nographic
