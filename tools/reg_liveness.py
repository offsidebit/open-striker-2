#!/usr/bin/env python3
"""Entry liveness of SH-4 functions: registers read before written (implicit
inputs), transitively through calls with constant targets.

usage: tools/reg_liveness.py <hexaddr> [...]     (from the project root)

Reads work/build/1ST_READ.BIN: python3 tools/disc_extract.py <disc.cdi> work/build

Used to check that a rewrite passes every register a callee reads (docs/08).

Float registers are tracked physically: `frchg` swaps the front bank (fr) and
the back bank (xf, which holds XMTRX), and after `fschg` (FPSCR.SZ = 1) an
`fmov` of an even register moves the pair frN/frN+1 and of an odd one the
back-bank pair (XD). Functions are assumed entered with FR = SZ = 0; the bank
state is not merged where paths with different states join. Set
CONSERVATIVE=1 to report registers an earlier callee may have left behind.
"""
import os
import re
import sys

sys.path.insert(0, "tools/sh4")
import sh4dis as d  # noqa: E402

IMG = d.vs2_image("work/build/1ST_READ.BIN")
NAMES = {}
for line in open("tools/sh4/names.txt"):
    p = line.split(None, 2)
    if len(p) >= 2:
        try:
            NAMES[int(p[0], 16) & 0x1FFFFFFF] = p[1]
        except ValueError:
            pass

REGRE = re.compile(r"\b(r\d+|fr\d+|dr\d+|fv\d+|gbr|pr|macl|mach|fpul|fpscr|xmtrx)\b", re.IGNORECASE)
RMW = {"add", "addc", "addv", "sub", "subc", "subv", "and", "or", "xor", "shad", "shld", "xtrct", "fadd", "fsub",
       "fmul", "fdiv", "fmac", "div1", "and.b", "or.b", "xor.b"}
CMP = {"cmp/eq", "cmp/hs", "cmp/ge", "cmp/hi", "cmp/gt", "cmp/str", "tst", "tst.b", "fcmp/eq", "fcmp/gt", "div0s"}
MUL = {"mul.l", "muls.w", "mulu.w", "dmuls.l", "dmulu.l"}
SINGLE_RMW = {"shll", "shlr", "shal", "shar", "shll2", "shll8", "shll16", "shlr2", "shlr8", "shlr16", "rotl", "rotr",
              "rotcl", "rotcr", "dt", "fneg", "fabs", "fsqrt", "fsrra"}
READS_T = {"addc", "subc", "negc", "rotcl", "rotcr", "movt", "bt", "bf", "bt/s", "bf/s", "div1"}
WRITES_T = {"addc", "subc", "negc", "addv", "subv", "shll", "shlr", "shal", "shar", "rotl", "rotr", "rotcl", "rotcr",
            "dt", "cmp/pz", "cmp/pl", "clrt", "sett", "div0s", "div0u", "div1", "tas.b"} | CMP
CLOBBER = {f"r{i}" for i in range(8)} | {f"fr{i}" for i in range(12)} | {"T", "macl", "mach", "fpul"}
SAVE_OK = {f"r{i}" for i in range(8, 15)} | {f"fr{i}" for i in range(12, 16)} | {"pr", "macl", "mach"}
SPECIAL = {"div0s", "div0u", "div1", "mac.w", "mac.l", "trapa", "ldc", "ldc.l", "rte", "sleep", "ftrv", "fipr",
           "frchg", "fschg"}


def regs_of(text):
    out = set()
    for r in REGRE.findall(text):
        r = r.lower()   # the disassembler writes FPUL in capitals
        if r.startswith("dr"):
            n = int(r[2:])
            out |= {f"fr{n}", f"fr{n + 1}"}
        elif r.startswith("fv"):   # the disassembler numbers vectors 0..3: fvN is fr(4N)..fr(4N+3)
            n = 4 * int(r[2:])
            out |= {f"fr{n + k}" for k in range(4)}
        else:
            out.add(r)
    return out


def split_ops(s):
    ops, depth, cur = [], 0, ""
    for ch in s:
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
        if ch == "," and depth == 0:
            ops.append(cur)
            cur = ""
        else:
            cur += ch
    if cur:
        ops.append(cur)
    return [o.strip() for o in ops]


