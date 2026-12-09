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
# grab is needed; a finger acts as the mouse (RIOOS_TOUCH_MODE, see "touch screen" below). The serial console stays attached to this host terminal: the shell always works there.
#
# Switching modes inside the guest:
#   Ctrl+Alt+F1  text terminal          Ctrl+Alt+F2  GUI       (Ctrl+Shift+F1 / F2 where the host grabs Ctrl+Alt)
#   shell: display terminal | display gui | stopgui | startgui
# Boot mode is handed to the kernel through QEMU fw_cfg (opt/rioos/display = gui | terminal | serial):
#   RIOOS_MODE=terminal bash termux/run-gui.sh   -> start in the text terminal, switch to the GUI with Ctrl+Alt+F2
#   RIOOS_TZ=<minutes east of UTC>              -> GUI clock time zone (default: this computer's, e.g. 420 for UTC+7)
set -euo pipefail

# Optional port forwards host->guest for httpd/ftpd/ssh servers, e.g.
#   RIOOS_FWD="tcp::8080-:8080,tcp::2121-:21" bash termux/run-gui.sh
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
MEM="${RIOOS_MEM:-256M}"
CPU="${RIOOS_CPU:-cortex-a72}"
DISPLAY_BACKEND="${RIOOS_DISPLAY:-gtk}"

command -v "$QEMU" >/dev/null 2>&1 || {
    echo "ERROR: qemu-system-aarch64 not found." >&2
    echo "  Arch Linux : sudo pacman -S qemu-system-aarch64 qemu-ui-gtk qemu-ui-sdl" >&2
    echo "  Debian/Ubuntu: sudo apt install qemu-system-arm" >&2
    echo "  Termux: use a QEMU build with GTK or SDL display support." >&2
    exit 1
}
[[ -f "$KERNEL" ]] || { echo "ERROR: $KERNEL not found. Run the build script for this platform first." >&2; exit 1; }
[[ -f "$DISK" ]] || { echo "ERROR: $DISK not found. Run the build script for this platform first." >&2; exit 1; }

# A window needs a desktop session (X11 / Wayland / WSLg / Termux:X11).
HOST_KIND="$(uname -s 2>/dev/null || true)"
IS_NATIVE_WINDOWS=0
case "$HOST_KIND" in MINGW*|MSYS*|CYGWIN*) IS_NATIVE_WINDOWS=1 ;; esac
if [[ -z "${DISPLAY:-}" && -z "${WAYLAND_DISPLAY:-}" && "$IS_NATIVE_WINDOWS" -eq 0 ]]; then
    echo "ERROR: no graphical session detected (DISPLAY / WAYLAND_DISPLAY is empty)." >&2
    echo "  Run this from a terminal inside your desktop, or use run.sh for a plain terminal." >&2
    exit 1
fi

# Arch's base qemu packages ship without GUI backends; detect that early
# instead of letting QEMU open no window at all.
backend_ok() { "$QEMU" -display help 2>&1 | grep -qw -- "$1"; }
if ! backend_ok "$DISPLAY_BACKEND"; then
    picked=""
    for candidate in gtk sdl; do
        if backend_ok "$candidate"; then picked="$candidate"; break; fi
    done
    if [[ -z "$picked" ]]; then
        echo "ERROR: this QEMU build has no usable GTK/SDL display backend." >&2
        echo "  Arch Linux : sudo pacman -S qemu-ui-gtk qemu-ui-sdl (or qemu-full)" >&2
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
#   RIOOS_SOUND=<driver>    virtio-sound with a host audio driver (e.g. sdl, alsa, sdl, wav); 1 = sdl; wav writes ${RIOOS_WAV:-rioos-audio.wav}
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
    _snd="${RIOOS_SOUND}"; [ "$_snd" = "1" ] && _snd="sdl"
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
# ---- touch screen --------------------------------------------------------------------------------------------------
#   RIOOS_TOUCH_MODE=auto | pointer | native | off        (RIOOS_TOUCH=0 is the older spelling of "off")
#     pointer  a finger acts as the mouse. A GTK window on X11 (Termux:X11, a Linux desktop) is told to use plain pointer events
#              (GDK_CORE_DEVICE_EVENTS=1) and no multi-touch device is added. Why: QEMU's GTK window uses the X11 touch id as the
#              slot number of the touch device and accepts the slots 0-9 only, but X11 hands out ever growing ids (Termux:X11: 89,
#              101, ...), so after about ten touches every touch was rejected ("Unexpected touch slot number") and the screen froze.
#     native   raw multi-touch through virtio-multitouch (the kernel turns the first finger into the pointer). Fine where the touch
#              ids stay small (GTK on Wayland); on X11 it stops working after about ten touches.
#     off      no touch device, no GTK setting.
#     auto     (default) pointer for GTK on X11, native for GTK on Wayland, off for every other display backend.
TOUCH_MODE="${RIOOS_TOUCH_MODE:-auto}"
[ "${RIOOS_TOUCH:-1}" = "0" ] && TOUCH_MODE=off
case "$TOUCH_MODE" in auto|pointer|native|off) ;; *) echo "ERROR: RIOOS_TOUCH_MODE must be auto, pointer, native or off." >&2; exit 1 ;; esac
if [ "$TOUCH_MODE" = "auto" ]; then
    TOUCH_MODE=off
    if [ "$DISPLAY_BACKEND" = "gtk" ]; then
        if [ -n "${WAYLAND_DISPLAY:-}" ]; then TOUCH_MODE=native; elif [ -n "${DISPLAY:-}" ]; then TOUCH_MODE=pointer; fi
    fi
