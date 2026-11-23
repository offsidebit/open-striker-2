#!/usr/bin/env python3
"""Annotated disassembly of the live part of the ARM7 sound driver.

usage: arm_listing.py <SNDDRV.BIN> <live block addresses (hex, one per line)> [counts file ...]

A block is live when VS2_ARMCOUNT saw it execute. Contiguous live blocks are printed as regions with the number of
times each executed (summed over the count files), so the driver's loops, handlers and cold paths can be told apart.
"""
import collections, sys
import capstone

image = open(sys.argv[1], "rb").read()
live = sorted(int(l.split()[0], 16) for l in open(sys.argv[2]) if l.strip())
counts = collections.Counter()
for f in sys.argv[3:]:
    for l in open(f):
        a, n = l.split()
        counts[int(a, 16)] += int(n)
md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_ARM)
md.detail = False
live_set = set(live)
# A block runs until a branch, a return or a flag-setting change of PC: print every instruction word of a live
# block up to the next live-block start or control transfer (the recompiler's blocks are at most 24 instructions).
printed = set()
region = None
out = []
for start in live:
    if start in printed:
        continue
    addr = start
    out.append(f"\n; ---- block {start:06x}  executed {counts.get(start, 0)} times")
    for _ in range(24):
        if addr in printed or addr + 4 > len(image):
            break
        word = image[addr:addr + 4]
        ins = next(md.disasm(word, addr), None)
        text = f"{ins.mnemonic} {ins.op_str}" if ins else f".word {word.hex()}"
        out.append(f"{addr:06x}:  {text}")
        printed.add(addr)
        addr += 4
        if ins and (ins.mnemonic.startswith(("b", "ldm")) or "pc" in ins.op_str.split(",")[0:1]) and ins.mnemonic[0] in "bl":
            if ins.mnemonic.startswith(("b", "ldm")):
                break
        if addr in live_set:
            break
print("\n".join(out))
print(f"\n; {len(live)} live blocks, {len(printed)} instructions", file=sys.stderr)
