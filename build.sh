#!/usr/bin/env bash
# Build the game (build/vs2) and its launcher (build/vs2-launcher) on Linux, macOS or Windows (in an MSYS2 UCRT64
# terminal). No game files are needed to build.
#
#   ./build.sh
#   ./build.sh --tuned "/path/to/Virtua Striker 2 (USA).cdi"
#
# --tuned builds twice and lets the game play itself for a minute in between, off screen: the compiler then knows which
# code runs. Linux with GCC only. It takes some minutes and the game needs about 12% less CPU. Only this needs the disc image.
set -euo pipefail
cd "$(dirname "$0")"
jobs="$(getconf _NPROCESSORS_ONLN 2>/dev/null || nproc)"
usage="usage: ./build.sh [--tuned <Virtua Striker 2 disc image (.cdi)>]"
TUNED=0; DISC=""
case "$#:${1:-}" in
    0:) ;;
    2:--tuned) TUNED=1; DISC="$2"; [ -f "$DISC" ] || { echo "no such file: $DISC" >&2; exit 2; } ;;
    *) echo "$usage" >&2; exit 2 ;;
esac

if [ $TUNED = 1 ]; then
    [ "$(uname -s)" = Linux ] || { echo "--tuned works only on Linux" >&2; exit 2; }
    # Object paths name the profile files, so both builds use the same directory.
    cmake -S . -B build/tuned -DCMAKE_BUILD_TYPE=Release -DVS2_LTO=OFF -DVS2_PROFILE=generate >/dev/null
    find build/tuned -name '*.gcda' -delete
    cmake --build build/tuned -j"$jobs" --target vs2
    echo "== the game plays itself for the profile"
    for seed in 501 502 503; do
        data="$(mktemp -d)"
        env SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy XDG_DATA_HOME="$data" VS2_FAST=1 VS2_LOG=0 \
            VS2_RANDOM_INPUT=$seed VS2_QUIT_FRAME=9001 \
            build/tuned/vs2 --scale 1 --msaa 1 --widescreen "$DISC" >/dev/null 2>&1 || echo "   session $seed ended early"
        rm -r "$data"
    done
    cmake -S . -B build/tuned -DCMAKE_BUILD_TYPE=Release -DVS2_LTO=ON -DVS2_PROFILE=use >/dev/null
    cmake --build build/tuned -j"$jobs"
    rm -f build/vs2 build/vs2-launcher
    cp build/tuned/vs2 build/vs2
    if [ -f build/tuned/vs2-launcher ]; then cp build/tuned/vs2-launcher build/vs2-launcher; fi
else
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null
    cmake --build build -j"$jobs"
fi
case "$(uname -s)" in
    MINGW*|MSYS*)   # the libraries next to the programs, which then start from the Explorer too
        for program in build/vs2.exe build/vs2-launcher.exe; do
            [ ! -f "$program" ] || ldd "$program" | awk -v from="$MINGW_PREFIX/" 'index($3, from) == 1 { print $3 }'
        done | sort -u | while read -r library; do cp -u "$library" build/; done
        # SDL2 may be a layer over SDL3, which it loads by name.
        [ ! -f "$MINGW_PREFIX/bin/SDL3.dll" ] || cp -u "$MINGW_PREFIX/bin/SDL3.dll" build/ ;;
esac
echo
if [ -f build/vs2-launcher ] || [ -f build/vs2-launcher.exe ]; then echo "done: start build/vs2-launcher"; else echo "done: build/vs2 <disc image (.cdi)>"; fi
