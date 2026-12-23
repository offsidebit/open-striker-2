#!/usr/bin/env bash
# Build the native Linux port of Virtua Striker 2 from YOUR OWN disc image.
#
#   ./build.sh "/path/to/Virtua Striker 2 (USA).cdi"
#
# Extracts the program from the disc (its data tables are embedded in the game binary; at run time the disc supplies the
# assets) and builds build/vs2 and the launcher.
set -euo pipefail
cd "$(dirname "$0")"
DISC="${1:?usage: ./build.sh <Virtua Striker 2 disc image (.cdi)>}"
WORK=work/build
mkdir -p "$WORK" gen/image

echo "== 1/2 extracting the program from the disc"
python3 tools/disc_extract.py "$DISC" "$WORK"
python3 tools/embed_image.py "$WORK/IP.BIN" "$WORK/1ST_READ.BIN" gen/image/game_image.cpp

echo "== 2/2 building the game"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build build -j"$(nproc)"
echo
echo "done: build/vs2 \"$DISC\""
