#!/usr/bin/env bash
# Check the rewrites against the original code (src/game/rewrite_check.cpp) over played sessions, in parallel:
#   tools/check.sh <cdi> [seed:frames ...]
# The default sessions finish matches and reach the result and tournament screens. The checking program, vs2-check,
# runs the original of each function from the program image. A quick check while working: tools/check.sh <cdi> 77:12001
#   VS2_BIN=<binary>       (default build/vs2-check, which this script builds in build/)
#   VS2_CHECK_FIRST=<n>    how many calls of each function are compared before sampling (default 64)
#   VS2_CHECK_FROM=<n>     compare nothing before frame n; with VS2_CHEAT_WIN=1 that reaches the ending in a minute
#   VS2_CHECK_BYTES=1      list the bytes that differ (original/rewrite)
#   VS2_CHECK_OUT=<dir>    where the logs go (default work/out/check)
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
cdi="$1"; shift
bin="${VS2_BIN:-$here/build/vs2-check}"
[ -n "${VS2_BIN:-}" ] || cmake --build "$here/build" --target vs2-check -j "$(getconf _NPROCESSORS_ONLN)"
out="${VS2_CHECK_OUT:-$here/work/out/check}"; mkdir -p "$out"
sessions=("$@"); [ $# -gt 0 ] || sessions=(77:12001 51:20001 303:40001 13:40001 17:40001)
run_session() {
    local seed="$1" frames="$2" data; data="$(mktemp -d "${TMPDIR:-/tmp}/vs2check.XXXXXX")"
    mkdir -p "$data/xdg"; [ ! -d "$here/work/out/xdg" ] || cp -r "$here/work/out/xdg/." "$data/xdg/"
    # No screenshots, so nothing is rasterised: that changes nothing the checker compares.
    env SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy XDG_DATA_HOME="$data/xdg" VS2_FAST=1 VS2_CHECK_REWRITES=1 \
        VS2_DRAW_ONLY_SHOTS=1 VS2_RANDOM_INPUT="$seed" VS2_QUIT_FRAME="$frames" \
        "$bin" --scale 1 --msaa 1 "$cdi" > "$out/s$seed.log" 2>&1 || echo "seed $seed: exit code $?"
    rm -rf "$data"
}
for session in "${sessions[@]}"; do run_session "${session%%:*}" "${session##*:}" & done
wait
bad=0
for session in "${sessions[@]}"; do
    log="$out/s${session%%:*}.log"
    count="$(grep -ac MISMATCH "$log" || true)"
    echo "seed ${session%%:*}: $count mismatches, $(grep -ac '^\[rewrite\]   ' "$log" || true) functions called"
    grep -aE -m 20 'MISMATCH|FATAL' "$log" && bad=1 || true
    grep -a '^\[rewrite\]   ' "$log" > /dev/null || { echo "   the session did not reach its end"; bad=1; }
done
# Called in some session but compared in none (they read hardware: tools/gate.sh covers them).
for session in "${sessions[@]}"; do cat "$out/s${session%%:*}.log"; done | grep -a '^\[rewrite\]   ' |
    awk '{calls[$2] += $3; checked[$2] += $5} END {for (n in calls) if (calls[n] && !checked[n]) print "never compared: " n}' | sort || true
exit $bad
