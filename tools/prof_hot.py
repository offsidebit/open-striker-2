#!/usr/bin/env python3
"""Hottest instructions of one function in a VS2_PROFILE sample file: prof_hot.py <prof.txt> <vs2 binary> <symbol prefix>

Prints the sample count per instruction (top 12) with the disassembly around each, so a stall (a cache miss, a
dependency chain) can be told from spread-out cost."""
import bisect, collections, subprocess, sys

prof, binary, prefix = sys.argv[1], sys.argv[2], sys.argv[3]
words = open(prof).read().split()
base, pcs = int(words[1], 16), [int(w, 16) for w in words[2:]]
syms, anchor = [], None
for line in subprocess.run(["nm", "-C", "-S", "--defined-only", binary], capture_output=True, text=True).stdout.splitlines():
    p = line.split(" ", 3)
    if len(p) == 4 and p[2] in "tTwW":
        syms.append((int(p[0], 16), int(p[1], 16), p[3]))
        if p[3].startswith("vs2::profiler_start("):
            anchor = int(p[0], 16)
load = base - anchor
lo = hi = None
for s in syms:
    if prefix in s[2]:
        lo, hi = s[0], s[0] + s[1]
        print(s[2][:90], hex(lo), s[1], "bytes")
        break
hits = collections.Counter(pc - load for pc in pcs if lo <= pc - load < hi)
print(sum(hits.values()), "samples in the function")
dis = subprocess.run(["objdump", "-d", "--no-show-raw-insn", "-C", binary, f"--start-address={lo}", f"--stop-address={hi}"],
                     capture_output=True, text=True).stdout.splitlines()
lines = {}
order = []
for l in dis:
    if ":\t" in l:
        a = int(l.split(":")[0].strip(), 16)
        lines[a] = l.strip()
        order.append(a)
for a, n in hits.most_common(12):
    i = order.index(a) if a in lines else -1
    print(f"--- {n} samples at +{a - lo:#x}")
    for b in order[max(0, i - 3): i + 1]:
        print("   ", lines[b][:100])
