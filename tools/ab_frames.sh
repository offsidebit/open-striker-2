#!/usr/bin/env bash
# Compares the CPU time of builds on a machine with other load. A session is deterministic, so frame N is the same work
# in every run: each frame counts with the least time it took over all rounds, and what disturbed a run drops out.
#   tools/ab_frames.sh <cdi> <rounds> <reference binary> <binary>...
# SEED (77), FROM and TO (5000, 9000: the frames measured), JOBS (2 runs at a time), ARGS (--widescreen --msaa 1).
# Name the reference twice to see the noise. "halves" is the main thread over the even and the odd rounds alone: when
# they differ by more than the builds do, run more rounds.
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
[ $# -ge 3 ] || { sed -n '2,9p' "$0" >&2; exit 2; }
cdi="$1"; rounds="$2"; shift 2
from="${FROM:-5000}"; to="${TO:-9000}"; jobs="${JOBS:-2}"
read -r -a args <<< "${ARGS:---widescreen --msaa 1}"
tmp="$(mktemp -d "${TMPDIR:-/tmp}/vs2ab.XXXXXX")"; trap 'rm -rf "$tmp"' EXIT
running=0
for ((i = 0; i < rounds; ++i)); do
    n=0
    for bin in "$@"; do
        mkdir -p "$here/work/out/xdg"; cp -r "$here/work/out/xdg" "$tmp/xdg.$n.$i"
        env SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy XDG_DATA_HOME="$tmp/xdg.$n.$i" VS2_FAST=1 VS2_LOG=0 \
            VS2_RANDOM_INPUT="${SEED:-77}" VS2_CPU_TIMES="$tmp/$n.$i.txt" VS2_QUIT_FRAME=$((to + 1)) \
            "$bin" "${args[@]}" "$cdi" > /dev/null 2>&1 &
        n=$((n + 1)); running=$((running + 1))
        if ((running % jobs == 0)); then wait; fi
    done
done
wait
python3 - "$tmp" "$from" "$to" "$rounds" "$@" <<'P'
import os, sys
tmp, first, last, rounds = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), int(sys.argv[4])

def frames(path):   # frame -> (main, process) CPU microseconds
    rows = [line.split() for line in open(path)]
    out = {}
    for a, b in zip(rows, rows[1:]):
        if first <= int(a[0]) < last: out[int(a[0])] = (float(b[1]) - float(a[1]), float(b[2]) - float(a[2]))
    return out

def least(runs, column):   # ms per frame
    common = set.intersection(*(set(r) for r in runs))
    return sum(min(r[f][column] for r in runs) for f in common) / len(common) / 1e3

base = None
for n, name in enumerate(sys.argv[5:]):
    runs = [frames(f"{tmp}/{n}.{i}.txt") for i in range(rounds)]
    m = [least(runs, c) for c in (0, 1)]
    base = base or m
    halves = f"   halves {least(runs[0::2], 0):.3f} {least(runs[1::2], 0):.3f}" if rounds > 1 else ""
    print(f"{os.path.basename(name):16} main {m[0]:.3f} ms ({100 * (m[0] / base[0] - 1):+.1f}%)  "
          f"process {m[1]:.3f} ms ({100 * (m[1] / base[1] - 1):+.1f}%){halves}")
P
