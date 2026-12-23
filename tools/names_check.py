#!/usr/bin/env python3
"""Validate tools/sh4/names.txt: <address> <identifier> <description>.

Checks: hex address, valid C identifier, no duplicate address or identifier,
no clash with C++ keywords / runtime symbols.
usage: names_check.py [names.txt]
"""
import re, sys

path = sys.argv[1] if len(sys.argv) > 1 else "tools/sh4/names.txt"
RESERVED = {"main", "new", "delete", "class", "int", "float", "double", "char", "short", "long", "default",
            "switch", "case", "return", "register", "union", "struct", "template", "this", "operator",
            "R8", "R16", "R32", "W8", "W16", "W32", "lookup", "rc_call", "rc_run", "call_log"}
addrs, idents, errors = {}, {}, []
for no, line in enumerate(open(path), 1):
    if line.startswith("#") or not line.strip():
        continue
    parts = line.rstrip("\n").split(" ", 2)
    if len(parts) < 2 or not re.fullmatch(r"[0-9a-f]{8}", parts[0]):
        errors.append(f"{no}: bad line: {line.rstrip()}"); continue
    a, nm = int(parts[0], 16), parts[1]
    if not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]{0,63}", nm) or nm in RESERVED:
        errors.append(f"{no}: bad identifier {nm!r}")
    if a in addrs:
        errors.append(f"{no}: address {a:08x} already named {addrs[a]!r} (line {idents.get(addrs[a])})")
    if nm in idents:
        errors.append(f"{no}: identifier {nm!r} already used on line {idents[nm]}")
    addrs[a] = nm; idents.setdefault(nm, no)
print(f"{len(addrs)} names, {len(errors)} problems")
for e in errors[:50]:
    print("  " + e)
sys.exit(1 if errors else 0)
