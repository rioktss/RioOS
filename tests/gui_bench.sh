#!/bin/bash
# GUI frame cost on the host. usage: bash tests/gui_bench.sh [prof]    (prof: build with -pg and print the flat profile)
cd "$(dirname "$0")/.." || exit 1
OUT=${TMPDIR:-/tmp}/gui_bench
SRC=()
for f in gui/graphics/*.cpp gui/components/*.cpp gui/core/*.cpp gui/desktop/*.cpp gui/apps/*.cpp; do
    [[ "$f" == */platform_kernel.cpp ]] || SRC+=("$f")
done
FLAGS="-O2"
[ "$1" = prof ] && FLAGS="-O2 -pg -fno-inline-functions"
g++ -std=c++17 $FLAGS -DHOST_TEST -iquote include -Itests tests/gui_host_platform.cpp "${SRC[@]}" tests/gui_bench.cpp -o "$OUT" || exit 1
"$OUT" gui/assets/gui_assets.bin
BENCH_LIGHT=1 "$OUT" gui/assets/gui_assets.bin | grep "settings scroll (light)"
if [ "$1" = prof ]; then gprof -b -p "$OUT" gmon.out 2>/dev/null | head -${TOP:-25}; rm -f gmon.out; fi
