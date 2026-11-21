#!/usr/bin/env python3
"""Validate tools/recomp/names.txt: <address> <identifier> <description>.

Checks: hex address, valid C identifier, no duplicate address or identifier,
no clash with C++ keywords / runtime symbols, and (optionally) that the address
is a function the recompiler emitted (pass gen/recomp/rc_funcs.h).
usage: names_check.py [names.txt] [rc_funcs.h]
"""
import re, sys

path = sys.argv[1] if len(sys.argv) > 1 else "tools/recomp/names.txt"
funcs_h = sys.argv[2] if len(sys.argv) > 2 else None
RESERVED = {"main", "new", "delete", "class", "int", "float", "double", "char", "short", "long", "default",
            "switch", "case", "return", "register", "union", "struct", "template", "this", "operator",
            "R8", "R16", "R32", "W8", "W16", "W32", "lookup", "rc_call", "rc_run", "call_log"}
known = None
if funcs_h:
    known = {int(m, 16) for m in re.findall(r"#define F_([0-9a-f]{8})\b", open(funcs_h).read())}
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
    if known is not None and a not in known:
        errors.append(f"{no}: {a:08x} ({nm}) is not a recompiled function")
    addrs[a] = nm; idents.setdefault(nm, no)
print(f"{len(addrs)} names, {len(errors)} problems")
for e in errors[:50]:
    print("  " + e)
sys.exit(1 if errors else 0)
