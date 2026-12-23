#!/usr/bin/env python3
"""Symbolize a VS2_PROFILE sample file: prof_report.py <prof.txt> <vs2 binary> [top N].

Prints the share of each thread, of each library, and of each function (of the program through `nm`; of a library
through its dynamic symbols, where a stripped library names its nearest exported function or nothing useful)."""
import collections, sys
from prof_file import load

samples, main = load(sys.argv[1], sys.argv[2])
top = int(sys.argv[3]) if len(sys.argv) > 3 else 25
n = len(samples)
print(f"{n} samples")
# CPU time per thread since the program started (the GL driver's threads block signals, so they are never sampled).
for line in open(sys.argv[1]):
    if line.startswith("thread "):
        _, tid, seconds, name = line.split(None, 3)
        if float(seconds) >= 0.05:
            print(f"  {float(seconds):7.2f} s  {name.strip()}{' (main)' if int(tid) == main else ''}")
for title, only in (("main thread", True), ("other threads", False)):
    if not any((s.thread == main) == only for s in samples):
        continue
    libraries = collections.Counter(s.module for s in samples if (s.thread == main) == only)
    print(f"{title}: " + ", ".join(f"{m} {100 * k / n:.1f}%" for m, k in libraries.most_common(8)))
hits = collections.Counter((s.module, f"{s.symbol} from {s.caller}" if s.caller else s.symbol) for s in samples)
for (module, name), k in hits.most_common(top):
    print(f"{100 * k / n:5.1f}%  {'' if module == 'vs2' else '[' + module + '] '}{name[:90]}")
