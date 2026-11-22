#!/usr/bin/env python3
"""Per-subsystem progress of the readable rewrite.

For every subsystem of the generated code: functions, functions that run in
play (from a VS2_CALLCOUNT file), functions with a real name, and functions
rewritten by hand in src/game (VS2_GAME_FUNCTION).

usage: tools/rewrite_progress.py [callcount file] [--markdown]
"""
import os
import re
import sys

here = os.path.dirname(os.path.abspath(__file__))
root = os.path.dirname(here)
gen = os.path.join(root, "gen", "recomp")
args = [a for a in sys.argv[1:] if not a.startswith("--")]
markdown = "--markdown" in sys.argv

live = set()
if args:
    live = {line.split()[0] for line in open(args[0]) if line.strip()}

rewritten = set()
for dirpath, _, files in os.walk(os.path.join(root, "src", "game")):
    for f in files:
        if f.endswith(".cpp"):
            for m in re.finditer(r"^VS2_GAME_FUNCTION(?:_BEHIND_PORT)?\(0x([0-9A-Fa-f]{8}),", open(os.path.join(dirpath, f)).read(), re.M):
                rewritten.add(f"{int(m.group(1), 16) & 0x1FFFFFFF:08x}")   # bindings may name a mirror (P2)

rows = {}
order = []
for f in sorted(os.listdir(gen)):
    m = re.match(r"(\w+?)_\d+\.cpp$", f)
    if not m:
        continue
    sub = m.group(1)
    if sub not in rows:
        rows[sub] = [0, 0, 0, 0]
        order.append(sub)
    for fm in re.finditer(r"^// ([a-zA-Z_]\w*) @ ([0-9a-f]{8}):|^void (\w+)\(Sh4Ctx\* c\) \{\n  RC_ENTER\(c, 0x([0-9a-f]{8})u\)",
                          open(os.path.join(gen, f)).read(), re.M):
        name, addr = (fm.group(3), fm.group(4)) if fm.group(3) else (None, None)
        if not name:
            continue
        r = rows[sub]
        r[0] += 1
        r[1] += addr in live
        r[2] += not name.startswith("sub_")
        r[3] += addr in rewritten

totals = [sum(r[i] for r in rows.values()) for i in range(4)]
if markdown:
    print("| subsystem | functions | run in play | named | rewritten |")
    print("|---|---:|---:|---:|---:|")
    for sub in order + ["total"]:
        r = rows.get(sub, totals)
        print(f"| {sub} | {r[0]} | {r[1] if live else '-'} | {r[2]} | {r[3]} |")
else:
    for sub in order + ["total"]:
        r = rows.get(sub, totals)
        print(f"{sub:10s} functions {r[0]:5d}  live {r[1]:5d}  named {r[2]:5d}  rewritten {r[3]:4d}")