fi
case "$TOUCH_MODE" in
    pointer)
        if [ "$DISPLAY_BACKEND" = "gtk" ]; then export GDK_CORE_DEVICE_EVENTS=1; fi
        echo "Touch: fingers act as the mouse. If a tap does nothing: Termux:X11 > Preferences > Input > Touch mode = Simulated touchscreen (taps click, long tap holds for dragging). RIOOS_TOUCH_MODE=native = raw multi-touch." >&2
        ;;
    native)
        if grep -Fq "name \"virtio-multitouch-device\"" <<<"$("$QEMU" -device help 2>&1 || true)"; then
            EXTRA+=(-device virtio-multitouch-device)
        else
            echo "NOTE: this QEMU build has no virtio-multitouch-device (needs QEMU 8.1 or newer): touch events will not reach RioOS; the mouse still works." >&2
        fi
        ;;
esac

# ---- display options (GTK / SDL window) ----------------------------------------------------------------------------------
#   RIOOS_ZOOM=off   GTK: show the guest picture at its own size instead of scaling it to the window. Scaling is done by the host CPU
#                    (cairo), so on a phone it is the most expensive part of every frame; off = no scaling (the window gets scroll
#                    bars where the screen is smaller; in Termux:X11 set the display resolution to 1024x768 and Android scales it on the GPU).
#   RIOOS_GL=1       GTK / SDL: draw the window with OpenGL (EGL): the picture is a texture and the host GPU scales and shows it. Needs
#                    a QEMU built with OpenGL support and a working GL driver (experimental; a QEMU without OpenGL stops with an error).
DISPLAY_ARG="$DISPLAY_BACKEND"
if [ "$DISPLAY_BACKEND" = "gtk" ] && [ "${RIOOS_ZOOM:-}" = "off" ]; then DISPLAY_ARG="${DISPLAY_ARG},zoom-to-fit=off"; fi
if { [ "$DISPLAY_BACKEND" = "gtk" ] || [ "$DISPLAY_BACKEND" = "sdl" ]; } && [ -n "${RIOOS_GL:-}" ] && [ "${RIOOS_GL}" != "0" ]; then
    DISPLAY_ARG="${DISPLAY_ARG},gl=on"        # a QEMU without OpenGL stops with "OpenGL support is disabled": start again without RIOOS_GL
fi

# QEMU reports every event on stderr, one line each, and a terminal that cannot keep up (Termux!) makes QEMU wait for it: a
# flood of warnings froze the whole window. QEMU's stderr therefore goes through this filter (a pipe never blocks for long);
# the touch warning is shown once as a note, everything else passes unchanged. QEMU's exit status is kept.
rioos_filter_stderr() {
    local line seen=0
    while IFS= read -r line || [ -n "$line" ]; do
        case "$line" in
            *"Unexpected touch slot number"*)
                if [ "$seen" -eq 0 ]; then
                    seen=1
                    echo "NOTE: QEMU rejected a touch (its GTK window accepts the touch ids 0-9 only, X11 hands out ever growing ids). Further messages of this kind are hidden; RIOOS_TOUCH_MODE=pointer avoids it." >&2
                fi
                ;;
            *) printf '%s\n' "$line" >&2 ;;
        esac
    done
}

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

exec 3>&1
set +e
"$QEMU" \
    -M virt,gic-version=2,virtualization=on \
    -global virtio-mmio.force-legacy=false \
    -cpu "$CPU" \
    -m "$MEM" \
    -display "$DISPLAY_ARG" \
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
    ${EXTRA[@]+"${EXTRA[@]}"} \
    2>&1 1>&3 3>&- | rioos_filter_stderr
status="${PIPESTATUS[0]}"
exit "$status"