def rw(asm):
    """(name, reads, writes) of one instruction."""
    name, _, rest = asm.partition(" ")
    ops = split_ops(rest) if rest else []
    reads, writes = set(), set()

    def src(o):
        if o.startswith("@"):
            rr = regs_of(o)
            reads.update(rr)
            if o.endswith("+"):
                writes.update(rr)
        else:
            reads.update(regs_of(o))

    def dst(o, rmw):
        if o.startswith("@"):
            rr = regs_of(o)
            reads.update(rr)
            if o.startswith("@-"):
                writes.update(rr)
        else:
            rr = regs_of(o)
            writes.update(rr)
            if rmw:
                reads.update(rr)

    if name in ("jsr", "jmp", "braf", "bsrf"):
        reads.update(regs_of(rest))
    elif name in ("bt", "bf", "bt/s", "bf/s", "bra", "bsr", "rts", "nop", "clrt", "sett", "clrmac", "rte"):
        if name == "clrmac":
            writes |= {"macl", "mach"}
    elif name in SINGLE_RMW or (len(ops) == 1 and name in ("cmp/pz", "cmp/pl", "movt", "fldi0", "fldi1", "tas.b",
                                                           "pref", "ocbi", "ocbp", "ocbwb")):
        o = ops[0]
        if name in ("movt", "fldi0", "fldi1"):
            writes |= regs_of(o)
        elif name in ("cmp/pz", "cmp/pl", "pref", "ocbi", "ocbp", "ocbwb", "tas.b"):
            reads |= regs_of(o)
        else:
            reads |= regs_of(o)
            writes |= regs_of(o)
    elif name in CMP or name in MUL:
        for o in ops:
            src(o)
        if name in MUL:
            writes |= {"macl"} | ({"mach"} if name.startswith("dmul") else set())
    elif name == "fmac":
        for o in ops:
            src(o)
        writes |= regs_of(ops[-1])
    elif len(ops) == 2:
        src(ops[0])
        dst(ops[1], name in RMW)
    else:
        for o in ops:
            src(o)
    if name in READS_T:
        reads.add("T")
    if name in WRITES_T:
        writes.add("T")
    if name in ("float", "ftrc", "flds", "fsts", "fsca", "lds", "sts"):
        pass
    if name == "fsca":
        # The disassembler prints fsca's 3-bit field as drN; the pair written is DR(2N) = fr(2N), fr(2N + 1)
        # (op_fsca(c, N * 2) in the generated code). Other instructions print the real register number.
        field = int(ops[1][2:])
        writes -= regs_of(ops[1])   # the generic operand parse took drN at face value
        writes |= {f"fr{2 * field}", f"fr{2 * field + 1}"}
    return name, reads, writes


def remap(name, regs, bank, sz):
    """Physical names of the float registers an instruction names, given FPSCR.FR (bank) and FPSCR.SZ."""
    out = set()
    for r in regs:
        if r.startswith("fr"):
            n = int(r[2:])
            if sz and name in ("fmov", "fmov.s"):
                base = n & ~1
                phys = {f"fr{base}", f"fr{base + 1}"} if n % 2 == 0 else {f"xf{base}", f"xf{base + 1}"}
            else:
                phys = {r}
            if bank:
                phys = {("xf" + q[2:]) if q.startswith("fr") else ("fr" + q[2:]) for q in phys}
            out |= phys
        else:
            out.add(r)
    return out


# CONSERVATIVE=1: after a call only the result and scratch registers (r0..r3, fr0, T, MACH/MACL, FPUL) count as
# written, so a value an earlier callee leaves elsewhere is still reported as an input.
CONSERVATIVE = os.environ.get("CONSERVATIVE") == "1"
SUMMARY = {}
HELPERS = {0x0C02F8F4, 0x0C02F980, 0x0C02F998, 0x0C02F9B0, 0x0C02F9CC, 0x0C02FA74, 0x0C122400, 0x0C122420}
HELPER_CLOBBER = {"r0", "T", "fpul", "macl", "mach", "fr0", "fr1", "fr2", "fr3"}
ARGS = {f"r{i}" for i in range(4, 8)} | {f"fr{i}" for i in range(4, 12)}


