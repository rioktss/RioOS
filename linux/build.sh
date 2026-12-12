#!/usr/bin/env bash
set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
cd "$PROJECT_ROOT"

VERBOSE=0
RUN_QEMU=0
CLEAN=0

for arg in "$@"; do
    case "$arg" in
        -v|--verbose) VERBOSE=1 ;;
        --run) RUN_QEMU=1 ;;
        --clean) CLEAN=1 ;;
        -h|--help)
            cat <<EOF
Usage: bash ${BASH_SOURCE[0]} [options]
  --run      Build + tests + start the serial QEMU runner
  -v, --verbose  Show detailed compiler output
  --clean    Remove generated build/host-test outputs
EOF
            exit 0
            ;;
        *) echo "ERROR: unknown argument: $arg" >&2; exit 2 ;;
    esac
done

# cuma print kalo verbose
vlog() { [[ $VERBOSE -eq 1 ]] && printf '%s\n' "$*" || true; }
# step jadi diam kalo gak verbose
step() { [[ $VERBOSE -eq 1 ]] && printf '[%s] %s\n' "$1" "$2" || true; }

CLANG="${CLANG:-clang}"
CXX="${CXX:-clang++}"
LD="${LD:-ld.lld}"
READELF="${READELF:-llvm-readelf}"
PYTHON="${PYTHON:-}"

find_python() {
    if [[ -n "$PYTHON" ]] && command -v "$PYTHON" >/dev/null 2>&1; then
        printf '%s' "$PYTHON"
        return
    fi
    for p in python3 python; do
        if command -v "$p" >/dev/null 2>&1; then
            printf '%s' "$p"
            return
        fi
    done
    return 1
}

PYTHON="$(find_python || true)"

require_cmd() {
    command -v "$1" >/dev/null 2>&1 || {
        echo "ERROR: required command not found: $1" >&2
        exit 1
    }
}

require_cmd "$CLANG"
require_cmd "$CXX"
require_cmd "$LD"

if [[ -z "$PYTHON" ]]; then
    echo "ERROR: Python 3 is required for tests/verify_release.py" >&2
    exit 1
fi

mkdir -p build storage storage/home
HOST_TOOLS="${MYKERNEL_TOOLS_DIR:-$HOME/.mykernel-tools}"
mkdir -p "$HOST_TOOLS"

