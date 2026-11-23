#!/usr/bin/env bash
# The fast development loop (about 10 minutes): the frame-hash gate, then the differential checker on one
# 12001-frame session with the first 8 calls of each function compared. Run the full tools/verify_rewrites.sh
# (seven sessions, 64 calls per function, pixel oracle) once per commit batch, not per edit.
#   tools/quick_check.sh <cdi>
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"; cd "$here"
cdi="$1"
cmake --build build -j"$(nproc)" --target vs2 2>&1 | grep -E "error|warning: " || true
tools/gate.sh "$cdi"
out="$(mktemp -d "${TMPDIR:-/tmp}/vs2quick.XXXXXX")"; trap 'rm -rf "$out"' EXIT
cp -r work/out/xdg "$out/xdg"
env SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy XDG_DATA_HOME="$out/xdg" VS2_FAST=1 VS2_LOG=0 \
    VS2_CHECK_REWRITES=1 VS2_CHECK_FIRST="${VS2_CHECK_FIRST:-8}" VS2_DRAW_ONLY_SHOTS=1 VS2_RANDOM_INPUT=77 \
    VS2_QUIT_FRAME=12001 build/vs2 --widescreen --scale 1 --msaa 1 "$cdi" > "$out/check.log" 2>&1 || true
m=$(grep -ac MISMATCH "$out/check.log" || true)
echo "checker: $m mismatches"
grep -a -m 10 MISMATCH "$out/check.log" || true
[ "$m" = 0 ]
