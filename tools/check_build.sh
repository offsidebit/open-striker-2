#!/usr/bin/env bash
# Build the binary the rewrite checker runs: build-check/vs2, from an UNPRUNED, unmarked copy of the generated
# SH-4 code (gen-check/recomp). The checker replays the original body of every rewritten function, and those
# bodies may call functions that tools/recomp --prune removes from the normal build (build/vs2, used by the gate;
# the normal build is currently generated without --prune, see docs/11-next-steps.md section 3).
#   tools/check_build.sh
set -euo pipefail
cd "$(dirname "$0")/.."
python3 tools/names_check.py | tail -1
python3 tools/recomp/recomp.py work/build/1ST_READ.BIN work/build/flow.txt gen-check/recomp --sysram work/build/trace.txt.sysram
cmake -S . -B build-check -DCMAKE_BUILD_TYPE=Release -DVS2_RECOMP_DIR="$PWD/gen-check/recomp" >/dev/null
cmake --build build-check -j"$(nproc)" --target vs2 2>&1 | grep -E "error|warning: " | head -40 || true
[ -x build-check/vs2 ] || { echo "check build failed" >&2; exit 1; }
