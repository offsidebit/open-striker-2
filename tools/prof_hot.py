#!/usr/bin/env python3
"""Hottest instructions of one function in a VS2_PROFILE sample file: prof_hot.py <prof.txt> <vs2 binary> <symbol prefix>

Prints the sample count per instruction (top 16) with the disassembly around each, so a stall (a cache miss, a
dependency chain) can be told from spread-out cost."""
import collections, subprocess, sys
from prof_file import load, symbols

prof, binary, prefix = sys.argv[1], sys.argv[2], sys.argv[3]
lo, size, name = next(s for s in symbols(binary) if prefix in s[2] and ".cold" not in s[2])
hi = lo + size
print(name[:90], hex(lo), size, "bytes")
hits = collections.Counter(s.offset for s in load(prof, binary)[0] if s.module == "vs2" and lo <= s.offset < hi)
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
for a, n in hits.most_common(16):
    i = order.index(a) if a in lines else -1
    print(f"--- {n} samples at +{a - lo:#x}")
    for b in order[max(0, i - 3): i + 1]:
        print("   ", lines[b][:100])
