#!/usr/bin/env python3
"""Symbolize a VS2_PROFILE sample file: prof_report.py <prof.txt> <vs2 binary> [top N].

The file starts with "base <addr of vs2::profiler_start>", then one sampled host PC per
line. Addresses are mapped through `nm` relative to vs2::profiler_start.
"""
import bisect, collections, subprocess, sys

prof, binary = sys.argv[1], sys.argv[2]
top = int(sys.argv[3]) if len(sys.argv) > 3 else 25
words = open(prof).read().split()
base, pcs = int(words[1], 16), [int(w, 16) for w in words[2:]]
syms, anchor = [], None
for line in subprocess.run(["nm", "-C", "-S", "--defined-only", binary], capture_output=True, text=True).stdout.splitlines():
    p = line.split(" ", 3)
    if len(p) == 4 and p[2] in "tTwW":
        syms.append((int(p[0], 16), int(p[1], 16), p[3]))
        if p[3].startswith("vs2::profiler_start("):
            anchor = int(p[0], 16)
syms.sort()
starts = [s[0] for s in syms]
load = base - anchor
hits, libs = collections.Counter(), 0
for pc in pcs:
    off = pc - load
    i = bisect.bisect_right(starts, off) - 1
    if 0 <= off < 1 << 28 and i >= 0 and off < syms[i][0] + syms[i][1]:
        hits[syms[i][2][:80]] += 1
    elif 0 <= off < 1 << 28:
        hits["<unknown>"] += 1
    else:
        libs += 1
n = len(pcs)
print(f"{n} samples; shared libraries (GL driver, SDL, libc): {100 * libs / n:.1f}%")
for name, k in hits.most_common(top):
    print(f"{100 * k / n:5.1f}%  {name}")
