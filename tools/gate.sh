#!/usr/bin/env bash
# Fast regression gate (about a minute): runs the scripted 12001-frame session with no rasterisation, at
# --scale 1 --msaa 1, and compares the bit-exact hash of every decoded frame and the raw audio with the baseline
# (work/out/baseline). Frame hashes are resolution-independent, so this is as strong as the pixel oracle for
# anything that changes what the game submits; use tools/bench.sh oracle (screenshots) at stage boundaries.
#   tools/gate.sh <cdi> [--widescreen|--4x3]     (default --widescreen)
#   tools/gate.sh <cdi> [mode] --rebase          accept this build as the new baseline (after a deliberate change)
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
cdi="$1"; shift
mode="--widescreen"; rebase=0
for a in "$@"; do case "$a" in --rebase) rebase=1 ;; --widescreen|--4x3) mode="$a" ;; *) echo "unknown option $a" >&2; exit 2 ;; esac; done
bin="${VS2_BIN:-$here/build/vs2}"
base="$here/work/out/baseline"; [ "$mode" = "--4x3" ] && base="$here/work/out/baseline_43"
tmp="$(mktemp -d "${TMPDIR:-/tmp}/vs2gate.XXXXXX")"; trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/xdg"; [ ! -d "$here/work/out/xdg" ] || cp -r "$here/work/out/xdg/." "$tmp/xdg/"   # saves to start from, if any
args=(--scale 1 --msaa 1); [ "$mode" = "--widescreen" ] && args+=(--widescreen)
env SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy XDG_DATA_HOME="$tmp/xdg" VS2_FAST=1 VS2_LOG=0 \
    VS2_RANDOM_INPUT="${VS2_BENCH_SEED:-77}" VS2_DRAW_ONLY_SHOTS=1 VS2_FRAME_HASH=1 VS2_INPUT_PER_PICTURE=1 VS2_WAV="$tmp/audio.raw" \
    VS2_QUIT_FRAME=12001 "$bin" "${args[@]}" "$cdi" 2>&1 | grep '\[framehash\]' > "$tmp/frames.txt" || true
sha256sum "$tmp/audio.raw" | awk '{print $1}' > "$tmp/audio.sha"
n=$(wc -l < "$tmp/frames.txt")
if [ "$rebase" = 1 ]; then
    mkdir -p "$base"; cp "$tmp/frames.txt" "$base/gate_frames.txt"; cp "$tmp/audio.sha" "$base/gate_audio.sha"
    echo "baseline updated: $n frame hashes"; exit 0
fi
[ -f "$base/gate_frames.txt" ] || { echo "no gate baseline in $base: run with --rebase on a trusted build" >&2; exit 2; }
ok=1
cmp -s "$tmp/frames.txt" "$base/gate_frames.txt" || { ok=0; echo "FRAMES DIFFER ($n vs $(wc -l < "$base/gate_frames.txt")):"
    python3 "$here/tools/frame_diff.py" "$base/gate_frames.txt" "$tmp/frames.txt" | head -5; }
cmp -s "$tmp/audio.sha" "$base/gate_audio.sha" || { ok=0; echo "AUDIO DIFFERS"; }
[ $ok = 1 ] && echo "gate OK: $n frame hashes and audio identical" || exit 1
