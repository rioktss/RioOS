#!/usr/bin/env bash
# MIT License - Copyright (c) 2026 Rio okta kusuma
#
# Tests of the launcher scripts (termux|linux|macos / run-gui.sh and run-terminal.sh) with a fake QEMU: which arguments and environment
# QEMU gets for the touch and display options (RIOOS_TOUCH_MODE, RIOOS_TOUCH, RIOOS_ZOOM, RIOOS_GL, RIOOS_DISPLAY), that QEMU's stderr is
# filtered (the "Unexpected touch slot number" flood becomes one note, other messages pass), and that QEMU's exit status and stdout survive.
# Needs only bash and coreutils; no QEMU, no kernel build:  bash tests/run_scripts_test.sh
set -u
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/rioos-scripts.XXXXXX")"
trap 'rm -rf "$TMP"' EXIT
fails=0
total=0

check() {   # check <ok 0/1> <description>
    total=$((total + 1))
    if [ "$1" = "1" ]; then return 0; fi
    fails=$((fails + 1))
    echo "FAIL: $2"
}

cat > "$TMP/qemu-fake" <<'EOF'
#!/usr/bin/env bash
case "$*" in
    "-display help") printf 'Available display backend types:\ncocoa\ngtk\nsdl\n'; exit 0 ;;
    "-device help")
        for d in virtio-gpu-device ramfb virtio-keyboard-device virtio-tablet-device virtio-multitouch-device virtio-blk-device virtio-rng-device virtio-net-device; do
            echo "name \"$d\", bus System"
        done
        exit 0 ;;
esac
printf '%s\n' "$@" > "$FAKE_OUT/args"
printf '%s' "${GDK_CORE_DEVICE_EVENTS-unset}" > "$FAKE_OUT/gdk"
echo "serial-out"
n="${FAKE_FLOOD:-0}"
i=0
while [ "$i" -lt "$n" ]; do echo "qemu: warning: Unexpected touch slot number: $((89 + i)) >= 10" >&2; i=$((i + 1)); done
echo "qemu: some other message" >&2
exit "${FAKE_EXIT:-0}"
EOF
chmod +x "$TMP/qemu-fake"
: > "$TMP/kernel.elf"
: > "$TMP/disk.img"

# run <script> [VAR=value ...]: runs the launcher with the fake QEMU; sets OUT_DIR, RC, STDOUT_TXT, STDERR_TXT
run() {
    local script="$1"; shift
    OUT_DIR="$TMP/out.$total.$RANDOM"
    mkdir -p "$OUT_DIR"
    env -i PATH="$PATH" HOME="$HOME" TMPDIR="$TMP" QEMU="$TMP/qemu-fake" KERNEL="$TMP/kernel.elf" DISK="$TMP/disk.img" FAKE_OUT="$OUT_DIR" \
        DISPLAY=:99 "$@" bash "$ROOT/$script" < /dev/null > "$OUT_DIR/stdout" 2> "$OUT_DIR/stderr"
    RC=$?
    STDOUT_TXT="$(cat "$OUT_DIR/stdout")"
    STDERR_TXT="$(cat "$OUT_DIR/stderr")"
}
has_arg()  { grep -Fxq -- "$1" "$OUT_DIR/args" 2>/dev/null; }
arg_after() { awk -v k="$1" 'f { print; exit } $0 == k { f = 1 }' "$OUT_DIR/args"; }
count_in_stderr() { grep -Fc -- "$1" "$OUT_DIR/stderr" || true; }

