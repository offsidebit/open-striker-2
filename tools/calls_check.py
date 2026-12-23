#!/usr/bin/env python3
"""Check the functions.h headers of src/game against the functions bound with VS2_GAME_FUNCTION.

Every `GameFunction<address, native> symbol` must match the binding of that address. Prints how many calls go by name
and how many still go by address (call_game and its variants).
usage: calls_check.py            (from the repository root)
"""
import glob, re, sys

bound, errors, by_name, by_address = {}, [], 0, 0
sources = {f: open(f).read() for f in glob.glob("src/game/**/*.*", recursive=True) if f.endswith((".cpp", ".h"))}
for f, s in sources.items():
    for a, symbol, native in re.findall(r"VS2_GAME_FUNCTION\(\s*(0x\w+)\s*,\s*(\w+)\s*,\s*([^()]+?)\s*\)\s*\n", s):
        bound[int(a, 16)] = (symbol, native)
    by_name += len(re.findall(r"\bcall::\w+(?:\.tail)?\(", s))
    if not f.endswith("abi.h"):
        by_address += len(re.findall(r"\b(?:tail_)?call_game(?:_returning_to)?\s*[<(]", s))
listed = 0
for f, s in sources.items():
    for a, native, symbol in re.findall(r"constexpr GameFunction<(0x\w+),\s*([\w:]+)>\s*(\w+)\{", s):
        listed += 1
        if bound.get(int(a, 16)) != (symbol, native):
            errors.append(f"{f}: {symbol} is {native} at {a}, but that address is bound to {bound.get(int(a, 16))}")
print(f"{listed} functions called by name, {len(errors)} problems; calls: {by_name} by name, {by_address} by address")
for e in errors[:50]:
    print("  " + e)
sys.exit(1 if errors else 0)
