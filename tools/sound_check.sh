#!/usr/bin/env bash
# Checks the native sound driver (VS2_NATIVE_SOUND) against the ARM7 driver for one scripted session.
#   tools/sound_check.sh <cdi> [seed=77] [frames=12001] [outdir=work/out/sound_check]
# Runs the session in shadow mode (the ARM7 drives the game, the native driver runs in lockstep beside it; its
# AICA writes are traced as writer N) and compares the two drivers' register-write streams with
# tools/aica_trace_diff.py --pair. The [shadow] lines report sound RAM differences (VS2_SHADOW_VERBOSE=1 for
# details; VS2_SHADOW_NORESYNC=1 to keep the native state instead of resynchronising it after a difference).
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
cdi="$1"; seed="${2:-77}"; frames="${3:-12001}"; out="${4:-$here/work/out/sound_check}"
bin="${VS2_BIN:-$here/build/vs2}"
mkdir -p "$out"
tmp="$(mktemp -d "${TMPDIR:-/tmp}/vs2snd.XXXXXX")"; trap 'rm -rf "$tmp"' EXIT
cp -r "$here/work/out/xdg" "$tmp/xdg"
trace="$out/shadow_${seed}.txt"
env SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy XDG_DATA_HOME="$tmp/xdg" VS2_FAST=1 VS2_LOG=0 \
    VS2_RANDOM_INPUT="$seed" VS2_DRAW_ONLY_SHOTS=1 VS2_QUIT_FRAME="$frames" VS2_NATIVE_SOUND=shadow \
    VS2_AICA_TRACE="$trace" "$bin" --scale 1 --msaa 1 --widescreen "$cdi" 2>&1 | grep -E '^\[(shadow|snd)\]' \
    | tee "$out/shadow_${seed}.log" | tail -3 || true
python3 "$here/tools/aica_trace_diff.py" "$trace" --pair --no-counts | head -40
