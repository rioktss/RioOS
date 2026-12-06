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

# Run RioOS with its native GUI (phone-style desktop: lock screen, home screen, Phone, Messages, Clock, Settings,
# Terminal) in a QEMU window.
#
#   run.sh           -> RioOS in this host terminal (serial, -nographic)
#   run-terminal.sh  -> RioOS in a QEMU window as a text terminal only
#   run-gui.sh       -> RioOS in a QEMU window, GUI mode at boot (this script)
#
# The GUI is drawn by the kernel itself (gui/, software renderer) on a virtio-gpu 2D scanout (RIOOS_GPU=ramfb falls
# back to the ramfb surface). Keyboard, mouse and wheel come from the VirtIO keyboard + tablet devices, so no mouse
# grab is needed; a touch screen (Termux:X11 "Direct touch", RIOOS_TOUCH=0 turns it off) comes from virtio-multitouch. The serial console stays attached to this host terminal: the shell always works there.
#
# Switching modes inside the guest:
#   Ctrl+Alt+F1  text terminal          Ctrl+Alt+F2  GUI       (Ctrl+Shift+F1 / F2 where the host grabs Ctrl+Alt)
#   shell: display terminal | display gui | stopgui | startgui
# Boot mode is handed to the kernel through QEMU fw_cfg (opt/rioos/display = gui | terminal | serial):
#   RIOOS_MODE=terminal bash macos/run-gui.sh   -> start in the text terminal, switch to the GUI with Ctrl+Alt+F2
#   RIOOS_TZ=<minutes east of UTC>              -> GUI clock time zone (default: this computer's, e.g. 420 for UTC+7)
set -euo pipefail

# Optional port forwards host->guest for httpd/ftpd/ssh servers, e.g.
#   RIOOS_FWD="tcp::8080-:8080,tcp::2121-:21" bash macos/run-gui.sh
# (comma separated hostfwd rules; unset = no forwards, so no host port can clash)
NETFWD=""
if [ -n "${RIOOS_FWD:-}" ]; then
    IFS=',' read -ra _fw <<< "$RIOOS_FWD"
    for _r in "${_fw[@]}"; do NETFWD="${NETFWD},hostfwd=${_r}"; done
fi
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
cd "$PROJECT_ROOT"

QEMU="${QEMU:-qemu-system-aarch64}"
KERNEL="${KERNEL:-build/kernel.elf}"
DISK="${DISK:-storage/disk.img}"
MEM="${RIOOS_MEM:-128M}"
CPU="${RIOOS_CPU:-cortex-a72}"
DISPLAY_BACKEND="${RIOOS_DISPLAY:-cocoa}"

command -v "$QEMU" >/dev/null 2>&1 || {
    echo "ERROR: qemu-system-aarch64 not found." >&2
    echo "  macOS: install QEMU with Homebrew or another trusted package source." >&2
    echo "  The QEMU build must include a Cocoa or SDL display backend." >&2
    exit 1
}
[[ -f "$KERNEL" ]] || { echo "ERROR: $KERNEL not found. Run the build script for this platform first." >&2; exit 1; }
[[ -f "$DISK" ]] || { echo "ERROR: $DISK not found. Run the build script for this platform first." >&2; exit 1; }

# A window needs a desktop session (macOS: Cocoa).
HOST_KIND="$(uname -s 2>/dev/null || true)"
IS_NATIVE_WINDOWS=0
IS_MACOS=0
case "$HOST_KIND" in
    Darwin) IS_MACOS=1 ;;
    MINGW*|MSYS*|CYGWIN*) IS_NATIVE_WINDOWS=1 ;;
esac
if [[ -z "${DISPLAY:-}" && -z "${WAYLAND_DISPLAY:-}" && "$IS_NATIVE_WINDOWS" -eq 0 && "$IS_MACOS" -eq 0 ]]; then
    echo "ERROR: no graphical session detected (DISPLAY / WAYLAND_DISPLAY is empty)." >&2
    echo "  Run this from a terminal inside your desktop, or use run.sh for a plain terminal." >&2
    exit 1
fi

# Arch's base qemu packages ship without GUI backends; detect that early
# instead of letting QEMU open no window at all.
backend_ok() { "$QEMU" -display help 2>&1 | grep -qw -- "$1"; }
if ! backend_ok "$DISPLAY_BACKEND"; then
    picked=""
    for candidate in cocoa sdl gtk; do
        if backend_ok "$candidate"; then picked="$candidate"; break; fi
    done
    if [[ -z "$picked" ]]; then
        echo "ERROR: this QEMU build has no usable Cocoa/SDL display backend." >&2
        echo "  Install a macOS QEMU build that includes the Cocoa or SDL display backend." >&2
        exit 1
    fi
    echo "NOTE: display backend '$DISPLAY_BACKEND' unavailable; using '$picked'." >&2
    DISPLAY_BACKEND="$picked"
fi

FBDEV=virtio-gpu-device
if [ "${RIOOS_GPU:-}" = "ramfb" ]; then FBDEV=ramfb; fi
DEVICE_HELP="$("$QEMU" -device help 2>&1 || true)"
for required_device in "$FBDEV" virtio-keyboard-device virtio-tablet-device; do
    if ! grep -Fq "name \"${required_device}\"" <<<"$DEVICE_HELP"; then
        echo "ERROR: this QEMU build lacks '${required_device}'." >&2
        echo "  Install a QEMU system-aarch64 build that includes ramfb and VirtIO input devices." >&2
        exit 1
    fi
