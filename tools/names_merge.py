#!/usr/bin/env python3
"""Merge reviewed naming proposals into tools/recomp/names.txt.

usage: names_merge.py <proposal.tsv>... [--names tools/recomp/names.txt] [--dry-run]
Proposal lines: <addr>\t<identifier>\t<description>\t<high|medium|low>
- skips addresses that already have a name (existing names win)
- rejects invalid identifiers; resolves identifier collisions with an
  _<addr> suffix
- low-confidence proposals do not become identifiers: the function keeps
  sub_<addr> and the guess goes into the description ("tentative: <name> - ...")
  so a wrong guess never reads as fact in the code
Appends one section per run, sorted by address.
"""
import re, sys

args = [a for a in sys.argv[1:] if not a.startswith("--")]
names_path = "tools/recomp/names.txt"
if "--names" in sys.argv:
    names_path = sys.argv[sys.argv.index("--names") + 1]
    args = [a for a in args if a != names_path]
dry = "--dry-run" in sys.argv
have_addr, have_id = set(), set()
for l in open(names_path):
    if l.strip() and not l.startswith("#"):
        p = l.split(" ", 2); have_addr.add(p[0]); have_id.add(p[1])
props, stats = {}, {"ok": 0, "exists": 0, "bad": 0, "renamed": 0, "dupaddr": 0}
for path in args:
    for l in open(path):
        p = l.rstrip("\n").split("\t")
        if len(p) < 3 or not re.fullmatch(r"(0x)?[0-9a-fA-F]{8}", p[0].strip()):
            continue
        a = p[0].strip().lower().removeprefix("0x")
        nm = p[1].strip().lower()
        desc = " ".join(p[2].split())
        conf = p[3].strip().lower() if len(p) > 3 else "medium"
        if a in have_addr:
            stats["exists"] += 1; continue
        if a in props:
            stats["dupaddr"] += 1; continue
        if not re.fullmatch(r"[a-z_][a-z0-9_]{0,63}", nm):
            stats["bad"] += 1; print("bad identifier:", a, nm, file=sys.stderr); continue
        if conf == "low":
            desc = f"tentative: {nm} - {desc}"
            nm = f"sub_{a}"
        props[a] = [nm, desc, conf]
# collisions: with existing names or between proposals
seen = set(have_id)
for a in sorted(props):
    nm = props[a][0]
    if nm in seen:
        nm = f"{nm}_{a}"; stats["renamed"] += 1
        props[a][0] = nm
    seen.add(nm); stats["ok"] += 1
by_conf = {c: sum(1 for v in props.values() if v[2] == c) for c in ("high", "medium", "low")}
print(stats, by_conf)
if not dry and props:
    with open(names_path, "a") as f:
        f.write(f"# --- subsystem naming pass ({len(props)} functions; confidence high {by_conf['high']}, "
                f"medium {by_conf['medium']}, low {by_conf['low']}) ---\n")
        for a in sorted(props):
            f.write(f"{a} {props[a][0]} {props[a][1]}\n")
