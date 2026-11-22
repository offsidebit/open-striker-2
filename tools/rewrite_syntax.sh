#!/usr/bin/env bash
# Compile-check rewrite sources without regenerating the game:
#   tools/rewrite_syntax.sh src/game/player/distance.cpp [...]
# Declares <symbol>_orig for every VS2_GAME_FUNCTION in the files (the
# generator does that for real at the next regeneration) and runs the
# compiler in syntax-only mode with the project's include paths and warnings.
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
decl="$(mktemp --suffix=.h)"
trap 'rm -f "$decl"' EXIT
{
    echo '#pragma once'
    echo '#include "rc_runtime.h"'
    echo 'namespace vs2 {'
    { grep -ho '^VS2_GAME_FUNCTION(0x[0-9A-Fa-f]*, *[A-Za-z_0-9]*' "$@" || true; } | sed -E 's/.*, *([A-Za-z_0-9]+)$/void \1_orig(Sh4Ctx*); void \1(Sh4Ctx*);/'
    echo '}'
} > "$decl"
# A binding must be at file scope: the macro opens namespace vs2 itself, and
# inside a namespace the symbol would not be the one the game code calls.
for f in "$@"; do
    awk -v file="$f" '{ if ($0 ~ /^VS2_GAME_FUNCTION/ && depth > 0) { print file ":" NR ": VS2_GAME_FUNCTION inside a namespace or block" > "/dev/stderr"; bad = 1 }
                        n = gsub(/\{/, "{"); m = gsub(/\}/, "}"); depth += n - m }
                      END { exit bad }' "$f" || exit 1
done
for f in "$@"; do
    g++ -std=gnu++17 -fsyntax-only -Wall -Wextra -Wshadow -Werror -ffp-contract=off -DVS2_TIMING_SYNC -DVS2_RECOMP \
        -I"$here/src/cpu" -I"$here/src/hw" -I"$here/src/port" -I"$here/src/game" -I"$here/gen/recomp" \
        -include "$decl" "$f"
done
echo "syntax OK: $*"
