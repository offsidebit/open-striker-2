#!/usr/bin/env python3
"""Disassemble functions of the original game: what a rewrite in src/game is compared with.

usage: python3 tools/sh4/disasm.py <hex address> [...]

Follows the code from each address (branches, not calls) and prints it in address order, with labels, the values of
literals, and the names of the functions and globals they point to (names.txt, globals.txt). Reads the
program from work/build/1ST_READ.BIN, which this command extracts from the disc:

    python3 tools/disc_extract.py <disc.cdi> work/build
"""
import os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import sh4dis as d

PHYS = 0x1FFFFFFF
NAMES = {}
for table in ("names.txt", "globals.txt"):
    for line in open(os.path.join(HERE, table)):
        parts = line.split(" ", 2)
        if len(parts) >= 2 and not line.startswith("#"):
            NAMES[int(parts[0], 16)] = parts[1]

CONDITIONAL, DELAYED = ("bt", "bf", "bts", "bfs"), ("bts", "bfs", "bra", "bsr", "jmp", "jsr", "braf", "bsrf", "rts", "rte")


def explore(image, entry):
    """The instructions of the function at `entry`, and the addresses branches go to."""
    code, labels, todo = set(), set(), [entry]
    while todo:
        pc = todo.pop()
        while pc not in code:
            code.add(pc)
            mn, f = d.decode(image.u16(pc))
            if mn in DELAYED:
                code.add(pc + 2)
            if mn in CONDITIONAL or mn == "bra":
                target = pc + 4 + d.sext(f["d"], 8 if mn != "bra" else 12) * 2
                labels.add(target)
                todo.append(target)
            if mn in ("bra", "jmp", "braf", "rts", "rte", "unknown"):
                break
            pc += 4 if mn in DELAYED else 2
    return sorted(code), labels


def name_of(value):
    return NAMES.get(value & PHYS if value >> 29 in (0, 4, 5) else value)


def show(image, entry):
    code, labels = explore(image, entry)
    print(f"== {entry:08x} {NAMES.get(entry, '')}")
    previous = None
    for pc in code:
        op = image.u16(pc)
        mn, f = d.decode(op)
        if previous is not None and pc != previous + 2:
            print("        ...")
        if pc in labels:
            print(f"{pc:08x}:")
        text, note = d.asm_text(pc, op), ""
        if mn in ("movl_pc", "movw_pc"):
            at = d.pc_literal_addr(pc, mn, f)
            value = image.u32(at) if mn == "movl_pc" else d.sext(image.u16(at), 16) & 0xFFFFFFFF
            note = f"= {value:08x} {name_of(value) or ''}"
        elif mn == "bsr":
            note = NAMES.get(pc + 4 + d.sext(f["d"], 12) * 2, "")
        elif mn in ("braf", "jmp"):
            note = "computed: a tail call or a switch (give its cases as further addresses)"
        print(f"  {pc:08x}  {text:32s}{'; ' + note.strip() if note.strip() else ''}")
        previous = pc


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    program = d.vs2_image(os.path.join(HERE, "..", "..", "work", "build", "1ST_READ.BIN"))
    for argument in sys.argv[1:]:
        show(program, int(argument, 16) & PHYS)
