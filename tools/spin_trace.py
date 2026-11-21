#!/usr/bin/env python3
"""Resolve the '[timing]   stack' lines of a VS2_SPIN_TRACE run to function names.

usage: tools/spin_trace.py <vs2 binary> <log>
"""
import bisect, re, subprocess, sys
binary, log = sys.argv[1], sys.argv[2]
syms = []
for line in subprocess.run(["nm", "-C", binary], capture_output=True, text=True).stdout.splitlines():
    parts = line.split(" ", 2)
    if len(parts) == 3 and parts[0] and parts[1] in "tTwW":
        syms.append((int(parts[0], 16), parts[2]))
syms.sort()
addrs = [a for a, _ in syms]
def name(off):
    i = bisect.bisect_right(addrs, off) - 1
    return syms[i][1].replace("vs2::", "").split("(")[0] if i >= 0 else hex(off)
site = None
for line in open(log, errors="replace"):
    m = re.search(r"spin loop at ([0-9a-f]+)", line)
    if m: site = m.group(1)
    m = re.search(r"\[timing\]   stack (.*)", line)
    if m:
        chain = [name(int(x, 16)) for x in m.group(1).split()]
        chain = [c for c in chain if not c.startswith(("rc_events", "rc_spin"))]
        print(site, " <- ".join(chain[:7]))
