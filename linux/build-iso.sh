#!/usr/bin/env bash
# Build build/rioos.iso: the UEFI loader (boot/uefi/loader.c -> EFI/BOOT/BOOTAA64.EFI) + build/kernel.elf + storage/disk.img in one
# El Torito UEFI CD image. Needs clang + lld (lld-link) + python3 only; run `bash linux/build.sh` first (kernel.elf, disk.img).
#   bash linux/build-iso.sh [-o path/to/rioos.iso]      (LOADER_WERROR=1: warnings of the loader are errors, as in the development builds)
set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR/.."

OUT="build/rioos.iso"
while [[ $# -gt 0 ]]; do
    case "$1" in
        -o) OUT="${2:?missing path after -o}"; shift 2 ;;
        -h|--help) sed -n 2,5p "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "ERROR: unknown argument: $1" >&2; exit 2 ;;
    esac
done

CLANG="${CLANG:-clang}"
LLD_LINK="${LLD_LINK:-}"
if [[ -z "$LLD_LINK" ]]; then
    for c in lld-link lld-link-20 lld-link-19 lld-link-18 lld-link-17 lld-link-16 lld-link-15 lld-link-14; do
        command -v "$c" >/dev/null 2>&1 && { LLD_LINK="$c"; break; }
    done
fi
[[ -n "$LLD_LINK" ]] || { echo "ERROR: lld-link not found (install the 'lld' package)" >&2; exit 1; }
PYTHON="${PYTHON:-}"
if [[ -z "$PYTHON" ]]; then
    for p in python3 python; do command -v "$p" >/dev/null 2>&1 && { PYTHON="$p"; break; }; done
fi
[[ -n "$PYTHON" ]] || { echo "ERROR: python3 not found" >&2; exit 1; }
command -v "$CLANG" >/dev/null 2>&1 || { echo "ERROR: clang not found" >&2; exit 1; }
for f in build/kernel.elf storage/disk.img; do
    [[ -s "$f" ]] || { echo "ERROR: $f missing - run 'bash linux/build.sh' first" >&2; exit 1; }
done

# an interrupted or killed link can leave a kernel.elf of the right size whose head is still zero: stop here, loudly
if [[ "$(head -c 4 build/kernel.elf | od -An -tx1 | tr -d ' \n')" != "7f454c46" ]]; then
    echo "ERROR: build/kernel.elf does not start with the ELF magic 7f 45 4c 46 (first bytes: $(head -c 8 build/kernel.elf | od -An -tx1))" >&2
    echo "       the kernel build was interrupted or is damaged - run: bash linux/build.sh --clean" >&2
    exit 1
fi

mkdir -p build/uefi "$(dirname "$OUT")"
"$CLANG" --target=aarch64-unknown-windows -ffreestanding -fno-stack-protector -mno-stack-arg-probe -fshort-wchar -fno-builtin \
    -mgeneral-regs-only -O2 -Wall -Wextra ${LOADER_WERROR:+-Werror} -c boot/uefi/loader.c -o build/uefi/loader.o
"$LLD_LINK" -subsystem:efi_application -entry:efi_main -nodefaultlib -machine:arm64 -brepro \
    -out:build/uefi/BOOTAA64.EFI build/uefi/loader.o
"$PYTHON" tools/mkiso.py -o "$OUT" --loader build/uefi/BOOTAA64.EFI --kernel build/kernel.elf --disk storage/disk.img
echo "ISO ready: $OUT"
