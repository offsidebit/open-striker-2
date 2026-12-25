#!/usr/bin/env bash
# Performance benchmark and bit-exact oracle for the native build.
#
#   tools/bench.sh bench  <cdi>          ms/frame (CPU and wall) in fixed windows, unthrottled
#   tools/bench.sh oracle <cdi> <out>    screenshots + raw audio of a fixed run, hashed into <out>/hashes.txt
#   tools/bench.sh profile <cdi>         sampling profile of the match window
#
# Every run starts from the same save data (work/out/xdg) and the same scripted
# random input, so runs are deterministic: an optimization that does not change
# the game's timing must reproduce the oracle hashes exactly.
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
mode="$1"; cdi="$2"
bin="${VS2_BIN:-$here/build/vs2}"
seed="${VS2_BENCH_SEED:-77}"
tmp="$(mktemp -d "${TMPDIR:-/tmp}/vs2bench.XXXXXX")"
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$here/work/out/xdg"; cp -r "$here/work/out/xdg" "$tmp/xdg"
run() { env SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy XDG_DATA_HOME="$tmp/xdg" VS2_FAST=1 VS2_LOG=0 \
        VS2_RANDOM_INPUT="$seed" "$@"; }
case "$mode" in
bench)
    # 600-2400: attract / menus / loading;  6000-9000: in a match
    run VS2_BENCH=600:2400,6000:9000 VS2_QUIT_FRAME=9001 "$bin" --widescreen ${VS2_BENCH_ARGS:-} "$cdi" 2>&1 | grep '\[bench\]' ;;
ab)
    # A/B: alternate two configurations (env assignments in VS2_A / VS2_B, or
    # two binaries in VS2_BIN_A / VS2_BIN_B), N rounds, report the best run of
    # each - robust against other load on the machine.
    for i in $(seq "${VS2_AB_ROUNDS:-4}"); do
        for side in A B; do
            vars="VS2_$side"; binv="VS2_BIN_$side"
            rm -rf "$tmp/xdg"; cp -r "$here/work/out/xdg" "$tmp/xdg"
            run ${!vars:-} VS2_BENCH=6000:9000 VS2_QUIT_FRAME=9001 "${!binv:-$bin}" --widescreen --msaa 1 "$cdi" 2>&1 \
                | sed -n "s/.*main thread \([0-9.]*\) ms\/frame, process cpu \([0-9.]*\).*/$side \1 \2/p"
        done
    done | sort -k1,1 -k2,2n | awk '!seen[$1]++ {print "best", $1, $2, "ms/frame main thread,", $3, "ms/frame process CPU (match window)"}' ;;
oracle)
    # VS2_ORACLE_ARGS overrides the display options (default: --widescreen; set it empty for 4:3).
    # Runs into a fresh directory and fails unless every screenshot was written.
    out="$3"; mkdir -p "$out"; fresh="$tmp/oracle"; mkdir -p "$fresh"
    shots=900,2200,3000,5000,6500,8750,10100,12000
    # VS2_DRAW_ONLY_SHOTS rasterises only the eight captured frames. It is
    # verified neutral (docs/09): the frame hashes and every screenshot and the
    # audio are byte-identical, and the run drops from ~19 min to ~2 min, since
    # otherwise Mesa's software rasteriser redraws ~11,700 frames nobody sees.
    # VS2_FRAME_HASH gives the stronger check (docs/09): the decoded frames are
    # hashed bit-exactly, so an ordering or material change cannot hide behind
    # a screenshot that happens to look the same.
    # SDL's offscreen driver takes EGL device 0, the GPU (radeonsi here); the screenshot baseline was rasterised
    # by Mesa's software rasteriser, so the oracle pins EGL device 1 (llvmpipe) to stay comparable. Frame hashes
    # and audio do not depend on the rasteriser.
    run SDL_HINT_EGL_DEVICE="${VS2_ORACLE_EGL_DEVICE-1}" VS2_DRAW_ONLY_SHOTS=1 VS2_FRAME_HASH=1 VS2_SHOTS=$shots VS2_SHOTDIR="$fresh" \
        VS2_WAV="$fresh/audio.raw" VS2_QUIT_FRAME=12001 "$bin" \
        ${VS2_ORACLE_ARGS---widescreen} "$cdi" >"$fresh/run.log" 2>&1 || true
    n=$(ls "$fresh" | grep -c '^frame_.*\.png$' || true)
    if [ "$n" -ne 8 ] || [ ! -s "$fresh/audio.raw" ]; then
        echo "oracle run failed ($n of 8 screenshots):" >&2; tail -5 "$fresh/run.log" >&2; exit 1
    fi
    (cd "$fresh" && sha256sum frame_*.png audio.raw > hashes.txt)
    grep '\[framehash\]' "$fresh/run.log" > "$fresh/framehashes.txt"
    cp "$fresh"/hashes.txt "$fresh"/framehashes.txt "$fresh"/frame_*.png "$fresh"/audio.raw "$out"/ &&
        cat "$out/hashes.txt" && echo "frame hashes: $(wc -l < "$out/framehashes.txt")" ;;
profile)
    run VS2_PROFILE="$tmp/prof.txt" VS2_QUIT_FRAME=9001 "$bin" --widescreen --msaa 1 "$cdi" >/dev/null 2>&1
    python3 "$here/tools/prof_report.py" "$tmp/prof.txt" "$bin" ;;
*) echo "usage: $0 bench|oracle|profile <cdi> [outdir]" >&2; exit 2 ;;
esac
