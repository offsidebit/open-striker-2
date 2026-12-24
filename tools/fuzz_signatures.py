#!/usr/bin/env python3
"""Writes the function list of the checker's own calls (VS2_CHECK_FUZZ, src/game/rewrite_fuzz.cpp) from the sources:
    tools/fuzz_signatures.py [skip-file] > list
One line per rewrite: its address, name, source file and parameters. Names in the skip file (one per line) are not called."""
import glob
import re
import sys

skip = set(open(sys.argv[1]).read().split()) if len(sys.argv) > 1 else set()
sources = {f: open(f).read() for f in glob.glob('src/game/**/*.cpp', recursive=True)}
definition = re.compile(r'^(?:static |inline |constexpr )*[\w:<>*&]+(?: [\w:<>*&]+)*[ &*]+(\w+)\(([^()]*)\)\s*\{', re.M)
defined = {}
for path, text in sources.items():
    for m in definition.finditer(text):
        defined.setdefault(m[1], []).append((path, m[2]))

for path, text in sorted(sources.items()):
    for m in re.finditer(r'^VS2_GAME_FUNCTION\w*\((0x\w+),\s*(\w+),\s*([^)]*)\)', text, re.M):
        native = re.split(r'[,<]', m[3])[0].strip().split('::')[-1]
        found = defined.get(native, [])
        here = [p for f, p in found if f == path] or [p for _, p in found]
        words, known = [], bool(here)
        for parameter in filter(None, (' '.join(p.split()) for p in here[0].split(','))) if here else []:
            parameter = parameter.split('=')[0].strip()
            kind, _, name = parameter.rpartition(' ')
            if not kind:
                kind, name = name, 'unnamed'
            name = re.sub(r'\W', '', name)
            if 'Sh4Ctx' in kind:
                words += [f'u:register{i}' for i in range(4)]
            elif 'ContextPointer' in parameter:
                words.append('c')
            elif 'guest_ref' in kind or '&' in parameter:
                words.append('u:at_' + name)
            elif kind.replace('const ', '') == 'float':
                words.append('f:' + name)
            elif re.fullmatch(r'(const )?(u?int(8|16|32)_t|bool|int|unsigned|char)', kind):
                words.append('u:' + name)
            else:
                known = False
        callable_ = known and m[2] not in skip
        print(('' if callable_ else '-') + m[1][2:], m[2], path[len('src/game/'):-4], *words)
