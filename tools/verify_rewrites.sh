#!/usr/bin/env bash
# Integrate and verify the hand-written rewrites (docs/08):
#   tools/verify_rewrites.sh <cdi> [outdir]
#
# 1. merge verified names (work/rewrite/names_*.tsv) into tools/recomp/names.txt
# 2. regenerate the recompiled code (originals of rewritten functions become <name>_orig)
# 3. configure + build
# 4. differential check over four full scripted sessions (seeds 77, 51, 303, 13:
#    12 000 to 40 000 frames) and the image/audio oracle, in parallel
# 5. summary: per-function checked calls and mismatches, oracle verdict
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
cdi="$1"
out="${2:-$here/work/out/verify}"
cd "$here"
mkdir -p "$out"

shopt -s nullglob
proposals=(work/rewrite/names_*.tsv)
if [ ${#proposals[@]} -gt 0 ]; then
    python3 - "${proposals[@]}" <<'PY'
import sys
path = "tools/recomp/names.txt"
lines = open(path).read().rstrip("\n").split("\n")
index = {l.split(" ", 1)[0]: i for i, l in enumerate(lines) if l and not l.startswith("#")}
changed = 0
for proposal in sys.argv[1:]:
    for row in open(proposal):
        row = row.strip()
        if not row or row.startswith("#"):
            continue
        addr, ident, *desc = row.replace("\t", " ").split(" ", 2)
        addr = addr.lower().removeprefix("0x")
        entry = f"{addr} {ident} {desc[0].strip() if desc else ''}".rstrip()
        if addr in index:
            if lines[index[addr]] != entry:
                lines[index[addr]] = entry
                changed += 1
        else:
            index[addr] = len(lines)
            lines.append(entry)
            changed += 1
# Uniqueness is checked on the result, so a batch may move a name from one address to another.
owners = {}
for l in lines:
    if l and not l.startswith("#"):
        a, ident = l.split(" ")[:2]
        if ident in owners and owners[ident] != a:
            sys.exit(f"names: {ident} would name both {owners[ident]} and {a}")
        owners[ident] = a
open(path, "w").write("\n".join(lines) + "\n")
print(f"names: {changed} entries updated")
# Bindings follow names.txt: rename VS2_GAME_FUNCTION symbols to the merged names.
import glob, re
ident_of = {l.split(" ", 1)[0]: l.split(" ")[1] for l in lines if l and not l.startswith("#")}
renamed = 0
for src in glob.glob("src/game/**/*.cpp", recursive=True):
    text = open(src).read()
    def fix(m):
        global renamed
        want = ident_of.get(m.group(1).lower())
        if want and want != m.group(2):
            renamed += 1
            return f"VS2_GAME_FUNCTION(0x{m.group(1)}, {want},"
        return m.group(0)
    new = re.sub(r"^VS2_GAME_FUNCTION\(0x([0-9A-Fa-f]{8}),\s*(\w+),", fix, text, flags=re.M)
    if new != text:
        open(src, "w").write(new)
print(f"bindings: {renamed} renamed to match names.txt")
PY
fi
python3 tools/names_check.py | tail -1

python3 tools/recomp/recomp.py work/build/1ST_READ.BIN work/build/flow.txt gen/recomp --sysram work/build/trace.txt.sysram
cmake -S . -B build >/dev/null
cmake --build build -j"$(nproc)" --target vs2 2>&1 | grep -E "error|warning: " | head -40 || true
[ -x build/vs2 ] || { echo "build failed" >&2; exit 1; }

# The check sessions take no screenshots: rasterisation is skipped (VS2_DRAW_ONLY_SHOTS) - it only costs time and
# changes nothing the checker compares.
run_check() {
    local seed=$1 frames=$2 xdg="$out/xdg_$1"
    rm -rf "$xdg"; cp -r work/out/xdg "$xdg"
    env SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy XDG_DATA_HOME="$xdg" VS2_FAST=1 VS2_CHECK_REWRITES=1 \
        VS2_DRAW_ONLY_SHOTS=1 VS2_RANDOM_INPUT="$seed" VS2_QUIT_FRAME="$frames" timeout -s KILL "${VS2_CHECK_TIMEOUT:-9000}" build/vs2 --widescreen --scale 1 --msaa 1 "$cdi" \
        > "$out/check_s$seed.log" 2>&1 || echo "check run seed $seed exited with $?" >&2
}
# Sessions as seed:frames. Seeds 303 and 13 run long enough to finish matches and reach the result and
# tournament screens the first two never see. VS2_VERIFY_SESSIONS overrides the list (e.g. "77:12001" for a
# quick check).
sessions=(${VS2_VERIFY_SESSIONS:-77:12001 51:20001 303:40001 13:40001 17:40001})
for session in "${sessions[@]}"; do
    run_check "${session%%:*}" "${session##*:}" &
done
tools/bench.sh oracle "$cdi" "$out/oracle" > /dev/null 2>"$out/oracle.err" || true
wait

echo "== differential check"
for session in "${sessions[@]}"; do
    seed="${session%%:*}"
    echo "-- seed $seed: $(grep -ac 'MISMATCH' "$out/check_s$seed.log" || true) mismatches"
    grep -a -m 40 'MISMATCH' "$out/check_s$seed.log" || true
    grep -a 'not checked by replay' "$out/check_s$seed.log" | sort -u || true
    grep -a '^\[rewrite\]   ' "$out/check_s$seed.log" |
        awk '{c += $5; m += $7} $7 + 0 > 0 {bad = bad "\n   mismatching: " $2 " (" $7 " of " $5 ")"}
             END {print "   " NR " functions, " c " checked calls, " m " mismatches" bad}' || true
done
# Called in some session but compared in none.
cat "$out"/check_s*.log | grep -a '^\[rewrite\]   ' |
    awk '{calls[$2] += $3; checked[$2] += $5} END {for (n in calls) if (calls[n] > 0 && checked[n] == 0) print "   never checked: " n}' |
    sort || true
echo "== oracle"
if diff <(cut -c1-64 work/out/oracle_sync/hashes.txt) <(cut -c1-64 "$out/oracle/hashes.txt") >/dev/null; then
    echo "identical to work/out/oracle_sync"
else
    echo "DIFFERENT from work/out/oracle_sync:"; diff work/out/oracle_sync/hashes.txt "$out/oracle/hashes.txt" || true
fi