for script in termux/run-gui.sh linux/run-gui.sh macos/run-gui.sh termux/run-terminal.sh linux/run-terminal.sh macos/run-terminal.sh; do
    name="$script"

    # default on X11: pointer mode, no multi-touch device, GDK told to use pointer events
    run "$script" RIOOS_DISPLAY=gtk
    check $([ "$RC" = 0 ] && echo 1 || echo 0) "$name default: exit status $RC"
    check $([ "$(arg_after -display)" = "gtk" ] && echo 1 || echo 0) "$name default: -display is '$(arg_after -display)'"
    check $(has_arg virtio-multitouch-device && echo 0 || echo 1) "$name default (X11): no multi-touch device"
    check $([ "$(cat "$OUT_DIR/gdk")" = "1" ] && echo 1 || echo 0) "$name default (X11): GDK_CORE_DEVICE_EVENTS=1 (got '$(cat "$OUT_DIR/gdk")')"
    check $(has_arg virtio-tablet-device && echo 1 || echo 0) "$name default: tablet device present"

    # Wayland: native multi-touch, GDK untouched
    run "$script" RIOOS_DISPLAY=gtk WAYLAND_DISPLAY=wayland-0
    check $(has_arg virtio-multitouch-device && echo 1 || echo 0) "$name Wayland: multi-touch device present"
    check $([ "$(cat "$OUT_DIR/gdk")" = "unset" ] && echo 1 || echo 0) "$name Wayland: GDK_CORE_DEVICE_EVENTS not set"

    # explicit modes
    run "$script" RIOOS_DISPLAY=gtk RIOOS_TOUCH_MODE=native
    check $(has_arg virtio-multitouch-device && echo 1 || echo 0) "$name native: multi-touch device present"
    check $([ "$(cat "$OUT_DIR/gdk")" = "unset" ] && echo 1 || echo 0) "$name native: GDK_CORE_DEVICE_EVENTS not set"
    run "$script" RIOOS_DISPLAY=gtk RIOOS_TOUCH_MODE=off
    check $(has_arg virtio-multitouch-device && echo 0 || echo 1) "$name off: no multi-touch device"
    check $([ "$(cat "$OUT_DIR/gdk")" = "unset" ] && echo 1 || echo 0) "$name off: GDK_CORE_DEVICE_EVENTS not set"
    run "$script" RIOOS_DISPLAY=gtk RIOOS_TOUCH=0 RIOOS_TOUCH_MODE=native
    check $(has_arg virtio-multitouch-device && echo 0 || echo 1) "$name RIOOS_TOUCH=0: no multi-touch device"
    check $([ "$(cat "$OUT_DIR/gdk")" = "unset" ] && echo 1 || echo 0) "$name RIOOS_TOUCH=0: GDK_CORE_DEVICE_EVENTS not set"
    run "$script" RIOOS_DISPLAY=gtk RIOOS_TOUCH_MODE=pointer WAYLAND_DISPLAY=wayland-0
    check $(has_arg virtio-multitouch-device && echo 0 || echo 1) "$name pointer (Wayland): no multi-touch device"
    check $([ "$(cat "$OUT_DIR/gdk")" = "1" ] && echo 1 || echo 0) "$name pointer (Wayland): GDK_CORE_DEVICE_EVENTS=1"
    run "$script" RIOOS_DISPLAY=gtk RIOOS_TOUCH_MODE=bogus
    check $([ "$RC" = 1 ] && echo 1 || echo 0) "$name bogus mode: exit status $RC"
    check $(grep -Fq "RIOOS_TOUCH_MODE must be" <<<"$STDERR_TXT" && echo 1 || echo 0) "$name bogus mode: error message"
    check $([ ! -e "$OUT_DIR/args" ] && echo 1 || echo 0) "$name bogus mode: QEMU not started"

    # other display backends: auto = off
    run "$script" RIOOS_DISPLAY=sdl
    check $([ "$(arg_after -display)" = "sdl" ] && echo 1 || echo 0) "$name sdl: -display is '$(arg_after -display)'"
    check $(has_arg virtio-multitouch-device && echo 0 || echo 1) "$name sdl: no multi-touch device"
    check $([ "$(cat "$OUT_DIR/gdk")" = "unset" ] && echo 1 || echo 0) "$name sdl: GDK_CORE_DEVICE_EVENTS not set"
    run "$script" RIOOS_DISPLAY=cocoa
    check $([ "$(arg_after -display)" = "cocoa" ] && echo 1 || echo 0) "$name cocoa: -display is '$(arg_after -display)'"
    check $(has_arg virtio-multitouch-device && echo 0 || echo 1) "$name cocoa: no multi-touch device"

    # display options
    run "$script" RIOOS_DISPLAY=gtk RIOOS_ZOOM=off
    check $([ "$(arg_after -display)" = "gtk,zoom-to-fit=off" ] && echo 1 || echo 0) "$name zoom off: -display is '$(arg_after -display)'"
    run "$script" RIOOS_DISPLAY=gtk RIOOS_GL=1
    check $([ "$(arg_after -display)" = "gtk,gl=on" ] && echo 1 || echo 0) "$name gl: -display is '$(arg_after -display)'"
    run "$script" RIOOS_DISPLAY=gtk RIOOS_GL=1 RIOOS_ZOOM=off
    check $([ "$(arg_after -display)" = "gtk,zoom-to-fit=off,gl=on" ] && echo 1 || echo 0) "$name zoom off + gl: -display is '$(arg_after -display)'"
    run "$script" RIOOS_DISPLAY=sdl RIOOS_GL=1 RIOOS_ZOOM=off
    check $([ "$(arg_after -display)" = "sdl,gl=on" ] && echo 1 || echo 0) "$name sdl gl: -display is '$(arg_after -display)'"
    run "$script" RIOOS_DISPLAY=gtk RIOOS_GL=0
    check $([ "$(arg_after -display)" = "gtk" ] && echo 1 || echo 0) "$name RIOOS_GL=0: -display is '$(arg_after -display)'"

    # stderr filter, stdout and exit status
    run "$script" RIOOS_DISPLAY=gtk RIOOS_TOUCH_MODE=native FAKE_FLOOD=300 FAKE_EXIT=7
    check $([ "$RC" = 7 ] && echo 1 || echo 0) "$name exit status of QEMU kept: $RC"
    check $([ "$(count_in_stderr "Unexpected touch slot number")" = 0 ] && echo 1 || echo 0) "$name flood hidden: $(count_in_stderr "Unexpected touch slot number") lines left"
    check $([ "$(count_in_stderr "NOTE: QEMU rejected a touch")" = 1 ] && echo 1 || echo 0) "$name note shown once: $(count_in_stderr "NOTE: QEMU rejected a touch")"
    check $(grep -Fq "qemu: some other message" <<<"$STDERR_TXT" && echo 1 || echo 0) "$name other QEMU messages pass"
    check $([ "$STDOUT_TXT" = "serial-out" ] && echo 1 || echo 0) "$name stdout passes unchanged: '$STDOUT_TXT'"
    run "$script" RIOOS_DISPLAY=gtk FAKE_FLOOD=0
    check $([ "$(count_in_stderr "NOTE: QEMU rejected a touch")" = 0 ] && echo 1 || echo 0) "$name no note without the warning"
done

# Termux hint (pointer mode) only in the termux scripts
run termux/run-gui.sh RIOOS_DISPLAY=gtk
check $(grep -Fq "Simulated touchscreen" <<<"$STDERR_TXT" && echo 1 || echo 0) "termux pointer mode: Termux:X11 hint printed"
run linux/run-gui.sh RIOOS_DISPLAY=gtk
check $(grep -Fq "Simulated touchscreen" <<<"$STDERR_TXT" && echo 0 || echo 1) "linux pointer mode: no Termux hint"

# a big flood is handled quickly (a bash read loop; the real flood was a few hundred lines per second)
start=$(date +%s)
run termux/run-gui.sh RIOOS_DISPLAY=gtk FAKE_FLOOD=20000
elapsed=$(( $(date +%s) - start ))
check $([ "$(count_in_stderr "Unexpected touch slot number")" = 0 ] && echo 1 || echo 0) "20000-line flood hidden"
check $([ "$elapsed" -le 20 ] && echo 1 || echo 0) "20000-line flood took ${elapsed}s"

echo "run_scripts_test: $((total - fails)) / $total checks passed"
[ "$fails" -eq 0 ]
