#!/usr/bin/env bash
# Build the native Linux port of Virtua Striker 2 from YOUR OWN disc image.
#
#   ./build.sh "/path/to/Virtua Striker 2 (USA).cdi"
#
# Steps: extract the executables (embedded in the game binary; at run time the
# disc only supplies assets) -> recompile the ARM7 sound driver ->
# build the runtime -> short boot trace (captures code the startup installs in
# RAM) -> recompile the SH-4 game -> build build/vs2.
set -euo pipefail
cd "$(dirname "$0")"
DISC="${1:?usage: ./build.sh <Virtua Striker 2 disc image (.cdi)>}"
GEN=gen
WORK=work/build
mkdir -p "$WORK"
JOBS=$(nproc)

echo "== 1/6 extracting executables from the disc"
python3 tools/disc_extract.py "$DISC" "$WORK"
python3 tools/embed_image.py "$WORK/IP.BIN" "$WORK/1ST_READ.BIN" "$GEN/image/game_image.cpp"

echo "== 2/6 generating the reference interpreter"
python3 tools/recomp/gen_interp.py

echo "== 3/6 building the runtime"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build build -j"$JOBS" --target vs2_headless

echo "== 4/6 boot trace"
VS2_TRACE_OUT="$WORK/trace.txt" build/vs2_headless "$DISC" 150 0 >/dev/null 2>&1 || true
SEEDS="${XDG_DATA_HOME:-$HOME/.local/share}/vs2-native/seeds.txt"
cat tools/recomp/vs2_flow.txt "$WORK/trace.txt" > "$WORK/flow.txt"
if [ -f "$SEEDS" ]; then sed 's/^/C 00000000 /' "$SEEDS" >> "$WORK/flow.txt"; fi

echo "== 5/6 recompiling the game (SH-4 -> C++)"
python3 tools/recomp/recomp.py "$WORK/1ST_READ.BIN" "$WORK/flow.txt" "$GEN/recomp" --sysram "$WORK/trace.txt.sysram" --keep tools/recomp/migration_keep.txt --prune tools/recomp/prune.txt

echo "== 6/6 building the game"
cmake -S . -B build >/dev/null
cmake --build build -j"$JOBS" --target vs2
echo
echo "done: build/vs2 \"$DISC\""
