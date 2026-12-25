#!/usr/bin/env bash
# Build the game (build/vs2) and its launcher (build/vs2-launcher). No game files are needed to build.
#
#   ./build.sh
#   ./build.sh --tuned "/path/to/Virtua Striker 2 (USA).cdi"
#
# --tuned builds twice and lets the game play itself for a minute in between, off screen: the compiler then knows which
# code runs. It takes some minutes and the game needs about 12% less CPU. Only this needs the disc image.
set -euo pipefail
cd "$(dirname "$0")"
usage="usage: ./build.sh [--tuned <Virtua Striker 2 disc image (.cdi)>]"
TUNED=0; DISC=""
case "$#:${1:-}" in
    0:) ;;
    2:--tuned) TUNED=1; DISC="$2"; [ -f "$DISC" ] || { echo "no such file: $DISC" >&2; exit 2; } ;;
    *) echo "$usage" >&2; exit 2 ;;
esac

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
if [ -f build/vs2-launcher ]; then echo "done: start build/vs2-launcher"; else echo "done: build/vs2 <disc image (.cdi)>"; fi