def analyse(entry, depth=0):
    """Returns (implicit inputs: dict reg -> where, notes, rets)."""
    entry &= 0x1FFFFFFF
    if entry in SUMMARY:
        return SUMMARY[entry]
    SUMMARY[entry] = ({}, ["(recursive)"], [])
    inputs, notes, rets = {}, [], []
    # state: (defined frozenset, consts tuple, clobbered frozenset)
    states = {}
    work = [(entry, frozenset(), (), frozenset())]
    seen_count = {}
    while work:
        pc, defined, consts, clob = work.pop()
        key = pc
        prev = states.get(key)
        if prev is not None:
            pd, pc_, pcl = prev
            nd = pd & defined
            nc = tuple(sorted(set(pc_) & set(consts)))
            ncl = pcl | clob
            if nd == pd and nc == pc_ and ncl == pcl:
                continue
            defined, consts, clob = nd, nc, ncl
        states[key] = (defined, consts, clob)
        seen_count[key] = seen_count.get(key, 0) + 1
        if seen_count[key] > 50:
            notes.append(f"iteration limit at {pc:08x}")
            continue
        defined, consts, clob = set(defined), dict(consts), set(clob)

        def step(a):
            op = IMG.u16(a)
            mn, f = d.decode(op)
            asm = d.asm_text(a, op)
            name, reads, writes = rw(asm)
            bank, sz = consts.get("#bank", 0), consts.get("#sz", 0)
            reads = remap(name, reads, bank, sz)
            writes = remap(name, writes, bank, sz)
            if name == "frchg":
                consts["#bank"] = 1 - bank
            if name == "fschg":
                consts["#sz"] = 1 - sz
            if name in SPECIAL or name.startswith("ldc") or name.startswith("stc") and "gbr" not in asm:
                notes.append(f"{a:08x} special: {asm}")
            is_save = (asm.endswith(",@-r15") or (",@-r" in asm and asm.split(",@-")[0].split()[-1] in SAVE_OK))
            for r in reads:
                if r in ("r15", "fpscr", "pr"):
                    continue
                if r in ("pr",) and is_save:
                    continue
                if is_save and r not in ("r15",):
                    continue
                if r not in defined:
                    inputs.setdefault(r, f"{a:08x} {asm}")
                elif r in clob and r not in ("r0", "fr0"):
                    notes.append(f"{a:08x} reads {r} left by a callee: {asm}")
            defined.update(writes)
            clob.difference_update(writes)
            for w in writes:
                if not w.startswith("#"):
                    consts.pop(w, None)
            if mn == "movl_pc":
                la = d.pc_literal_addr(a, mn, f)
                consts[f"r{f['n']}"] = IMG.u32(la)
            if mn == "mova":
                consts["r0"] = d.pc_literal_addr(a, mn, f)
            return mn, f, asm, name

        mn, f, asm, name = step(pc)
        nxt = pc + 2
        if name in ("bt", "bf"):
            t = d.branch_target(pc, mn, f)
            work.append((t, frozenset(defined), tuple(sorted(consts.items())), frozenset(clob)))
            work.append((nxt, frozenset(defined), tuple(sorted(consts.items())), frozenset(clob)))
            continue
        if name in ("bt/s", "bf/s", "bra", "jmp", "jsr", "bsr", "rts", "braf", "bsrf"):
            # target register read before the slot
            tgt = None
            if name in ("jmp", "jsr"):
                rn = regs_of(asm.split(" ", 1)[1]).pop()
                tgt = consts.get(rn)
                if tgt is None:
                    notes.append(f"{pc:08x} indirect {asm}")
            elif name in ("bsr", "bra", "bt/s", "bf/s"):
                tgt = d.branch_target(pc, mn, f)
            step(pc + 2)
            after = pc + 4
            if name in ("bt/s", "bf/s"):
                work.append((tgt, frozenset(defined), tuple(sorted(consts.items())), frozenset(clob)))
                work.append((after, frozenset(defined), tuple(sorted(consts.items())), frozenset(clob)))
            elif name == "bra":
                work.append((tgt, frozenset(defined), tuple(sorted(consts.items())), frozenset(clob)))
            elif name in ("jsr", "bsr", "jmp", "bsrf"):
                if tgt is not None and depth < 12:
                    ci, cn, _ = analyse(tgt, depth + 1)
                    cname = NAMES.get(tgt & 0x1FFFFFFF, f"{tgt:08x}")
                    for r, where in ci.items():
                        if r in ("r14", "pr"):
                            continue
                        if r not in defined:
                            inputs.setdefault(r, f"via {cname} ({where})")
                        elif r not in ARGS and r not in ("gbr",):
                            notes.append(f"{pc:08x} IMPL callee {cname} reads {r} set here ({where})")
                        elif r in clob:
                            notes.append(f"{pc:08x} passes {r} left by an earlier callee to {cname}")
                    if any("special" in n or "indirect" in n for n in cn):
                        notes.append(f"{pc:08x} callee {cname} has special/indirect: " +
                                     "; ".join(n for n in cn if "special" in n or "indirect" in n)[:300])
                if name == "jmp":
                    rets.append(f"{pc:08x} tail jmp {tgt and NAMES.get(tgt & 0x1FFFFFFF, hex(tgt))}")
                    continue
                cl = HELPER_CLOBBER if tgt is not None and (tgt & 0x1FFFFFFF) in HELPERS else CLOBBER
                for r in cl:
                    if not CONSERVATIVE or r in ("r0", "fr0", "T", "macl", "mach", "fpul", "r1", "r2", "r3"):
                        defined.add(r)
                    consts.pop(r, None)
                clob |= cl
                work.append((after, frozenset(defined), tuple(sorted(consts.items())), frozenset(clob)))
            elif name == "rts":
                rets.append(f"{pc:08x} rts r0={'r0' in defined}{'(callee)' if 'r0' in clob else ''} "
                            f"fr0={'fr0' in defined}{'(callee)' if 'fr0' in clob else ''}")
            else:
                notes.append(f"{pc:08x} computed branch {asm}")
            continue
        work.append((nxt, frozenset(defined), tuple(sorted(consts.items())), frozenset(clob)))
    res = (inputs, sorted(set(notes)), sorted(set(rets)))
    SUMMARY[entry] = res
    return res


if __name__ == "__main__":
    for a in sys.argv[1:]:
        addr = int(a, 16)
        ins, notes, rets = analyse(addr)
        print(f"== {addr:08x} {NAMES.get(addr & 0x1FFFFFFF, '')}")
        for r in sorted(ins, key=lambda x: (len(x), x)):
            print(f"  in {r:5s} {ins[r]}")
        for n in notes[:25]:
            print("  note", n)
        for r in rets:
            print("  ret", r)