done

echo "RioOS GUI window: QEMU ($DISPLAY_BACKEND). Ctrl+Alt+F1 = text terminal, Ctrl+Alt+F2 = GUI; the shell also works on this serial console." >&2

# ---- optional extra devices (everything below is off by default) --------------------------------------------------
#   RIOOS_USB=1             xHCI controller + USB keyboard + USB tablet (hubs / hot-plug: use the QEMU monitor, see docs/DEVICES.md)
#   RIOOS_SOUND=<driver>    virtio-sound with a host audio driver (e.g. coreaudio, alsa, sdl, wav); 1 = coreaudio; wav writes ${RIOOS_WAV:-rioos-audio.wav}
#   RIOOS_9P=<dir>[,<dir2>] share host directories over virtio-9p (in the guest, as root: mkdir -p /mnt/p9; mount9p share0 /mnt/p9)
#   RIOOS_GPU=ramfb         ramfb instead of virtio-gpu (2D)
need_dev() {
    "$QEMU" -device help 2>&1 | grep -Fq "name \"$1\"" || { echo "ERROR: this QEMU build lacks '$1'." >&2; exit 1; }
}
EXTRA=()
if [ -n "${RIOOS_USB:-}" ] && [ "${RIOOS_USB}" != "0" ]; then
    need_dev qemu-xhci; need_dev usb-kbd; need_dev usb-tablet
    EXTRA+=(-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0 -device usb-tablet,bus=xhci.0)
fi
if [ -n "${RIOOS_SOUND:-}" ] && [ "${RIOOS_SOUND}" != "0" ]; then
    need_dev virtio-sound-device
    _snd="${RIOOS_SOUND}"; [ "$_snd" = "1" ] && _snd="coreaudio"
    if [ "$_snd" = "wav" ]; then EXTRA+=(-audiodev "wav,id=snd0,path=${RIOOS_WAV:-rioos-audio.wav}"); else EXTRA+=(-audiodev "${_snd},id=snd0"); fi
    EXTRA+=(-device virtio-sound-device,audiodev=snd0)
fi
if [ -n "${RIOOS_9P:-}" ]; then
    need_dev virtio-9p-device
    IFS=',' read -ra _dirs <<< "$RIOOS_9P"
    _i=0
    for _d in "${_dirs[@]}"; do
        [ -d "$_d" ] || { echo "ERROR: RIOOS_9P directory '$_d' not found." >&2; exit 1; }
        EXTRA+=(-fsdev "local,id=fs${_i},path=${_d},security_model=none" -device "virtio-9p-device,fsdev=fs${_i},mount_tag=share${_i}")
        _i=$((_i + 1))
    done
fi
# Touch screen: a GTK window (Termux:X11 in "direct touch" mode, Wayland, a touch laptop) hands finger events only to a multi-touch device, so
# without one the touches go nowhere. QEMU 8.1+ has virtio-multitouch; the kernel turns the first finger into the pointer. RIOOS_TOUCH=0 leaves it out.
if [ "${RIOOS_TOUCH:-1}" != "0" ]; then
    if "$QEMU" -device help 2>&1 | grep -Fq "name \"virtio-multitouch-device\""; then
        EXTRA+=(-device virtio-multitouch-device)
    else
        echo "NOTE: this QEMU build has no virtio-multitouch-device (needs QEMU 8.1 or newer): touch events will not reach RioOS; the mouse still works." >&2
    fi
fi

# boot mode + time zone for the guest (fw_cfg items opt/rioos/display and opt/rioos/tz, read by the kernel at boot)
GUI_MODE="${RIOOS_MODE:-gui}"
case "$GUI_MODE" in gui|terminal|serial) ;; *) echo "ERROR: RIOOS_MODE must be gui, terminal or serial." >&2; exit 1 ;; esac
if [ -n "${RIOOS_TZ:-}" ]; then
    TZ_MIN="$RIOOS_TZ"
else
    _z="$(date +%z 2>/dev/null || echo +0000)"
    TZ_MIN=$(( 10#${_z:1:2} * 60 + 10#${_z:3:2} ))
    [ "${_z:0:1}" = "-" ] && TZ_MIN=$(( -TZ_MIN ))
fi

exec "$QEMU" \
    -M virt,gic-version=2,virtualization=on \
    -global virtio-mmio.force-legacy=false \
    -cpu "$CPU" \
    -m "$MEM" \
    -display "$DISPLAY_BACKEND" \
    -serial stdio \
    -monitor none \
    -kernel "$KERNEL" \
    -device "$FBDEV" \
    -drive "if=none,format=raw,file=$DISK,id=vd0" \
    -device virtio-blk-device,drive=vd0 \
    -device virtio-rng-device \
    -netdev "user,id=n1,ipv4=on,ipv6=off${NETFWD}" \
    -device virtio-net-device,netdev=n1 \
    -device virtio-keyboard-device \
    -device virtio-tablet-device \
    -fw_cfg "name=opt/rioos/display,string=${GUI_MODE}" \
    -fw_cfg "name=opt/rioos/tz,string=${TZ_MIN}" \
    ${EXTRA[@]+"${EXTRA[@]}"}