if [[ "$CLEAN" -eq 1 ]]; then
    rm -rf build/doom
    rm -f build/*.o build/gui/*.o build/kernel.elf build/user_init.elf build/nano.elf build/calc.elf
    rm -f "$HOST_TOOLS"/fs_host_test
    rm -f "$HOST_TOOLS"/fs9p_host_test
    rm -f "$HOST_TOOLS"/net_host_test
    rm -f "$HOST_TOOLS"/mem_host_test
    rm -f "$HOST_TOOLS"/syscall_host_test
    rm -f "$HOST_TOOLS"/diag_host_test
    rm -f "$HOST_TOOLS"/vfs_host_test
    rm -f "$HOST_TOOLS"/env_host_test
    rm -f "$HOST_TOOLS"/fd_host_test
    rm -f "$HOST_TOOLS"/process_host_test
    rm -f "$HOST_TOOLS"/scheduler_process_host_test
    rm -f "$HOST_TOOLS"/input_host_test "$HOST_TOOLS"/gui_host_test "$HOST_TOOLS"/web_host_test "$HOST_TOOLS"/touch_host_test "$HOST_TOOLS"/doom_libc_host_test "$HOST_TOOLS"/doom_rlibc_*.o "$HOST_TOOLS"/doom_libc_host_test.o
    rm -f "$HOST_TOOLS"/smp_host_test "$HOST_TOOLS"/console_host_test "$HOST_TOOLS"/sha_host_test "$HOST_TOOLS"/tls_host_test
fi

src_of() {
    local f="$1" d
    for d in kernel drivers memory process fs net; do
        [[ -f "$d/$f.cpp" ]] && { printf '%s' "$d/$f.cpp"; return; }
    done
    echo "ERROR: source for $f not found" >&2
    exit 1
}

CXXFLAGS=(
    -Iinclude
    --target=aarch64-none-elf -mcpu=cortex-a72 -mgeneral-regs-only -mstrict-align
    -ffreestanding -fno-exceptions -fno-rtti -fno-stack-protector -fno-builtin
    -fno-pic -fno-pie -fno-vectorize -fno-slp-vectorize -ffp-contract=off
    -fno-unwind-tables -fno-asynchronous-unwind-tables
    -nostdinc++ -std=c++17 -O1 -Wall -Wextra -Werror
)
ASMFLAGS=(
    -Iinclude
    --target=aarch64-none-elf -mcpu=cortex-a72
    -ffreestanding -fno-pic -fno-pie
)

MODULES=(
    uart memory string fs vfs process sched_policy scheduler timer interrupt keyboard
    commands version shell history env rtc exceptions syscall user mmu virtio_mmio virtio_input virtio_blk storage thread fd tty task futex mapping jobs sha256 script pci nvme ahci filters textutils shellext usb tls crypto x509 trust ssh netserv fat32 random virtio_rng sshkey virtio_dev virtio_gpu virtio_snd ninep web_job bootinfo
    fb console console_font input fwcfg display_mode
    elf virtio_net netstack page_alloc fault diag security smp
    kernel
)

# The native GUI (gui/): freestanding C++17, same flags as the kernel. Listed explicitly so a stray file never gets linked.
GUI_SOURCES=(
    gui/graphics/gfx gui/graphics/animation gui/graphics/font gui/graphics/image gui/graphics/compositor gui/graphics/wallpaper
    gui/components/ui gui/components/status_bar gui/components/navigation gui/components/osk
    gui/core/gui gui/core/gui_manager gui/core/gui_event gui/core/gui_state gui/core/platform_kernel gui/core/prefs gui/core/sound
    gui/desktop/home gui/desktop/loading gui/desktop/lockscreen gui/desktop/notification gui/desktop/launcher gui/desktop/ringer
    gui/apps/placeholder gui/apps/settings gui/apps/phone gui/apps/messages gui/apps/clock gui/apps/terminal gui/apps/files gui/apps/doom gui/apps/browser
    gui/web/web_url gui/web/web_http gui/web/web_html gui/web/web_chars
)

# Doom (games/doom): the engine (doomgeneric, GPL-2, third party C: compiled without warnings-as-errors) and our small C library and
# platform layer (plain C, -Wall -Wextra -Werror). The engine objects go to build/doom/engine: the linker script keeps their static
# state together (see rio_doom.c).
DOOM_ENGINE=(
    dummy am_map doomdef doomstat dstrings d_event d_items d_iwad d_loop d_main d_mode d_net f_finale f_wipe g_game hu_lib hu_stuff info
    i_cdmus i_endoom i_joystick i_scale i_sound i_system i_timer memio m_argv m_bbox m_cheat m_config m_controls m_fixed m_menu m_misc
    m_random p_ceilng p_doors p_enemy p_floor p_inter p_lights p_map p_maputl p_mobj p_plats p_pspr p_saveg p_setup p_sight p_spec p_switch
    p_telept p_tick p_user r_bsp r_data r_draw r_main r_plane r_segs r_sky r_things sha1 sounds statdump st_lib st_stuff s_sound tables
    v_video wi_stuff w_checksum w_file w_main w_wad z_zone w_file_stdc i_input i_video doomgeneric
)
DOOM_RIOOS=(rlibc_mem rlibc_fmt rlibc_str rlibc_io rio_doom)

# MINIMAL PRINT CUMA INI
printf 'RioOS build...\n'

step "1/9" "Bundling userspace (init + nano + calc)"
"$CLANG" "${ASMFLAGS[@]}" -c userspace/user_init.S -o build/user_init.o
"$LD" -T userspace/user_init.ld -nostdlib -z max-page-size=0x1000 \
    build/user_init.o -o build/user_init.elf

if [[ -f userspace/nano.S ]]; then
    "$CLANG" "${ASMFLAGS[@]}" -c userspace/nano.S -o build/nano.o
    "$LD" -T userspace/user_init.ld -nostdlib -z max-page-size=0x1000 \
        build/nano.o -o build/nano.elf
    vlog " -> build/nano.elf ready"
else
    cp build/user_init.elf build/nano.elf 2>/dev/null || true
fi

if [[ -f userspace/calc.cpp ]]; then
    CALC_CXXFLAGS=(
        -Iinclude
        --target=aarch64-none-elf -mcpu=cortex-a72
        -ffreestanding -fno-exceptions -fno-rtti -fno-stack-protector -fno-builtin
        -fno-pic -fno-pie -fno-vectorize -fno-slp-vectorize
        -fno-unwind-tables -fno-asynchronous-unwind-tables
        -nostdinc++ -nostdlib -std=c++17 -O1 -Wall -Wextra -Werror
    )
    "$CXX" "${CALC_CXXFLAGS[@]}" -c userspace/calc.cpp -o build/calc.o
    "$LD" -T userspace/user_init.ld -nostdlib -z max-page-size=0x1000 \
        build/calc.o -o build/calc.elf
    vlog " -> build/calc.elf ready"
fi

# --- RioOS libc + user programs (userspace/bin/*.cpp) -----------------------
UCXXFLAGS=(
    -Iinclude
    --target=aarch64-none-elf -mcpu=cortex-a72 -mgeneral-regs-only
    -ffreestanding -fno-exceptions -fno-rtti -fno-stack-protector -fno-builtin
    -fno-pic -fno-pie -fno-vectorize -fno-slp-vectorize -ffp-contract=off
    -fno-unwind-tables -fno-asynchronous-unwind-tables
    -nostdinc++ -nostdlib -std=c++17 -O1 -Wall -Wextra -Werror
)
# Newer clang releases (19/20+) reject calls that pass a `double` when the target has no FP registers under the
# default hard-float 'aapcs' ABI ("requires 'double' type support, but ABI 'aapcs' does not support it").
# The user libc is a soft-float library (doubles travel in integer registers), so pick the first flag set the
# installed compiler accepts: plain flags (clang 18), then the soft-float ABI variants of newer clang.
probe_float_abi() {
    printf 'double f(double); int g(double, ...); int h(double d) { return g(d * 2.0, d) + (int)f(d); }\n' | \
        "$CXX" "${UCXXFLAGS[@]}" ${1+"$@"} -x c++ -c - -o /dev/null >/dev/null 2>&1
}
UABI=()
if probe_float_abi; then
    :
elif probe_float_abi -mabi=aapcs-soft; then
    UABI=(-mabi=aapcs-soft)
elif probe_float_abi -mcpu=cortex-a72+nofp -mabi=aapcs-soft; then
    UABI=(-mcpu=cortex-a72+nofp -mabi=aapcs-soft)
elif probe_float_abi -march=armv8-a+nofp -mabi=aapcs-soft; then
    UABI=(-march=armv8-a+nofp -mabi=aapcs-soft)
else
    echo "ERROR: this clang ($("$CXX" --version | head -n1)) cannot compile soft-float double code for aarch64." >&2
    echo "       Use clang 18 or a release that supports -mabi=aapcs-soft (clang 20+)." >&2
    exit 1
fi
if [[ ${#UABI[@]} -gt 0 ]]; then UCXXFLAGS+=("${UABI[@]}"); fi
vlog " -> user float ABI flags: ${UABI[*]-(default)}"
mkdir -p build/bin
"$CLANG" "${ASMFLAGS[@]}" -c userspace/libc/crt0.S -o build/bin/crt0.o
"$CXX" "${UCXXFLAGS[@]}" -c userspace/libc/ulibc.cpp -o build/bin/ulibc.o
"$CXX" "${UCXXFLAGS[@]}" -c userspace/libc/dl.cpp -o build/bin/dl.o
"$CXX" "${UCXXFLAGS[@]}" -c userspace/libc/ulibc2.cpp -o build/bin/ulibc2.o
"$CXX" "${UCXXFLAGS[@]}" -c userspace/libc/ulibc3.cpp -o build/bin/ulibc3.o
"$CXX" "${UCXXFLAGS[@]}" -c userspace/libc/ulibc4.cpp -o build/bin/ulibc4.o
"$CXX" "${UCXXFLAGS[@]}" -c userspace/libc/ulibc5.cpp -o build/bin/ulibc5.o
"$CXX" "${UCXXFLAGS[@]}" -c userspace/libc/ulibc6.cpp -o build/bin/ulibc6.o
"$CXX" "${UCXXFLAGS[@]}" -c userspace/libc/ulibc7.cpp -o build/bin/ulibc7.o
"$CXX" "${UCXXFLAGS[@]}" -c userspace/libc/ulibc8.cpp -o build/bin/ulibc8.o
"$CXX" "${UCXXFLAGS[@]}" -c userspace/libc/ulibm.cpp -o build/bin/ulibm.o
"$CXX" "${UCXXFLAGS[@]}" -c userspace/libc/softfloat.cpp -o build/bin/softfloat.o
"$CXX" "${UCXXFLAGS[@]}" -c userspace/libc/deflate.cpp -o build/bin/deflate.o
EXTRA_ELFS=()
for src in userspace/bin/*.cpp; do
    [[ -f "$src" ]] || continue
    name="$(basename "$src" .cpp)"
    "$CXX" "${UCXXFLAGS[@]}" -c "$src" -o "build/bin/$name.o"
    "$LD" -T userspace/user_prog.ld -nostdlib -z max-page-size=0x1000 \
        build/bin/crt0.o build/bin/"$name".o build/bin/ulibc.o build/bin/ulibc2.o build/bin/ulibc3.o build/bin/ulibc4.o build/bin/ulibc5.o build/bin/ulibc6.o build/bin/ulibc7.o build/bin/ulibc8.o build/bin/ulibm.o build/bin/softfloat.o build/bin/deflate.o build/bin/dl.o -o "build/bin/$name.elf"
    EXTRA_ELFS+=("build/bin/$name.elf")
    vlog " -> build/bin/$name.elf ready"
done
# shared objects (dynamic linker test payloads)
SO_FILES=()
for src in userspace/so/*.cpp; do
    [[ -f "$src" ]] || continue
    name="$(basename "$src" .cpp)"
    "$CXX" "${UCXXFLAGS[@]}" -fPIC -c "$src" -o "build/bin/$name.so.o"
    "$LD" -shared -nostdlib -z max-page-size=0x1000 -Bsymbolic "build/bin/$name.so.o" -o "build/bin/lib$name.so"
    SO_FILES+=("build/bin/lib$name.so")
    vlog " -> build/bin/lib$name.so ready"
done

step "2/9" "Building host tools"
"$CXX" -std=c++17 -O2 -Wall -Wextra -pedantic \
    fs/mkfs_myfs.cpp -o "$HOST_TOOLS/mkfs_myfs"

step "3/9" "Preparing disk image"
if [[ ! -f storage/disk.img ]]; then
    dd if=/dev/zero of=storage/disk.img bs=512 count=32768 2>/dev/null
fi

APP_ELFS=(build/user_init.elf)
[[ -f build/nano.elf ]] && APP_ELFS+=(build/nano.elf)
[[ -f build/calc.elf ]] && APP_ELFS+=(build/calc.elf)
APP_ELFS+=("${EXTRA_ELFS[@]}" "${SO_FILES[@]}")
"$HOST_TOOLS/mkfs_myfs" storage/disk.img "${APP_ELFS[@]}" "@/etc/ssl:storage/etc/ca-bundle.pem:certs.pem" >/dev/null
vlog " -> storage/disk.img ready"

step "4/9" "Compiling boot"
"$CLANG" "${ASMFLAGS[@]}" -c boot/boot.S -o build/boot.o
"$CLANG" "${ASMFLAGS[@]}" -c boot/exceptions.S -o build/exception_vectors.o
"$CLANG" "${ASMFLAGS[@]}" -c process/user_entry.S -o build/user_entry.o
"$CLANG" "${ASMFLAGS[@]}" -c process/ctx_switch.S -o build/ctx_switch.o
"$CLANG" "${ASMFLAGS[@]}" -c process/fpu.S -o build/fpu.o

step "5/9" "Compiling kernel (${#MODULES[@]} modules)"
for f in "${MODULES[@]}"; do
    if [[ "$VERBOSE" -eq 1 ]]; then
        echo " -> $f.cpp"
        "$CXX" "${CXXFLAGS[@]}" -c "$(src_of "$f")" -o "build/$f.o"
    else
        if ! "$CXX" "${CXXFLAGS[@]}" -c "$(src_of "$f")" -o "build/$f.o"; then
            echo
            echo "ERROR: gagal compile $f.cpp" >&2
            exit 1
        fi
    fi
done

step "5b/9" "Compiling the GUI (${#GUI_SOURCES[@]} files + asset blob)"
mkdir -p build/gui
GUI_OBJS=()
for f in "${GUI_SOURCES[@]}"; do
    obj="build/gui/$(basename "$f").o"
    if ! "$CXX" "${CXXFLAGS[@]}" -c "$f.cpp" -o "$obj"; then
        echo
        echo "ERROR: gagal compile $f.cpp" >&2
        exit 1
    fi
    GUI_OBJS+=("$obj")
done
[[ -f gui/assets/gui_assets.bin ]] || { echo "ERROR: gui/assets/gui_assets.bin missing (python3 tools/gen_gui_assets.py)" >&2; exit 1; }
"$CLANG" "${ASMFLAGS[@]}" -c gui/assets/gui_assets.S -o build/gui_assets.o
GUI_OBJS+=(build/gui_assets.o)

step "5c/9" "Compiling Doom (${#DOOM_ENGINE[@]} engine files + C library)"
mkdir -p build/doom/engine build/doom/rioos
DOOM_RES="$("$CLANG" --target=aarch64-none-elf -print-resource-dir)/include"
DOOM_CFLAGS=(
    --target=aarch64-none-elf -mcpu=cortex-a72 -mgeneral-regs-only -mstrict-align
    -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -fno-vectorize -fno-slp-vectorize -ffp-contract=off
    -fno-unwind-tables -fno-asynchronous-unwind-tables
    -nostdinc -isystem games/doom/libc -isystem "$DOOM_RES" -Igames/doom/rioos -Igames/doom/engine
    -std=gnu99 -O2 -DCMAP256 -DDOOMGENERIC_RESX=320 -DDOOMGENERIC_RESY=200 -DNORMALUNIX
)
# an object is rebuilt when its source or any header of the port is newer
doom_stale() {   # doom_stale <object> <source>
    [[ ! -f "$1" || "$2" -nt "$1" ]] && return 0
    [[ -n "$(find games/doom/engine games/doom/libc games/doom/rioos -name '*.h' -newer "$1" -print -quit)" ]] && return 0
    return 1
}
DOOM_JOBS="${DOOM_JOBS:-$( (nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 2) | head -1)}"
doom_cc() {   # doom_cc <source> <object> <extra flags...>
    local src="$1" obj="$2"; shift 2
    if doom_stale "$obj" "$src"; then
        "$CLANG" "${DOOM_CFLAGS[@]}" "$@" -c "$src" -o "$obj" || { echo "ERROR: gagal compile $src" >&2; return 1; }
    fi
}
# up to DOOM_JOBS compilers at a time (plain `wait <pid>`: macOS still ships bash 3.2, which has no `wait -n`)
doom_pids=()
doom_fail=0
doom_flush() {
    local p
    if [[ "${#doom_pids[@]}" -gt 0 ]]; then
        for p in "${doom_pids[@]}"; do wait "$p" || doom_fail=1; done
    fi
    doom_pids=()
}
doom_spawn() {   # doom_spawn <source> <object> <extra flags...>
    doom_cc "$@" &
    doom_pids+=("$!")
    if [[ "${#doom_pids[@]}" -ge "$DOOM_JOBS" ]]; then doom_flush; fi
}
for f in "${DOOM_ENGINE[@]}"; do doom_spawn "games/doom/engine/$f.c" "build/doom/engine/$f.o" -w; done
for f in "${DOOM_RIOOS[@]}"; do doom_spawn "games/doom/rioos/$f.c" "build/doom/rioos/$f.o" -Wall -Wextra -Werror; done
doom_flush
[[ "$doom_fail" -eq 0 ]] || exit 1
"$CXX" "${CXXFLAGS[@]}" -c games/doom/rioos/doom_host.cpp -o build/doom/doom_host.o
"$CLANG" "${ASMFLAGS[@]}" -c games/doom/rioos/rio_jmp.S -o build/doom/rio_jmp.o
"$CLANG" "${ASMFLAGS[@]}" -c games/doom/rioos/doom_wad.S -o build/doom/doom_wad.o
DOOM_OBJS=(build/doom/doom_host.o build/doom/rio_jmp.o build/doom/doom_wad.o)
for f in "${DOOM_RIOOS[@]}"; do DOOM_OBJS+=("build/doom/rioos/$f.o"); done
for f in "${DOOM_ENGINE[@]}"; do DOOM_OBJS+=("build/doom/engine/$f.o"); done

step "6/9" "Linking"
"$LD" -T boot/linker.ld -nostdlib -z max-page-size=0x1000 \
    build/boot.o build/exception_vectors.o build/user_entry.o build/ctx_switch.o build/fpu.o \
    build/kernel.o build/uart.o build/memory.o build/string.o build/fs.o build/vfs.o \
    build/process.o build/sched_policy.o build/scheduler.o build/timer.o build/interrupt.o build/keyboard.o \
    build/commands.o build/version.o build/shell.o build/history.o build/env.o build/rtc.o build/exceptions.o build/syscall.o build/user.o build/mmu.o \
    build/virtio_mmio.o build/virtio_input.o build/virtio_blk.o build/storage.o build/elf.o build/virtio_net.o \
    build/netstack.o build/page_alloc.o build/fault.o build/diag.o build/security.o \
    build/fb.o build/console.o build/console_font.o build/thread.o build/fd.o build/tty.o build/smp.o build/task.o build/futex.o build/mapping.o build/jobs.o build/sha256.o build/script.o build/pci.o build/nvme.o build/ahci.o build/filters.o build/textutils.o build/shellext.o build/usb.o build/tls.o build/crypto.o build/x509.o build/trust.o build/ssh.o build/netserv.o build/fat32.o build/random.o build/virtio_rng.o build/sshkey.o build/virtio_dev.o build/virtio_gpu.o build/virtio_snd.o build/ninep.o build/web_job.o build/bootinfo.o \
    build/input.o build/fwcfg.o build/display_mode.o "${GUI_OBJS[@]}" "${DOOM_OBJS[@]}" \
    -o build/kernel.elf

step "7/9" "Verifying ELF"
if [[ "$VERBOSE" -eq 1 ]]; then
    if command -v "$READELF" >/dev/null 2>&1; then
        "$READELF" -h build/kernel.elf | grep -E 'Class:|Machine:|Entry point' || true
    fi
fi

step "8/9" "Running host tests"
"$CXX" -std=c++17 -O2 -Wall -Wextra -pedantic -iquote include -DHOST_TEST \
    tests/fs_host_test.cpp fs/fs.cpp kernel/string.cpp kernel/rtc.cpp \
    -o "$HOST_TOOLS/fs_host_test"
"$HOST_TOOLS/fs_host_test" > /dev/null
"$CXX" -std=c++17 -O2 -iquote include -DHOST_TEST tests/sshkey_host_test.cpp net/sshkey.cpp net/crypto.cpp kernel/sha256.cpp -o "$HOST_TOOLS/sshkey_host_test"
"$HOST_TOOLS/sshkey_host_test" > /dev/null
# crash injection: power loss at sector writes of metadata-heavy operations (every 6th crash point here; stride 1 = full run), corruption repair
"$CXX" -std=c++17 -O2 -iquote include -DHOST_TEST tests/fs_crash_test.cpp fs/fs.cpp kernel/string.cpp kernel/rtc.cpp \
    -o "$HOST_TOOLS/fs_crash_test"
"$HOST_TOOLS/fs_crash_test" 6 > /dev/null
# virtio-9p mount layer (fs/fs9p.inc) against a fake 9P server backed by a POSIX directory, with fault injection
"$CXX" -std=c++17 -O2 -Wall -Wextra -iquote include -DHOST_TEST tests/fs9p_host_test.cpp fs/fs.cpp kernel/string.cpp kernel/rtc.cpp \
    -o "$HOST_TOOLS/fs9p_host_test"
"$HOST_TOOLS/fs9p_host_test" > /dev/null

# soft-float, libm and deflate (user libc) host tests
"$CXX" -std=c++17 -O2 -fno-strict-aliasing -ffp-contract=off -c userspace/libc/softfloat.cpp -o "$HOST_TOOLS/sf_plain.o"
"$CXX" -std=c++17 -O2 tests/softfloat_host_test.cpp "$HOST_TOOLS/sf_plain.o" -o "$HOST_TOOLS/softfloat_host_test"
"$HOST_TOOLS/softfloat_host_test" > /dev/null
for f in ulibm softfloat; do
    "$CXX" -std=c++17 -O2 -fno-strict-aliasing -ffp-contract=off -include tests/libm_rename.h -c "userspace/libc/$f.cpp" -o "$HOST_TOOLS/lm_$f.o"
done
"$CXX" -std=c++17 -O2 -c tests/libm_host_test.cpp -o "$HOST_TOOLS/lm_test.o"
"$CXX" -o "$HOST_TOOLS/libm_host_test" "$HOST_TOOLS/lm_test.o" "$HOST_TOOLS/lm_ulibm.o" "$HOST_TOOLS/lm_softfloat.o"
"$HOST_TOOLS/libm_host_test" > /dev/null
if echo '#include <zlib.h>' | "$CXX" -x c++ -fsyntax-only - 2>/dev/null; then
    "$CXX" -std=c++17 -O2 tests/deflate_host_test.cpp userspace/libc/deflate.cpp -lz -o "$HOST_TOOLS/deflate_host_test"
    "$HOST_TOOLS/deflate_host_test" > /dev/null
fi

"$CXX" -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -iquote include -DHOST_TEST \
    tests/net_host_test.cpp net/netstack.cpp \
    -o "$HOST_TOOLS/net_host_test"
"$HOST_TOOLS/net_host_test" > /dev/null

"$CXX" -std=c++17 -O2 -Wall -Wextra -pedantic -iquote include -DHOST_TEST \
    tests/mem_host_test.cpp memory/page_alloc.cpp kernel/fault.cpp \
    -o "$HOST_TOOLS/mem_host_test"
"$HOST_TOOLS/mem_host_test" > /dev/null

"$CXX" -std=c++17 -O2 -Wall -Wextra -pedantic -iquote include -DHOST_TEST \
    tests/syscall_host_test.cpp kernel/syscall.cpp kernel/fd.cpp \
    -o "$HOST_TOOLS/syscall_host_test"
"$HOST_TOOLS/syscall_host_test" > /dev/null

"$CXX" -std=c++17 -O2 -Wall -Wextra -pedantic -iquote include -DHOST_TEST \
    tests/diag_host_test.cpp kernel/diag.cpp \
    -o "$HOST_TOOLS/diag_host_test"
"$HOST_TOOLS/diag_host_test" > /dev/null

"$CXX" -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -iquote include -DHOST_TEST \
    tests/vfs_host_test.cpp fs/vfs.cpp fs/fs.cpp kernel/string.cpp kernel/rtc.cpp \
    -o "$HOST_TOOLS/vfs_host_test"
"$HOST_TOOLS/vfs_host_test" > /dev/null

"$CXX" -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -iquote include -DHOST_TEST \
    tests/sched_host_test.cpp process/sched_policy.cpp \
    -o "$HOST_TOOLS/sched_host_test"
"$HOST_TOOLS/sched_host_test" > /dev/null

"$CXX" -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -iquote include -DHOST_TEST \
    tests/env_host_test.cpp kernel/env.cpp kernel/string.cpp \
    -o "$HOST_TOOLS/env_host_test"
"$HOST_TOOLS/env_host_test" > /dev/null

"$CXX" -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -iquote include -DHOST_TEST \
    tests/fd_host_test.cpp tests/fd_net_stubs.cpp kernel/fd.cpp fs/fs.cpp kernel/string.cpp kernel/rtc.cpp \
    -o "$HOST_TOOLS/fd_host_test"
"$HOST_TOOLS/fd_host_test" > /dev/null

"$CXX" -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -iquote include -DHOST_TEST \
    tests/process_host_test.cpp process/process.cpp kernel/string.cpp \
    -o "$HOST_TOOLS/process_host_test"
"$HOST_TOOLS/process_host_test" > /dev/null

"$CXX" -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -iquote include -DHOST_TEST \
    tests/scheduler_process_host_test.cpp process/scheduler.cpp process/process.cpp kernel/string.cpp \
    -o "$HOST_TOOLS/scheduler_process_host_test"
"$HOST_TOOLS/scheduler_process_host_test" > /dev/null

"$CXX" -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -iquote include -DHOST_TEST \
    tests/smp_host_test.cpp kernel/smp.cpp \
    -o "$HOST_TOOLS/smp_host_test"
"$HOST_TOOLS/smp_host_test" > /dev/null
"$CXX" -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -iquote include -DHOST_TEST \
    tests/sha_host_test.cpp kernel/sha256.cpp \
    -o "$HOST_TOOLS/sha_host_test"
"$HOST_TOOLS/sha_host_test" > /dev/null
"$CXX" -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -iquote include -DHOST_TEST \
    tests/tls_host_test.cpp net/tls.cpp net/x509.cpp net/crypto.cpp kernel/sha256.cpp \
    -o "$HOST_TOOLS/tls_host_test"
"$HOST_TOOLS/tls_host_test" > /dev/null
"$CXX" -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -iquote include -DHOST_TEST \
    tests/crypto_host_test.cpp net/crypto.cpp kernel/sha256.cpp \
    -o "$HOST_TOOLS/crypto_host_test"
"$HOST_TOOLS/crypto_host_test" tests/crypto_vectors.txt > /dev/null
python3 tests/gen_pki.py "$HOST_TOOLS/pki" > /dev/null 2>&1 && {
"$CXX" -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -iquote include -DHOST_TEST \
    tests/x509_host_test.cpp net/x509.cpp net/crypto.cpp kernel/sha256.cpp \
    -o "$HOST_TOOLS/x509_host_test"
"$HOST_TOOLS/x509_host_test" "$HOST_TOOLS/pki" > /dev/null; } || echo "note: x509 host test skipped (python 'cryptography' module missing)"

"$CXX" -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -iquote include -DHOST_TEST \
    tests/console_host_test.cpp drivers/console.cpp drivers/console_font.cpp drivers/fb.cpp \
    -o "$HOST_TOOLS/console_host_test"
"$HOST_TOOLS/console_host_test" > /dev/null

# Input dispatcher (virtio-input / USB -> shell queue or GUI sink) and the native GUI (renderer clipping against guard bands,
# scaling, fonts, damaged asset blobs, tweens, gestures, apps, compositor, random input, allocation failures, leaks).
# Built with address + undefined-behaviour sanitizers when the toolchain has them.
host_san_build() {
    local out="$1"; shift
    if "$CXX" -std=c++17 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined "$@" -o "$out" 2>/dev/null; then
        return 0
    fi
    echo "note: sanitizers unavailable for $(basename "$out"); building without them"
    "$CXX" -std=c++17 -O1 -g "$@" -o "$out"
}
host_san_build "$HOST_TOOLS/input_host_test" -Wall -Wextra -pedantic -iquote include -DHOST_TEST tests/input_host_test.cpp
"$HOST_TOOLS/input_host_test" > /dev/null
host_san_build "$HOST_TOOLS/touch_host_test" -Wall -Wextra -pedantic -iquote include -DHOST_TEST tests/touch_host_test.cpp
"$HOST_TOOLS/touch_host_test" > /dev/null
# Doom's small C library (games/doom/rioos/rlibc_*.c, plain C) against the host's C library: its functions get the prefix hl_ (tests/doom_libc_rename.h)
doom_libc_test_build() {
    local f
    for f in rlibc_mem rlibc_fmt rlibc_str; do
        "$CXX" -x c -std=gnu99 -O1 -g -fno-builtin -Wall -Wextra -Werror "$@" -include tests/doom_libc_rename.h -Igames/doom/libc -Igames/doom/rioos \
            -c "games/doom/rioos/$f.c" -o "$HOST_TOOLS/doom_$f.o" || return 1
    done
    "$CXX" -x c -std=gnu99 -O1 -g -Wall -Wextra -Wno-format-nonliteral -Wno-format-security -Wno-format "$@" \
        -c tests/doom_libc_host_test.c -o "$HOST_TOOLS/doom_libc_host_test.o" || return 1
    "$CXX" "$@" "$HOST_TOOLS"/doom_rlibc_*.o "$HOST_TOOLS/doom_libc_host_test.o" -o "$HOST_TOOLS/doom_libc_host_test"
}
if ! doom_libc_test_build -fsanitize=address,undefined -fno-sanitize-recover=undefined 2>/dev/null; then
    echo "note: sanitizers unavailable for doom_libc_host_test; building without them"
    doom_libc_test_build
fi
"$HOST_TOOLS/doom_libc_host_test" > /dev/null
bash tests/run_scripts_test.sh > /dev/null
host_san_build "$HOST_TOOLS/web_host_test" -Wall -Wextra -Werror -pedantic -DHOST_TEST -iquote include \
    tests/web_host_test.cpp gui/web/web_url.cpp gui/web/web_http.cpp gui/web/web_html.cpp gui/web/web_chars.cpp
"$HOST_TOOLS/web_host_test" > /dev/null
GUI_HOST_SRC=()
for f in gui/graphics/*.cpp gui/components/*.cpp gui/core/*.cpp gui/desktop/*.cpp gui/apps/*.cpp gui/web/*.cpp; do
    [[ "$f" == */platform_kernel.cpp ]] || GUI_HOST_SRC+=("$f")
done
host_san_build "$HOST_TOOLS/gui_host_test" -Wall -Wextra -DHOST_TEST -iquote include -Itests \
    tests/gui_host_platform.cpp "${GUI_HOST_SRC[@]}" tests/gui_host_test.cpp
"$HOST_TOOLS/gui_host_test" gui/assets/gui_assets.bin > /dev/null

# MINIMAL SUCCESS
printf 'build success\n'

if [[ "$RUN_QEMU" -eq 1 ]]; then
    if command -v "${QEMU:-qemu-system-aarch64}" >/dev/null 2>&1; then
        exec "$SCRIPT_DIR/run.sh"
    else
        echo "ERROR: QEMU not found." >&2
        exit 1
    fi
fi