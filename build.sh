#!/usr/bin/env bash
# Build the native Linux port of Virtua Striker 2 from YOUR OWN disc image.
#
#   ./build.sh "/path/to/Virtua Striker 2 (USA).cdi" [--tuned]
#
# --tuned builds twice and lets the game play itself for a minute in between, off screen: the compiler then knows which
# code runs. It takes some minutes and the game needs about 12% less CPU.
# Extracts the program from the disc (its data tables are embedded in the game binary; at run time the disc supplies the
# assets) and builds build/vs2 and the launcher.
set -euo pipefail
cd "$(dirname "$0")"
DISC="${1:?usage: ./build.sh <Virtua Striker 2 disc image (.cdi)> [--tuned]}"
TUNED=0; [ "${2:-}" = --tuned ] && TUNED=1
WORK=work/build
mkdir -p "$WORK" gen/image

echo "== 1/2 extracting the program from the disc"
python3 tools/disc_extract.py "$DISC" "$WORK"
python3 tools/embed_image.py "$WORK/IP.BIN" "$WORK/1ST_READ.BIN" gen/image/game_image.cpp

echo "== 2/2 building the game"
if [ $TUNED = 1 ]; then
    # Object paths name the profile files, so both builds use the same directory.
    cmake -S . -B build/tuned -DCMAKE_BUILD_TYPE=Release -DVS2_LTO=OFF -DVS2_PROFILE=generate >/dev/null
    find build/tuned -name '*.gcda' -delete
    cmake --build build/tuned -j"$(nproc)" --target vs2
    echo "== the game plays itself for the profile"
    for seed in 501 502 503; do
        data="$(mktemp -d)"
        env SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy XDG_DATA_HOME="$data" VS2_FAST=1 VS2_LOG=0 \
            VS2_RANDOM_INPUT=$seed VS2_QUIT_FRAME=9001 \
            build/tuned/vs2 --scale 1 --msaa 1 --widescreen "$DISC" >/dev/null 2>&1 || echo "   session $seed ended early"
        rm -r "$data"
    done
    cmake -S . -B build/tuned -DCMAKE_BUILD_TYPE=Release -DVS2_LTO=ON -DVS2_PROFILE=use >/dev/null
    cmake --build build/tuned -j"$(nproc)"
    cp --remove-destination build/tuned/vs2 build/vs2
    if [ -f build/tuned/vs2-launcher ]; then cp --remove-destination build/tuned/vs2-launcher build/vs2-launcher; fi
else
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null
    cmake --build build -j"$(nproc)"
fi
echo
echo "done: build/vs2 \"$DISC\""
