#!/usr/bin/env python3
"""Draft a hand rewrite of one recompiled game function: a reading aid, not a compiler.

usage: python3 tools/rewrite_draft.py <hexaddr> [--out FILE] [--no-asm] [--hex] [--no-callers]

Prints, for the function whose generated code starts with `RC_ENTER(c, 0x<addr>u)` in gen/recomp/*.cpp:

  1. a header: name and description (tools/recomp/names.txt), generated file, instruction count, callers (call
     sites found in gen/recomp), callees with their argument registers (tools/reg_liveness.py), FPU entry mode
     (work/out/fpaudit_all.txt), seed-77 call count (work/out/cc/exact77.txt), entry register inputs and whether
     callers read r0/fr0 after the call (a guess at the return type);
  2. the stack frame: prologue pushes, frame size (the `GuestFrame frame(N)` a rewrite opens), the frame offsets
     the body reads and writes, stack arguments and words pushed before calls (`PushedWords`);
  3. the constants: literal-pool values resolved from the program image, floats as exact hex-float literals with
     the decimal value and bits, addresses named from names.txt / globals.txt (`constexpr uint32_t kName = ...`);
  4. the body: basic blocks rebuilt from the listing, loops (back edges to a dominator) and if/else regions
     structured over the original block order, everything else as labelled gotos;
  5. per block, symbolic register values (r4..r7 = arg0..arg3, r14 = context, r15 = the frame) so that memory
     accesses read as `load<int16_t>(arg0 + 36)` / `store<float>(...)` and calls as
     `call_game<uint32_t>(kName, args...)` with the arguments the callee actually reads.

Every statement carries `// <pc> <asm>` of the instruction that produced it, so the draft can be put next to the
generated listing. Spots the tool cannot decide are marked `/* ? */`. At the end: a self-check that compares the
decoded loads, stores and compares with the generated C of the same instruction, the instructions whose effect
shows nowhere in the draft (results nothing reads, or values folded into something that was dropped), and notes.

What it assumes and does not do (check these by hand):
  - FPSCR.SZ = PR = 0 (FPU entry mode 1): `if (fsz)` pair moves are ignored; fschg/frchg/fpscr writes are flagged
    and the analysis after them is wrong.
  - Calls preserve r8..r14, fr12..fr15 and clobber the rest (the compiler runtime helpers reg_liveness knows keep
    more). A callee reading a register an earlier callee left behind shows up as `/* ? clobbered by call */`.
  - Loads are never moved past a store or a call; a value used more than once, or still live at the end of its
    block, is assigned to its register's variable (`r3 = ...;`). Words pushed for a call print as
    `{ PushedWords pushed{...}; call; }`; stack arguments read after the frame is open print as
    `load<T>(frame[N + 4n])` (stack_argument only works before any GuestFrame). Register variables are untyped in the draft:
    signed compares print `int32_t(x)` casts, unsigned ones `uint32_t(x)`.
  - The return type is a guess: r0 / fr0 are treated as results when callers read them after the call.
  - Structure is recovered only for the shapes the compiler emits (do/while with the test at the bottom, loops
    entered at their test, if/else regions with a single entry); everything else is a `goto`. Every block is
    printed exactly once.
  - It does not know struct layouts, names or meaning, and never claims the draft is correct: compare it with the
    listing, keep the rules of work/rewrite/BRIEF.md, and run the checker.
"""
import argparse
import bisect
import glob
import math
import os
import re
import struct
import sys
from collections import defaultdict

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)   # reg_liveness and the data files use paths relative to the project root
sys.path.insert(0, os.path.join(ROOT, "tools", "recomp"))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import sh4dis as d  # noqa: E402
import reg_liveness as rl  # noqa: E402

IMG = rl.IMG
GEN = "gen/recomp"
CODE_START, CODE_END = 0x0C010000, 0x0C129B60
# Floats inside the code range that the port patches at boot (widescreen): they must stay loads.
WIDESCREEN_PATCHED = {0x0C0E0C90, 0x0C09097C, 0x0C0F9458, 0x0C0F97D8}
CONTEXT_ANGLE = 0x0C05ABE0   # math_atan2_fixed, the routine at context word +0 (abi.h context_angle)
# Compiler runtime helpers with private register conventions and their native equivalents (libc/runtime.h).
RUNTIME_HELPERS = {
    0x0C122420: ("game_div", ("r1", "r0")),
    0x0C122400: ("game_mod", ("r1", "r0")),
    0x0C02F9CC: ("game_udiv", ("r1", "r0")),
    0x0C02FA74: ("game_umod", ("r1", "r0")),
    0x0C02F998: ("bitfield_extract_u32", ("r2", "r1")),
    0x0C02F9B0: ("bitfield_extract_s16", ("r2", "r1")),
    0x0C02F980: ("bitfield_extract_s32", ("r2", "r1")),
    0x0C02F92C: ("bitfield_store_u16", None),
    0x0C02F8F4: ("bitfield_store_u32", None),
    0x0C02F8BC: ("bitfield_store_s32", None),
    0x0C02FB2C: ("copy_struct_words", None),
    0x0C02FB38: ("copy_struct_words", None),
    0x0C02FBD0: ("copy_words_unrolled", None),
    0x0C02FC90: ("copy_bytes", None),
}
INT_ARGS = ["r4", "r5", "r6", "r7"]
FLOAT_ARGS = [f"fr{i}" for i in range(4, 12)]
CALL_CLOBBER = rl.CLOBBER   # r0..r7, fr0..fr11, T, macl, mach, fpul
ENTRY_NAMES = {"r4": "arg0", "r5": "arg1", "r6": "arg2", "r7": "arg3", "r14": "context"}
ENTRY_NAMES.update({f"fr{i}": f"arg_fr{i}" for i in range(4, 12)})
CVAR = {"T": "t"}   # C variable of a pseudo register


def cvar(reg):
    return CVAR.get(reg, reg)


def u32(v):
    return v & 0xFFFFFFFF


def s32(v):
    v &= 0xFFFFFFFF
    return v - (1 << 32) if v & 0x80000000 else v


def phys(a):
    return a & 0x1FFFFFFF


# ----------------------------------------------------------------------------------------------- name tables
def read_table(path):
    out = {}
    if not os.path.exists(path):
        return out
    for line in open(path, encoding="utf-8", errors="replace"):
        if line.startswith("#"):
            continue
        p = line.rstrip("\n").split(None, 2)
        if len(p) < 2:
            continue
        try:
            a = int(p[0], 16)
        except ValueError:
            continue
        out[phys(a)] = (p[1], p[2] if len(p) > 2 else "")
    return out


FUNCS = read_table("tools/recomp/names.txt")
GLOBALS = read_table("tools/recomp/globals.txt")
IDLE_LOOPS = set(read_table("tools/recomp/idle_loops.txt"))


def const_name(name):
    return "k" + "".join(p[:1].upper() + p[1:] for p in name.split("_") if p)


def func_name(a):
    e = FUNCS.get(phys(a))
    return e[0] if e else f"sub_{phys(a):08x}"


# ----------------------------------------------------------------------------------------------- listing
INSN_COMMENT = re.compile(r"// ([0-9a-f]{8})  (.*?)\s*$")
RE_ENTER = re.compile(r"RC_ENTER\(c, 0x([0-9a-f]{8})u\)")


class Listing:
    """The generated code of one function: its instruction addresses and the generated C per instruction."""

    def __init__(self, path, header, lines):
        self.path, self.header, self.lines = path, header, lines
        self.pcs, self.gen, self.asm = set(), {}, {}
        self.cases, self.resolved, self.idle = {}, {}, set()
        for line in lines:
            for m in re.finditer(r"RC_IDLE_L\(0x([0-9a-f]{8})u\)", line):
                self.idle.add(int(m.group(1), 16))
            m = INSN_COMMENT.search(line)
            if not m:
                continue
            pc, asm = int(m.group(1), 16), m.group(2)
            code = line[:m.start()].strip()
            self.pcs.add(pc)
            self.gen[pc], self.asm[pc] = code, asm
            if "(delay slot)" in asm:
                self.pcs.add(pc + 2)
                self.gen[pc + 2] = code
            if "switch (target" in code:
                self.cases[pc] = [int(x, 16) for x in re.findall(r"case 0x([0-9a-f]{8})u:", code)]
            r = re.search(r"\(target & 0x1FFFFFFFu\) == 0x([0-9a-f]{8})u\)", code)
            if r:
                self.resolved[pc] = int(r.group(1), 16)


_TEXTS = {}


def gen_texts():
    if not _TEXTS:
        for path in sorted(glob.glob(os.path.join(GEN, "*.cpp"))):
            with open(path, encoding="utf-8", errors="replace") as fh:
                _TEXTS[path] = fh.read()
    return _TEXTS


def find_listing(addr):
    key = f"RC_ENTER(c, 0x{addr:08x}u)"
    for path, text in gen_texts().items():
        i = text.find(key)
        if i < 0:
            continue
        start = text.rfind("\nvoid ", 0, i) + 1
        hstart = text.rfind("\n", 0, start - 1) + 1
        header = text[hstart:start].strip()
        end = text.find("\n}", i)
        return Listing(path, header if header.startswith("//") else "", text[start:end].split("\n"))
    return None


_CALLERS = {}


def find_callers(addr, own_name):
    """(call sites [(function, pc, asm)], functions that load the address from a literal pool)."""
    if addr not in _CALLERS:
        _CALLERS[addr] = scan_callers(addr, own_name)
    return _CALLERS[addr]


def scan_callers(addr, own_name):
    tok = f"0x{addr:08x}u"
    sites, taken = [], set()
    named = re.compile(r"; = " + re.escape(own_name) + r"\b") if own_name else None
    for path, text in gen_texts().items():
        if path.endswith("rc_table.cpp"):
            continue
        hits = []
        pos = text.find(tok)
        while pos >= 0:
            hits.append(pos)
            pos = text.find(tok, pos + 1)
        if named:
            hits += [m.start() for m in named.finditer(text)]
        if not hits:
            continue
        enters = [(m.start(), int(m.group(1), 16)) for m in RE_ENTER.finditer(text)]
        starts = [e[0] for e in enters]
        for pos in sorted(set(hits)):
            ls, le = text.rfind("\n", 0, pos) + 1, text.find("\n", pos)
            line = text[ls:le]
            k = bisect.bisect_right(starts, pos) - 1
            if k < 0:
                continue
            fn = enters[k][1]
            if fn == addr:
                continue
            m = INSN_COMMENT.search(line)
            if f"RC_TCALL(c, {tok})" in line or f"== {tok})" in line:
                if m:
                    sites.append((fn, int(m.group(1), 16), m.group(2).split("  ;")[0]))
            elif named and named.search(line):
                taken.add(fn)
    sites = sorted(set(sites))
    taken -= {s[0] for s in sites}
    return sites, sorted(taken)


def read_stats(addr):
    key = f"{addr:08x}"
    fp = cc = None
    for path, store in (("work/out/fpaudit_all.txt", "fp"), ("work/out/cc/exact77.txt", "cc")):
        if not os.path.exists(path):
            continue
        for line in open(path):
            if line.startswith(key):
                if store == "fp":
                    fp = line[len(key):].strip()
                else:
                    cc = line.split()[1]
                break
    return fp, cc


# ----------------------------------------------------------------------------------------------- decoding
class Insn:
    __slots__ = ("pc", "op", "mn", "f", "asm", "name", "slot")

    def __init__(self, pc):
        self.pc = pc
        self.op = IMG.u16(pc)
        self.mn, self.f = d.decode(self.op)
        self.asm = d.asm_text(pc, self.op)
        self.name = self.asm.split(" ", 1)[0]
        self.slot = False   # executes in the delay slot of the instruction before it


TERMINATORS = {"bt", "bf", "bts", "bfs", "bra", "jmp", "braf", "rts", "rte"}
CALLS = {"jsr", "bsr", "bsrf"}


class Block:
    def __init__(self, start):
        self.start, self.pcs = start, []
        self.kind, self.succ = "fall", []   # kind: fall cond goto ret tail switch end
        self.taken = self.fall = None
        self.term = None
        self.index = 0
        self.preds = set()

    def exec_order(self, ins):
        """Instructions in execution order: a delay slot runs before its branch takes effect."""
        out = []
        for k, pc in enumerate(self.pcs):
            i = ins[pc]
            if i.slot and k > 0 and self.pcs[k - 1] == pc - 2:
                continue   # runs with the branch before it
            if i.mn in d.DELAYED and (pc + 2) in ins:
                out.append(ins[pc + 2])
            out.append(i)
        return out


# ----------------------------------------------------------------------------------------------- expressions
class E:
    """A symbolic value. k: var int flt frame load bin un cast fn cmp not unk raw. ty: u (uint32) i (int) f b."""
    __slots__ = ("k", "a", "ty", "pcs", "origin")

    def __init__(self, k, a, ty="u", pcs=frozenset()):
        self.k, self.a, self.ty, self.pcs, self.origin = k, a, ty, pcs, None

    def children(self):
        out = []
        for x in self.a:
            if isinstance(x, E):
                out.append(x)
            elif isinstance(x, tuple):   # argument lists of fn nodes
                out.extend(y for y in x if isinstance(y, E))
        return out

    def size(self):
        return 1 + sum(c.size() for c in self.children())

    def has(self, kinds):
        return self.k in kinds or any(c.has(kinds) for c in self.children())

    def refs(self, name, skip=None):
        if skip is not None and self is skip:
            return False
        if self.k == "var" and self.a[0] == name:
            return True
        return any(c.refs(name, skip) for c in self.children())

    def atomic(self):
        return self.k in ("var", "int", "flt", "frame", "unk")


def pcs_of(*xs):
    out = frozenset()
    for x in xs:
        out |= x.pcs
    return out


def V(name, ty="u"):
    return E("var", (name,), ty)


def I(v, pc=None):
    return E("int", (u32(v),), "i", frozenset([pc]) if pc is not None else frozenset())


def mk(k, a, ty, pc, *kids):
    return E(k, a, ty, pcs_of(*kids) | (frozenset([pc]) if pc is not None else frozenset()))


def bin_ty(x, y):
    if "f" in (x.ty, y.ty):
        return "f"
    return "u" if "u" in (x.ty, y.ty) else "i"


def add(x, y, pc=None):
    if x.k == "int" and y.k != "int":
        x, y = y, x
    if y.k == "int":
        c = s32(y.a[0])
        if x.k == "int":
            return E("int", (u32(x.a[0] + c),), "i", pcs_of(x, y) | frozenset([pc] if pc else []))
        if x.k == "frame":
            return mk("frame", (x.a[0] + c,), "u", pc, x, y)
        if c == 0:
            return E(x.k, x.a, x.ty, pcs_of(x, y) | frozenset([pc] if pc else []))
        if x.k == "bin" and x.a[0] == "+" and x.a[2].k == "int":
            return add(x.a[1], E("int", (u32(x.a[2].a[0] + c),), "i", pcs_of(x, y)), pc)
    return mk("bin", ("+", x, y), bin_ty(x, y), pc, x, y)


def binop(op, x, y, pc=None):
    if op == "+":
        return add(x, y, pc)
    if op == "-" and y.k == "int" and x.ty != "f":
        return add(x, E("int", (u32(-s32(y.a[0])),), "i", y.pcs), pc)
    if x.k == "int" and y.k == "int" and op in ("-", "*", "&", "|", "^"):
        a, b = x.a[0], y.a[0]
        v = {"-": a - b, "*": a * b, "&": a & b, "|": a | b, "^": a ^ b}[op]
        return E("int", (u32(v),), "i", pcs_of(x, y) | frozenset([pc] if pc else []))
    if op == "*" and y.k == "int" and x.k != "int":   # constant first: 4 * i
        x, y = y, x
    if op == "*" and x.k == "int" and y.k == "bin" and y.a[0] == "*" and y.a[1].k == "int":   # 2 * (4 * i)
        return mk("bin", ("*", E("int", (u32(x.a[0] * y.a[1].a[0]),), "i"), y.a[2]), bin_ty(x, y), pc, x, y)
    if op == "&" and x.k == "int" and y.k != "int":
        x, y = y, x
    return mk("bin", (op, x, y), bin_ty(x, y), pc, x, y)


def cmp(op, sign, x, y, pc):
    return mk("cmp", (op, sign, x, y), "b", pc, x, y)


FLIP = {"==": "!=", "!=": "==", "<": ">=", ">=": "<", ">": "<=", "<=": ">"}


def neg(e):
    if e.k == "not":
        return e.a[0]
    if e.k in ("and", "or"):   # De Morgan
        return E("or" if e.k == "and" else "and", (neg(e.a[0]), neg(e.a[1])), "b", e.pcs)
    if e.k == "cmp" and (e.a[1] != "f" or e.a[0] in ("==", "!=")):
        return E("cmp", (FLIP[e.a[0]], e.a[1], e.a[2], e.a[3]), "b", e.pcs)
    return E("not", (e,), "b", e.pcs)


def subst(e, old, new):
    """e with every occurrence of the node `old` (by identity) replaced by `new`."""
    if e is old:
        return new
    if e.atomic():
        return e
    a = tuple(subst(x, old, new) if isinstance(x, E) else
              (tuple(subst(y, old, new) if isinstance(y, E) else y for y in x) if isinstance(x, tuple) else x)
              for x in e.a)
    if all(p is q for p, q in zip(a, e.a)):
        return e
    r = E(e.k, a, e.ty, e.pcs)
    r.origin = e.origin
    return r


def subst_var(e, name, new):
    if e.k == "var" and e.a[0] == name:
        return new
    if e.atomic():
        return e
    a = tuple(subst_var(x, name, new) if isinstance(x, E) else
              (tuple(subst_var(y, name, new) if isinstance(y, E) else y for y in x) if isinstance(x, tuple) else x)
              for x in e.a)
    if all(p is q for p, q in zip(a, e.a)):
        return e
    r = E(e.k, a, e.ty, e.pcs)
    r.origin = e.origin
    return r


FLOATS_USED = {}   # bits -> (decimal, hex-float literal)
STACK_ARGS = set()   # indexes of the stack arguments the draft reads
COVERED = set()      # pcs whose effect shows somewhere in the draft


def float_parts(bits):
    """(shortest decimal that reads back as these bits, exact hex-float literal) of a single float."""
    v = struct.unpack("<f", struct.pack("<I", bits))[0]
    short = None
    for p in range(1, 10):
        t = f"{v:.{p}g}"
        if struct.unpack("<I", struct.pack("<f", float(t)))[0] == bits:
            short = t
            break
    mant, exp = v.hex().split("p")   # 0x1.ad7f280000000p-24
    if "." in mant:
        mant = mant.rstrip("0").rstrip(".")
    return short, f"{mant}p{exp}f"


def float_literal(bits):
    """An exact C++ literal for the single float with these bits: a plain decimal when that decimal is the
    value exactly (0.5f, 3640.0f), otherwise the hex-float literal with the decimal and the bits beside it."""
    v = struct.unpack("<f", struct.pack("<I", bits))[0]
    if math.isnan(v) or math.isinf(v):
        return f"std::bit_cast<float>(0x{bits:08X}u)"
    if bits == 0x80000000:
        return "-0.0f"
    short, hexf = float_parts(bits)
    FLOATS_USED[bits] = (short, hexf)
    if float(short) == v:   # the decimal is exact: no rounding anywhere
        fixed = f"{v:.12f}".rstrip("0")
        fixed += "0" if fixed.endswith(".") else ""
        if len(fixed) <= 12:
            return fixed + "f"
    return f"{hexf} /* {short} = 0x{bits:08X} */"


class Names:
    """Named addresses used by the draft (printed as `constexpr uint32_t kName = ...` in the header)."""

    def __init__(self):
        self.used = {}

    def addr(self, v):
        a = phys(v)
        for table, kind in ((FUNCS, "function"), (GLOBALS, "data")):
            if a in table and (v >> 24) in (0x0C, 0x8C, 0xAC):
                n = const_name(table[a][0]) if not table[a][0].startswith("sub_") else None
                if n:
                    self.used[n] = (v, table[a][0], table[a][1], kind)
                    return n
                return f"0x{v:08X} /* {table[a][0]} */"
        return None


NAMES = Names()
HEX_OFFSETS = False


def looks_like_address(v):
    return (v >> 24) in (0x0C, 0x8C, 0xAC, 0xA0, 0xA5, 0xFF, 0x0D, 0x8D, 0xAD, 0x05, 0x04, 0x10, 0x11)


def int_text(v):
    s = s32(v)
    if -65536 < s < 65536:
        if HEX_OFFSETS and s >= 16:
            return f"0x{s:X}"
        return str(s)
    if looks_like_address(v):
        n = NAMES.addr(v)
        return n if n else f"0x{v:08X}"
    return f"0x{v:X}" + ("u" if v & 0x80000000 else "")


PREC_BIN = {"*": 80, "/": 80, "%": 80, "+": 70, "-": 70, "<<": 60, ">>": 60, "&": 40, "^": 35, "|": 30}


class Render:
    """Expression printer; knows the frame base so stack addresses print as frame[k]."""

    def __init__(self, frame_base):
        self.base = frame_base

    def __call__(self, e, p=0):
        COVERED.update(e.pcs)
        s, q = self.r(e)
        return f"({s})" if q < p else s

    def frame(self, off):
        k = off - self.base
        if k >= 0:
            return f"frame[{k}]"
        return f"(frame[0] - {-k}) /* ? below the frame: pushed words */"

    def r(self, e):
        k, a = e.k, e.a
        if k == "var":
            return a[0], 100
        if k == "int":
            s = int_text(a[0])
            return s, (100 if not s.startswith("-") else 90)
        if k == "flt":
            return float_literal(a[0]), 100
        if k == "frame":
            return self.frame(a[0]), 100
        if k == "unk":
            return f"{a[1]} /* ? {a[0]} */", 100
        if k == "raw":
            return a[0], a[1] if len(a) > 1 else 100
        if k == "load":
            ctype, addr = a
            if addr.k == "frame" and addr.a[0] >= 0 and addr.a[0] % 4 == 0:
                STACK_ARGS.add(addr.a[0] // 4)
                if self.base == 0:
                    return f"stack_argument<{ctype}>({addr.a[0] // 4})", 100
                # stack_argument is relative to the current r15: once the GuestFrame is open, go through it
                return f"load<{ctype}>({self.frame(addr.a[0])}) /* stack argument {addr.a[0] // 4} */", 100
            return f"load<{ctype}>({self(addr)})", 100
        if k == "bin":
            op, x, y = a
            p = PREC_BIN[op]
            # inside & | ^ every other operator gets parentheses, as people write it
            q = 101 if op in ("&", "|", "^") else p
            def side(z, prec):
                return self(z, q if z.k == "bin" and z.a[0] != op else prec)
            if op == "+" and y.k == "int" and s32(y.a[0]) < 0 and x.ty != "f":
                return f"{side(x, p)} - {int_text(u32(-s32(y.a[0])))}", p
            return f"{side(x, p)} {op} {side(y, p + 1)}", p
        if k == "un":
            return f"{a[0]}{self(a[1], 90)}", 90
        if k == "cast":
            return f"static_cast<{a[0]}>({self(a[1])})", 100
        if k == "fn":
            return f"{a[0]}({', '.join(self(x) for x in a[1])})", 100
        if k == "cmp":
            op, sign, x, y = a
            p = 45 if op in ("==", "!=") else 50
            return f"{self.operand(x, sign, p)} {op} {self.operand(y, sign, p + 1)}", p
        if k == "not":
            return f"!{self(a[0], 90)}", 90
        if k in ("and", "or"):
            p = 20 if k == "and" else 15
            op = "&&" if k == "and" else "||"
            # a || inside && gets parentheses, and so does && inside || (as compilers warn)
            return f"{self(a[0], 21 if k == 'or' else p)} {op} {self(a[1], 21 if k == 'or' else p + 1)}", p
        return f"/* ? {k} */", 100

    def operand(self, x, sign, p):
        if sign == "s" and x.ty == "u" and not (x.k == "int" and s32(x.a[0]) >= 0):
            return f"int32_t({self(x)})"
        if sign == "u" and x.ty == "i" and not (x.k == "int" and s32(x.a[0]) >= 0):
            return f"uint32_t({self(x)})"
        return self(x, p)


# ----------------------------------------------------------------------------------------------- the function
LOAD_TYPES = {1: ("int8_t", "i"), 2: ("int16_t", "i"), 4: ("uint32_t", "u")}
STORE_TYPES = {1: "uint8_t", 2: "uint16_t", 4: "uint32_t"}
CMP_SEM = {   # mnemonic -> (operator, signedness); T = Rn <op> Rm
    "cmpeq": ("==", "e"), "cmphs": (">=", "u"), "cmphi": (">", "u"), "cmpge": (">=", "s"), "cmpgt": (">", "s"),
    "fcmpeq": ("==", "f"), "fcmpgt": (">", "f"),
}
MEM_SIZE = {"b": 1, "w": 2, "l": 4}
STORES = {"movb_s", "movw_s", "movl_s", "movb_m", "movw_m", "movl_m", "movl_s4", "movb_s0d", "movw_s0d", "movb_s0",
          "movw_s0", "movl_s0", "fmov_s", "fmov_m", "fmov_s0"}


def mem_size(mn):
    return MEM_SIZE.get(mn[3], 4) if mn.startswith("mov") and len(mn) > 3 else 4


class Function:
    def __init__(self, addr, listing):
        self.addr, self.listing = addr, listing
        self.ins = {pc: Insn(pc) for pc in sorted(listing.pcs)}
        for pc, i in self.ins.items():
            if i.mn in d.DELAYED and (pc + 2) in self.ins:
                self.ins[pc + 2].slot = True
        self.notes = []          # (pc, text) analysis warnings
        self.callee_cache = {}
        self.prologue_pcs = set()
        self.build_blocks()
        self.find_prologue()
        self.compute_consts()
        self.compute_sp()
        self.returns = self.return_guess()
        self.compute_liveness()
        self.invariants = {}
        self.entry_names = dict(ENTRY_NAMES)
        if self.writes_r14():   # r14 is not the match context here
            self.entry_names["r14"] = "r14_in"

    # ---------------------------------------------------------------- blocks
    def build_blocks(self):
        pcs = sorted(self.ins)
        pcset = set(pcs)
        leaders = {self.addr}
        for pc in pcs:
            i = self.ins[pc]
            if i.mn in ("bt", "bf", "bts", "bfs", "bra"):
                t = d.branch_target(pc, i.mn, i.f)
                if t in pcset:
                    leaders.add(t)
            if i.mn in TERMINATORS:
                leaders.add(pc + (4 if i.mn in d.DELAYED else 2))
            if i.mn == "braf":
                leaders.update(t for t in self.listing.cases.get(pc, []) if t in pcset)
            if pc + 2 not in pcset:
                leaders.add(pc + 2)
        if self.ins[self.addr].slot:   # entered in a delay slot: the slot and the branch both continue after it
            leaders.add(self.addr + 2)
        for t in sorted(leaders & pcset):
            if self.ins[t].slot and t != self.addr:
                self.notes.append((t, "a branch lands in a delay slot; the block split there is approximate"))
        self.blocks, cur = [], None
        for pc in pcs:
            i = self.ins[pc]
            if cur is None or (pc in leaders and (not i.slot or pc == self.addr)):   # an entry can be a slot
                cur = Block(pc)
                self.blocks.append(cur)
            cur.pcs.append(pc)
            if i.mn in TERMINATORS:
                cur.term = i
            if (i.mn in TERMINATORS and i.mn not in d.DELAYED) or (i.slot and self.ins[pc - 2].mn in TERMINATORS):
                cur = None
        self.by_start = {b.start: b for b in self.blocks}
        for n, b in enumerate(self.blocks):
            b.index = n
            t = b.term
            end = b.pcs[-1] + 2
            if self.ins[b.pcs[-1]].mn in d.DELAYED and end == self.addr:
                end += 2   # a call whose delay slot is the entry: it returns after the slot
            if t is None:
                b.kind = "fall" if end in self.by_start else "end"
                b.fall = end
            elif t.mn in ("bt", "bf", "bts", "bfs"):
                b.kind, b.taken = "cond", d.branch_target(t.pc, t.mn, t.f)
                b.fall = t.pc + (4 if t.mn in ("bts", "bfs") else 2)
            elif t.mn == "bra":
                b.taken = d.branch_target(t.pc, t.mn, t.f)
                b.kind = "goto" if b.taken in self.by_start else "tail"
            elif t.mn == "braf":
                b.kind = "switch"
            elif t.mn == "jmp":
                b.kind = "tail"
            else:
                b.kind = "ret"
            if b.kind == "cond":
                b.succ = [x for x in (b.taken, b.fall) if x in self.by_start]
            elif b.kind == "goto":
                b.succ = [b.taken]
            elif b.kind == "fall":
                b.succ = [b.fall]
            elif b.kind == "switch":
                b.succ = [x for x in self.listing.cases.get(t.pc, []) if x in self.by_start]
            for s in b.succ:
                self.by_start[s].preds.add(b.start)
            if b.kind == "cond" and b.taken not in self.by_start:
                self.notes.append((t.pc, f"conditional branch out of the function to {b.taken:08x}"))
        self.entry = self.by_start[self.addr]
        self.merge_chains()

    def merge_chains(self):
        """A block that is the only way into the block it jumps or falls to absorbs it (e.g. a `bra` over a
        literal pool): values then flow on without being assigned at the boundary."""
        self.threaded = set()   # pcs of `bra`s that now continue inside their block
        changed = True
        while changed:
            changed = False
            for a in self.blocks:
                if a.kind not in ("goto", "fall"):
                    continue
                nxt = a.taken if a.kind == "goto" else a.fall
                b = self.by_start.get(nxt)
                if b is None or b is a or b is self.entry or b.preds != {a.start} or b.start < a.start:
                    continue   # (a backward jump is a loop's: merging it would reorder the loop)
                if a.kind == "goto":
                    self.threaded.add(a.term.pc)
                a.pcs += b.pcs
                a.term, a.kind, a.taken, a.fall, a.succ = b.term, b.kind, b.taken, b.fall, b.succ
                for s in b.succ:
                    self.by_start[s].preds.discard(b.start)
                    self.by_start[s].preds.add(a.start)
                self.blocks.remove(b)
                del self.by_start[b.start]
                changed = True
                break
        for n, b in enumerate(self.blocks):
            b.index = n

    # ---------------------------------------------------------------- stack
    def sp_delta(self, i, consts=None):
        """Change of r15 made by one instruction, or None when it is not a constant."""
        mn, f = i.mn, i.f
        writes = rl.rw(i.asm)[2]
        if "r15" not in writes:
            return 0
        if mn == "add" and f.get("n") == 15 and consts and f"r{f['m']}" in consts:
            return s32(consts[f"r{f['m']}"])   # a large frame: mov.w #-n,r0; add r0,r15
        if mn in ("movb_m", "movw_m", "movl_m", "fmov_m") and f.get("n") == 15:
            return -mem_size(mn) if mn != "fmov_m" else -4
        if mn.startswith(("stsl", "stcl")) and f.get("n") == 15:
            return -4
        if mn in ("movb_p", "movw_p", "movl_p", "fmov_p") and f.get("m") == 15:
            return mem_size(mn) if mn != "fmov_p" else 4
        if mn.startswith(("ldsl", "ldcl")) and f.get("n") == 15:
            return 4
        if mn == "addi" and f.get("n") == 15:
            return d.sext(f["i"], 8)
        return None

    def find_prologue(self):
        """Pushes of saved registers and the local area at entry: [(pc, what, bytes)], frame size."""
        self.prologue, self.prologue_pcs = [], set()
        total = 0
        consts, writer = {}, {}
        self.frame_setup_pcs = set()   # constants a large frame is made with (mov.w #-n,r0; add r0,r15)
        for i in self.entry.exec_order(self.ins):
            mn, f = i.mn, i.f
            dlt = self.sp_delta(i, consts)
            if mn == "add" and f["n"] == 15 and f"r{f['m']}" in writer:
                self.frame_setup_pcs.add(writer[f"r{f['m']}"])
            self.const_step(i, consts)
            for r in rl.rw(i.asm)[2]:
                writer[r] = i.pc
            if mn == "movl_m" and f["n"] == 15 and 8 <= f["m"] <= 14:
                what = f"r{f['m']}"
            elif mn == "fmov_m" and f["n"] == 15 and f["m"] >= 12:
                what = f"fr{f['m']}"
            elif mn in ("stsl_pr", "stsl_macl", "stsl_mach") and f["n"] == 15:
                what = mn.split("_")[1]
            elif mn in ("addi", "add") and f["n"] == 15 and dlt is not None and dlt < 0:
                what = "locals"
            elif mn in CALLS or mn in TERMINATORS:
                break
            else:
                continue
            size = -dlt
            total += size
            self.prologue.append((i.pc, what, size))
            self.prologue_pcs.add(i.pc)
        self.frame_size = total
        self.frame_base = -total

    def compute_sp(self):
        self.sp_in = {self.addr: 0}
        work = [self.entry]
        while work:
            b = work.pop()
            sp = self.sp_in[b.start]
            consts = dict(self.const_in.get(b.start, {}))
            for i in b.exec_order(self.ins):
                dlt = self.sp_delta(i, consts)
                self.const_step(i, consts)
                if dlt is None:
                    self.notes.append((i.pc, f"r15 changed by `{i.asm}`: frame offsets after it are guesses"))
                    dlt = 0
                sp += dlt
            for s in b.succ:
                if s not in self.sp_in:
                    self.sp_in[s] = sp
                    work.append(self.by_start[s])
                elif self.sp_in[s] != sp:
                    self.notes.append((s, f"stack depth differs where paths join ({self.sp_in[s]} / {sp})"))
        for b in self.blocks:
            self.sp_in.setdefault(b.start, self.frame_base)

    # ---------------------------------------------------------------- integer constants
    def const_step(self, i, k):
        """Effect of one instruction on the map register -> known 32-bit constant."""
        mn, f = i.mn, i.f
        n = f.get("n")
        val = None
        if mn == "movi":
            val = u32(d.sext(f["i"], 8))
        elif mn == "movw_pc":
            val = u32(d.sext(IMG.u16(d.pc_literal_addr(i.pc, mn, f)), 16))
        elif mn == "movl_pc":
            val = IMG.u32(d.pc_literal_addr(i.pc, mn, f))
        elif mn == "mova":
            k["r0"] = d.pc_literal_addr(i.pc, mn, f)
            return
        elif mn == "mov":
            val = k.get(f"r{f['m']}")
        elif mn == "addi" and f"r{n}" in k:
            val = u32(k[f"r{n}"] + d.sext(f["i"], 8))
        if mn in CALLS:
            info = self.callee(self.call_target(i, k))
            for r in (info[3] if info else CALL_CLOBBER):
                k.pop(r, None)
            return
        for r in rl.rw(i.asm)[2]:
            k.pop(r, None)
        if val is not None and mn in ("movi", "movw_pc", "movl_pc", "mov", "addi"):
            k[f"r{n}"] = val

    def compute_consts(self):
        self.const_in = {self.addr: {}}
        work = [self.entry]
        while work:
            b = work.pop()
            k = dict(self.const_in[b.start])
            for i in b.exec_order(self.ins):
                self.const_step(i, k)
            for s in b.succ:
                if s not in self.const_in:
                    self.const_in[s] = dict(k)
                    work.append(self.by_start[s])
                else:
                    old = self.const_in[s]
                    new = {r: v for r, v in old.items() if k.get(r) == v}
                    if new != old:
                        self.const_in[s] = new
                        work.append(self.by_start[s])
        for b in self.blocks:
            self.const_in.setdefault(b.start, {})

    # ---------------------------------------------------------------- calls
    def call_target(self, i, consts=None):
        """Static target of a call or jump instruction, when it can be found."""
        if i.mn == "bsr":
            return d.branch_target(i.pc, i.mn, i.f)
        if i.pc in self.listing.resolved:
            return self.listing.resolved[i.pc]
        if i.mn not in ("jsr", "jmp"):
            return None
        reg = f"r{i.f['n']}"
        b = self.block_of(i.pc)
        if consts is None and hasattr(self, "const_in"):
            consts = dict(self.const_in.get(b.start, {}))
            for j in b.exec_order(self.ins):
                if j.pc == i.pc:
                    break
                self.const_step(j, consts)
        if consts and reg in consts:
            return consts[reg]
        for pc in reversed([p for p in b.pcs if p < i.pc]):
            j = self.ins[pc]
            if reg in rl.rw(j.asm)[2]:
                if j.mn == "movl_pc" and f"r{j.f['n']}" == reg:
                    return IMG.u32(d.pc_literal_addr(j.pc, j.mn, j.f))
                if j.mn == "movl_l" and j.f["m"] == 14 and not self.writes_r14():
                    return CONTEXT_ANGLE   # mov.l @r14,rN: the context's direction routine
                return None
        defs = [j for j in self.ins.values() if reg in rl.rw(j.asm)[2] and j.pc not in self.prologue_pcs
                and not (j.mn == "movl_p" and j.f.get("m") == 15)]
        if len(defs) == 1 and defs[0].mn == "movl_pc":
            return IMG.u32(d.pc_literal_addr(defs[0].pc, defs[0].mn, defs[0].f))
        return None

    def writes_r14(self):
        if not hasattr(self, "_w14"):
            self._w14 = any("r14" in rl.rw(j.asm)[2] for j in self.ins.values()
                            if j.pc not in self.prologue_pcs and not (j.mn == "movl_p" and j.f.get("m") == 15))
        return self._w14

    def block_of(self, pc):
        if not hasattr(self, "_block_of") or len(self._block_of) != len(self.ins):
            self._block_of = {p: b for b in self.blocks for p in b.pcs}
        return self._block_of[pc]

    def callee(self, target):
        """(int argument registers, float argument registers, other inputs, clobbered set) of a callee."""
        if target is None:
            return None
        t = phys(target)
        if t not in self.callee_cache:
            try:
                ins, notes, _ = rl.analyse(t)
            except Exception as ex:   # the analysis is a heuristic; never let it stop the draft
                ins, notes = {}, [f"reg_liveness failed: {ex}"]
            ints = [r for r in INT_ARGS if r in ins]
            flts = [r for r in FLOAT_ARGS if r in ins]
            if ints:
                ints = INT_ARGS[:INT_ARGS.index(ints[-1]) + 1]
            if flts:
                flts = FLOAT_ARGS[:FLOAT_ARGS.index(flts[-1]) + 1]
            other = sorted(r for r in ins if r not in INT_ARGS + FLOAT_ARGS + ["r14", "pr", "r15"]
                           and not r.startswith("xf"))
            if any(r.startswith("xf") for r in ins):
                other.append("XMTRX")
            clob = rl.HELPER_CLOBBER if t in rl.HELPERS else CALL_CLOBBER
            self.callee_cache[t] = (ints, flts, other, set(clob), set(ins))
        return self.callee_cache[t]

    def insn_rw(self, i):
        """(reads, writes) of an instruction for the liveness analysis, calls and returns included."""
        _, reads, writes = rl.rw(i.asm)
        reads, writes = set(reads), set(writes)
        if i.pc in self.prologue_pcs:   # saving a register is not a use of its value
            return set(), set()
        if i.mn in CALLS or i.mn == "jmp":
            info = self.callee(self.call_target(i))
            if info is None:
                reads |= set(INT_ARGS + FLOAT_ARGS)
                clob = CALL_CLOBBER
            else:
                reads |= set(info[0] + info[1] + info[2])
                clob = info[3]
            if i.mn != "jmp":
                writes |= set(clob)
        elif i.mn == "rts":
            reads |= {r for r in ("r0", "fr0") if r in self.returns}
        reads -= {"pr", "r15"}
        writes -= {"pr", "r15"}
        return reads, writes

    # ---------------------------------------------------------------- return value
    def return_guess(self):
        """Registers (r0 / fr0) the callers read after calling this function."""
        self.ret_evidence = {}
        sites, _ = find_callers(self.addr, func_name(self.addr)) if not ARGS.no_callers else ([], [])
        self.callers = sites
        out = set()
        for reg in ("r0", "fr0"):
            n = sum(1 for _, pc, _ in sites if reads_after_call(pc + 4, reg))
            self.ret_evidence[reg] = (n, len(sites))
            if n:
                out.add(reg)
        return out

    # ---------------------------------------------------------------- liveness
    def compute_liveness(self):
        self.rw_cache = {pc: self.insn_rw(i) for pc, i in self.ins.items()}
        live_in = {b.start: set() for b in self.blocks}
        changed = True
        while changed:
            changed = False
            for b in reversed(self.blocks):
                live = set()
                for s in b.succ:
                    live |= live_in[s]
                for i in reversed(b.exec_order(self.ins)):
                    r, w = self.rw_cache[i.pc]
                    live = (live - w) | r
                if live != live_in[b.start]:
                    live_in[b.start] = live
                    changed = True
        self.live_in = live_in

    def live_out(self, b):
        out = set()
        for s in b.succ:
            out |= self.live_in[s]
        return out

    def live_after(self, b):
        """{pc: registers live after that instruction} for one block."""
        live = self.live_out(b)
        out = {}
        for i in reversed(b.exec_order(self.ins)):
            out[i.pc] = set(live)
            r, w = self.rw_cache[i.pc]
            live = (live - w) | r
        return out

    # ---------------------------------------------------------------- invariant registers
    def find_invariants(self):
        """Registers with one live definition whose value is a pure expression: named by it everywhere."""
        defs = defaultdict(list)
        for b in self.blocks:
            la = self.live_after(b)
            for i in b.exec_order(self.ins):
                for reg in self.rw_cache[i.pc][1]:
                    if reg in la[i.pc]:
                        defs[reg].append(i.pc)
        for reg in self.live_in[self.addr]:
            defs[reg].append("entry")
        self.defs = defs
        for _ in range(6):
            trees = {}
            for b in self.blocks:
                BlockRenderer(self, b, trees=trees).run()
            new = {}
            for reg, ds in defs.items():
                if len(ds) != 1 or reg in ("r15", "T", "macl", "mach", "fpul"):
                    continue
                if ds[0] == "entry":
                    if reg in self.entry_names:
                        new[reg] = V(self.entry_names[reg], "f" if reg.startswith("fr") else "u")
                    continue
                t = trees.get((ds[0], reg))
                if t is not None and pure(t, set(self.entry_names.values())):
                    new[reg] = t
            if set(new) == set(self.invariants):
                break
            self.invariants = new


def pure(e, names):
    """Whether a value depends only on constants, the frame and the function's entry values."""
    if e.k in ("load", "unk", "raw", "cmp", "not", "and", "or"):
        return False
    if e.k == "var":
        return e.a[0] in names
    return all(pure(c, names) for c in e.children())


def reads_after_call(pc, reg, budget=40):
    """Whether straight-line code from a return address reads `reg` before writing it (a caller's view)."""
    seen = set()
    work = [(pc, budget)]
    while work:
        pc, left = work.pop()
        while left > 0 and pc not in seen:
            seen.add(pc)
            left -= 1
            op = IMG.u16(pc)
            if op is None:
                break
            mn, f = d.decode(op)
            asm = d.asm_text(pc, op)
            _, r, w = rl.rw(asm)
            slot = None
            if mn in d.DELAYED:
                sop = IMG.u16(pc + 2)
                slot = rl.rw(d.asm_text(pc + 2, sop)) if sop is not None else None
            if reg in r or (slot and reg in slot[1]):
                return True
            if reg in w or (slot and reg in slot[2]) or mn in CALLS or mn in ("rts", "jmp", "braf", "rte"):
                break
            if mn in ("bt", "bf", "bts", "bfs"):
                work.append((d.branch_target(pc, mn, f), left))
                pc += 4 if mn in ("bts", "bfs") else 2
                continue
            if mn == "bra":
                pc = d.branch_target(pc, mn, f)
                continue
            pc += 2
    return False


# ----------------------------------------------------------------------------------------------- block renderer
class BlockOut:
    def __init__(self):
        self.stmts = []      # (pc, text)
        self.term = ("fall",)
        self.frame_acc = []  # (offset from frame base, 'R'/'W'/'&', ctype, pc)


class BlockRenderer:
    """Symbolic execution of one block. Every block starts from the same state (register variables, invariants,
    entry names in the entry block), so blocks render independently; live-out values are assigned at the end."""

    def __init__(self, fn, b, mat=None, trees=None):
        self.fn, self.b = fn, b
        self.mat = mat or set()         # origins to assign at their definition
        self.trees = trees              # analysis mode: (pc, reg) -> tree at definition
        self.uses = defaultdict(int)
        self.out = BlockOut()
        self.R = Render(fn.frame_base)
        self.state = {}
        self.pushed = []                # words pushed below the frame base: [(sp offset, tree)]
        self.push_pcs, self.pushed_used = [], False
        self.since_call = set()
        self.sp = fn.sp_in.get(b.start, 0)
        self.la = fn.live_after(b)
        self.cur = None
        self.live_now = None   # set at the end of the block: the live-out registers
        self.sz = self.fr = False   # FPSCR.SZ / FR as changed by fschg / frchg inside this block
        self.temps = 0

    # ---- state
    def default(self, reg):
        if reg in self.fn.invariants:
            return self.fn.invariants[reg]
        if self.b is self.fn.entry and reg in self.fn.entry_names:
            return V(self.fn.entry_names[reg], "f" if reg.startswith("fr") else "u")
        if reg == "r15":
            return E("frame", (self.sp,), "u")
        if reg in self.fn.const_in.get(self.b.start, {}):
            return I(self.fn.const_in[self.b.start][reg])
        return V(cvar(reg), "f" if reg.startswith("fr") else ("b" if reg == "T" else "u"))

    def rd(self, reg):
        if reg == "r15":
            return E("frame", (self.sp,), "u")
        e = self.state.get(reg)
        if e is None:
            e = self.state[reg] = self.default(reg)
        if e.origin is not None:
            self.uses[e.origin] += 1
        return e

    def wr(self, reg, e, pc):
        if reg == "r15":
            return
        if e.origin is None and not e.atomic():
            e.origin = (pc, reg)
        self.state[reg] = e
        if reg in INT_ARGS or reg in FLOAT_ARGS:
            self.since_call.add(reg)
        if self.trees is not None:
            self.trees[(pc, reg)] = e
        inv = self.fn.invariants.get(reg)
        if inv is not None and self.fn.defs.get(reg) == [pc]:
            self.state[reg] = inv   # the one definition of an invariant register: already named
            COVERED.update(e.pcs)
            return
        if e.origin in self.mat and e.origin[1] == reg:
            self.materialize(reg)

    def emit(self, pc, text, *trees):
        if pc is not None:
            COVERED.add(pc)
        self.out.stmts.append((pc, text))

    def live(self, reg):
        if self.live_now is not None:
            return reg in self.live_now
        return reg in self.la.get(self.cur, set()) if self.cur is not None else True

    # ---- materialization
    def materialize(self, reg, protect=(), busy=frozenset()):
        """Assign the register's pending value to its variable (`r3 = ...;`)."""
        e = self.state.get(reg)
        name = cvar(reg)
        if e is None or (e.k == "var" and e.a[0] == name) or \
                (reg in self.fn.invariants and e is self.fn.invariants[reg]):
            return
        self.before_write(name, reg, busy | {reg}, protect)
        e = self.state[reg]   # re-read: a temporary may have taken the old value
        self.emit(e.origin[0] if e.origin else self.cur, f"{name} = {self.R(e)};")
        nv = V(name, e.ty)
        self.state[reg] = nv
        if not e.atomic():
            for q, t in list(self.state.items()):
                if q != reg:
                    self.state[q] = subst(t, e, nv)

    def before_write(self, name, owner, busy, protect=()):
        """Before the variable `name` is assigned (the value of register `owner`, or a new value when owner is
        None): values still needed that read its old value are assigned first; a cycle gets a temporary."""
        progress = True
        while progress:
            progress = False
            skip = self.state.get(owner) if owner else None
            if skip is not None and skip.atomic():
                skip = None
            for q in list(self.state):
                t = self.state[q]
                if q == owner or not t.refs(name, skip):
                    continue
                if not (self.live(q) or q in protect):
                    continue
                if q in busy:
                    self.temps += 1
                    tmp = f"{name}_old{self.temps}"
                    self.emit(self.cur, f"const auto {tmp} = {name};")
                    for q2, t2 in list(self.state.items()):
                        self.state[q2] = subst_var(t2, name, V(tmp, t2.ty))
                else:
                    self.materialize(q, protect, busy)
                progress = True
                break

    def barrier(self, pc, call=False):
        """Before a store or a call: values that hold loads and are still needed are assigned first (and, at a
        call, values that read the scratch registers the call clobbers)."""
        scratch = [cvar(r) for r in CALL_CLOBBER] if call else []
        for reg in list(self.state):
            e = self.state[reg]
            if e.atomic() or not self.live(reg):
                continue
            if e.has(("load",)) or (call and any(e.refs(x) for x in scratch)):
                self.materialize(reg)

    # ---- memory
    def load(self, ctype, ty, addr, pc):
        if addr.k == "int":
            a = phys(addr.a[0])
            if CODE_START <= a < CODE_END and not (a & ~3) in WIDESCREEN_PATCHED and a not in self.fn.ins:
                size = {"int8_t": 1, "uint8_t": 1, "int16_t": 2, "uint16_t": 2}.get(ctype, 4)
                raw = IMG.u32(a & ~3) if size == 4 else IMG.u16(a & ~1)
                if raw is not None:
                    if ctype == "float":
                        return mk("flt", (raw,), "f", pc, addr)
                    if size == 1:
                        raw = (raw >> (8 * (a & 1))) & 0xFF
                    v = d.sext(raw, 8 * size) if ctype.startswith("int") and size < 4 else raw
                    return mk("int", (u32(v),), "i", pc, addr)
            if (a & ~3) in WIDESCREEN_PATCHED:
                self.fn.notes.append((pc, f"{a:08X} is patched at boot (widescreen): keep it a load"))
        if addr.k == "frame":
            self.out.frame_acc.append((addr.a[0] - self.fn.frame_base, "R", ctype, pc))
        return mk("load", (ctype, addr), ty, pc, addr)

    def store(self, ctype, addr, val, pc):
        if addr.k == "frame":
            self.out.frame_acc.append((addr.a[0] - self.fn.frame_base, "W", ctype, pc))
        self.emit(pc, f"store<{ctype}>({self.R(addr)}, {self.R(val)});")

    def note_frame_value(self, e, pc):
        if e.k == "frame":
            self.out.frame_acc.append((e.a[0] - self.fn.frame_base, "&", "", pc))

    # ---- execution
    def run(self):
        order = self.b.exec_order(self.fn.ins)
        n = len(order)
        k = 0
        while k < n:
            i = order[k]
            nxt = order[k + 1] if k + 1 < n else None
            # a delayed branch is listed after its slot; the branch's register operands are read before the slot
            if nxt is not None and i.slot and nxt.pc == i.pc - 2:
                self.delayed(nxt, i)
                k += 2
                continue
            self.cur = i.pc
            self.step(i)
            k += 1
        if self.b.term is None:
            self.end_of_block()
            self.out.term = ("fall", self.b.fall) if self.b.kind == "fall" else ("end", self.b.fall)
        return self.out

    def end_of_block(self, keep=()):
        live = self.fn.live_out(self.b)
        self.cur = None
        self.live_now = set(live) | set(keep)
        for reg in sorted(live, key=reg_order):
            if reg in ("r15",) or reg in keep:
                continue
            e = self.state.get(reg)
            if e is None:
                continue
            if e.k == "unk":   # garbage left by a call: nothing to carry over
                continue
            if e.k == "int" and all(self.fn.const_in.get(x, {}).get(reg) == e.a[0] for x in self.b.succ):
                COVERED.update(e.pcs)
                continue   # every successor knows the constant
            if self.trees is None and e.origin:
                self.uses[e.origin] += 1
            self.materialize(reg, protect=keep)

    def delayed(self, br, slot):
        mn, f = br.mn, br.f
        if mn in ("bts", "bfs"):
            self.cur = slot.pc
            if "T" in rl.rw(slot.asm)[2]:
                self.fn.notes.append((slot.pc, "/* ? */ delay slot changes T: the branch tests the value before it"))
                saved = self.state.get("T") or self.default("T")
                self.step(slot)
                self.state["T"] = saved
            else:
                self.step(slot)
            self.cur = br.pc
            self.cond_branch(br)
            return
        if mn in ("jsr", "jmp", "braf", "bsrf"):
            tgt = self.rd(f"r{f['n']}")
            self.cur = slot.pc
            before = self.state.get(f"r{f['n']}")
            self.step(slot)
            if self.state.get(f"r{f['n']}") is not before:
                self.fn.notes.append((slot.pc, "delay slot overwrites the jump register"))
            self.cur = br.pc
            if mn == "braf":
                self.switch(br, tgt)
            elif mn == "bsrf":
                self.call(br, add(tgt, I(br.pc + 4)), tail=False)
            else:
                self.call(br, tgt, tail=(mn == "jmp"))
            return
        self.cur = slot.pc
        self.step(slot)
        self.cur = br.pc
        if mn == "bsr":
            self.call(br, I(d.branch_target(br.pc, mn, f)), tail=False)
        elif mn == "bra" and br.pc in self.fn.threaded:
            pass   # the target block was merged into this one
        elif mn == "bra":
            self.end_of_block()
            t = d.branch_target(br.pc, mn, f)
            if t in self.fn.by_start:
                self.out.term = ("goto", t)
            else:
                self.fn.notes.append((br.pc, f"bra out of the function to {t:08x}: a tail call?"))
                self.out.term = ("tail", f"return tail_call_game({int_text(t)});  /* ? bra out of the function */")
        elif mn in ("rts", "rte"):
            self.ret(br)
        else:
            self.fn.notes.append((br.pc, f"unhandled delayed instruction {br.asm}"))

    def cond_branch(self, i):
        t = self.state.get("T") or self.default("T")
        if t.origin is not None:
            self.uses[t.origin] += 1
        self.state["T"] = t
        self.end_of_block(keep=("T",))
        c = self.state["T"]
        taken_if = c if i.mn in ("bt", "bts") else neg(c)
        self.out.term = ("cond", taken_if, self.b.taken, self.b.fall)

    def ret(self, i):
        self.end_of_block()
        r0 = self.state.get("r0")
        if not self.fn.callers and "r0" not in self.fn.returns and r0 is not None and r0.k not in ("unk", "var"):
            self.out.term = ("ret", f"return;  /* ? callers unknown: r0 = {self.R(r0)} may be the result */")
            return
        if "r0" in self.fn.returns:
            self.out.term = ("ret", f"return {self.R(self.rd('r0'))};")
        elif "fr0" in self.fn.returns:
            self.out.term = ("ret", f"return {self.R(self.rd('fr0'))};")
        else:
            self.out.term = ("ret", "return;")

    def switch(self, i, tgt):
        cases = self.fn.listing.cases.get(i.pc, [])
        base = i.pc + 4
        COVERED.update(tgt.pcs)
        self.end_of_block()
        entries, index = [], None
        if tgt.k == "load" and tgt.a[1].k == "bin" and tgt.a[1].a[0] == "+":
            ctype = tgt.a[0]
            x, y = tgt.a[1].a[1], tgt.a[1].a[2]
            table, idx = (x, y) if x.k == "int" else (y, x) if y.k == "int" else (None, None)
            size = 2 if ctype == "int16_t" else 1 if ctype == "int8_t" else 4
            if table is not None:
                tab = table.a[0]
                if idx.k == "bin" and idx.a[0] == "*" and idx.a[1].k == "int" and idx.a[1].a[0] == size:
                    index = self.R(idx.a[2])
                elif size == 1:
                    index = self.R(idx)
                for n in range(256):
                    raw = IMG.u16(tab + size * n) if size == 2 else IMG.u32(tab + 4 * n) if size == 4 \
                        else (IMG.u16((tab + n) & ~1) >> (8 * ((tab + n) & 1))) & 0xFF
                    off = d.sext(raw, 8 * size) if size < 4 else s32(raw)
                    if u32(base + off) not in cases:
                        break
                    entries.append((n, u32(base + off)))
                if index is None:
                    index = f"({self.R(idx)}) / {size}"
        if not entries:
            index = f"/* ? jump table, braf {self.R(tgt)} */"
            entries = [(None, c) for c in cases]
        self.out.term = ("switch", index, entries)

    def call(self, i, tgt, tail):
        pc = i.pc
        fn = self.fn
        target = None
        tnote = ""
        if tgt.k == "int":
            target = tgt.a[0]
        elif pc in fn.listing.resolved:
            target = fn.listing.resolved[pc]
            tnote = " /* ? target as the recompiler resolved it */"
        is_angle = tgt.k == "load" and tgt.a[1].k == "var" and tgt.a[1].a[0] == "context"
        if is_angle:
            target = CONTEXT_ANGLE
        info = fn.callee(target)
        COVERED.update(tgt.pcs)
        self.barrier(pc, call=True)
        args, unused = [], set()
        if info is not None:
            ints, flts, other, clob, ins = info
            regs = ints + flts
            unused = {r for r in regs if r not in ins}
        else:
            regs = [r for r in INT_ARGS + FLOAT_ARGS if r in self.since_call]
            other, clob = [], CALL_CLOBBER
        for r in regs:
            e = self.rd(r)
            self.note_frame_value(e, pc)
            s = self.R(e)
            if r in unused:
                s += " /* ? not read by the callee */"
            if info is None:
                s += f" /* ? {r} */"
            args.append(s)
        extra = ""
        if other:
            extra = " /* ? callee also reads " + ", ".join(
                (f"{r}={self.R(self.rd(r))}" if r not in ("T", "XMTRX") else r) for r in other) + " */"
        after = fn.live_after(self.b).get(pc, set()) if not tail else set()
        rtype = "uint32_t" if "r0" in after else "float" if "fr0" in after else ""
        if tail:
            rtype = "uint32_t" if "r0" in fn.returns else "float" if "fr0" in fn.returns else ""
        targ = None
        if target is not None and not is_angle:
            n = NAMES.addr(target)
            targ = n if n else f"0x{target:08X}"
        scope = ""
        if self.pushed:
            words = ", ".join(self.R(e) for _, e in self.pushed)
            for p_ in self.push_pcs:
                COVERED.add(p_)
            scope = f"PushedWords pushed{{{words}}}; "
            if self.pushed_used:
                scope = "/* ? the words stay pushed across calls: one PushedWords around all of them */ " + scope
            self.pushed_used = True
        helper = RUNTIME_HELPERS.get(phys(target)) if target is not None else None
        if is_angle:
            text = f"context_angle(context, {', '.join(args[:2]) if args else ''})"
        elif helper:
            hname, order = helper
            if order:
                text = f"{hname}({', '.join(self.R(self.rd(r)) for r in order)})"
            else:
                regs_in = sorted((info[4] if info else set()) - {"pr", "r15", "r14"}, key=reg_order)
                text = f"{hname}(/* ? operands: " + ", ".join(f"{r}={self.R(self.rd(r))}" for r in regs_in) + " */)"
            text += f"  /* runtime helper {func_name(target)}: libc/runtime.h */"
        else:
            fnname = "tail_call_game" if tail else "call_game"
            tmpl = f"<{rtype}>" if rtype else ""
            t = targ if targ else f"/* ? indirect */ {self.R(tgt)}"
            text = f"{fnname}{tmpl}({', '.join([t + tnote] + args)}){extra}"
        if tail:
            self.end_of_block()
            self.out.term = ("tail", f"return {text};" if rtype else f"{text};\n    return;")
            return
        dest = "r0" if "r0" in after else "fr0" if "fr0" in after else None
        # the call clobbers the scratch registers; values still needed in them were assigned by the barrier
        if dest:
            self.state[dest] = E("unk", ("call result", dest), "u")   # the old value is gone
            self.before_write(dest, None, {dest})   # values that still read the old variable
            stmt = f"{dest} = {text};"
        else:
            stmt = f"{text};"
        # words pushed for the call live exactly as long as the call
        self.emit(pc, f"{{ {scope}{stmt} }}" if scope else stmt)
        for r in clob:
            if r == dest:
                continue
            self.state[r] = E("unk", (f"clobbered by the call at {pc:08x}", cvar(r)),
                              "f" if r.startswith("fr") else "u")
        if dest:
            self.state[dest] = V(dest, "f" if dest == "fr0" else "u")
        self.since_call = set()

    def push(self, val, size, pc):
        self.sp -= size
        if pc in self.fn.prologue_pcs:
            return
        if val.k == "unk" and val.a[0].startswith("restored"):
            self.fn.notes.append((pc, "/* ? */ registers pushed again after an epilogue: a second frame the draft "
                                      "does not model (offsets after it are relative to the first one)"))
        if self.sp < self.fn.frame_base:
            self.pushed.append((self.sp, val))
            self.push_pcs.append(pc)
        else:
            self.store(STORE_TYPES[size], E("frame", (self.sp,), "u"), val, pc)

    def pop(self, ctype, ty, dest, size, pc):
        off = self.sp
        self.sp += size
        if self.pushed and self.pushed[-1][0] == off:
            e = self.pushed.pop()[1]
            self.push_pcs.pop()
            if not self.pushed:
                self.pushed_used = False
        elif self.fn.frame_base <= off < 0:
            e = E("unk", (f"restored at {pc:08x}", dest), ty)   # epilogue: a saved register comes back
        else:
            e = self.load(ctype, ty, E("frame", (off,), "u"), pc)
        if dest is not None:
            self.wr(dest, e, pc)

    def sp_add(self, v):
        self.sp += v
        while self.pushed and self.pushed[-1][0] < self.sp:
            self.pushed.pop()
            self.push_pcs.pop()
        if not self.pushed:
            self.pushed_used = False

    def step(self, i):
        mn, f, pc = i.mn, i.f, i.pc
        n, m = f.get("n"), f.get("m")
        Rn, Rm = f"r{n}", f"r{m}"
        FRn, FRm = f"fr{n}", f"fr{m}"
        rd, wr = self.rd, self.wr
        if pc in self.fn.listing.idle or phys(pc) in IDLE_LOOPS:
            self.emit(pc, "/* keep generated: idle loop (RC_IDLE_L) - time passes here */")
        if mn == "fschg":
            self.sz = not self.sz
        elif mn == "frchg":
            self.fr = not self.fr
        elif (self.sz and mn.startswith("fmov")) or (self.fr and (mn.startswith("f") or mn in ("float", "ftrc"))):
            self.emit(pc, f"/* ? {i.asm} runs with " + ("FPSCR.SZ = 1 (a register-pair move)" if self.sz and
                      mn.startswith("fmov") else "the float banks swapped (frchg)") + ": the draft ignores that */")

        def ld(addr, size, dest):
            ctype, ty = LOAD_TYPES[size]
            wr(dest, self.load(ctype, ty, addr, pc), pc)

        def st(addr, val, size):
            self.store(STORE_TYPES[size], addr, val, pc)

        if mn in STORES:
            self.barrier(pc)   # before the operands are read: they may be assigned by it

        # ---- moves and constants
        if mn == "mov":
            wr(Rn, rd(Rm), pc)
        elif mn == "movi":
            wr(Rn, I(d.sext(f["i"], 8), pc), pc)
        elif mn == "movw_pc":
            la = d.pc_literal_addr(pc, mn, f)
            wr(Rn, I(d.sext(IMG.u16(la), 16), pc), pc)
        elif mn == "movl_pc":
            la = d.pc_literal_addr(pc, mn, f)
            wr(Rn, I(IMG.u32(la), pc), pc)
        elif mn == "mova":
            wr("r0", I(d.pc_literal_addr(pc, mn, f), pc), pc)
        # ---- loads
        elif mn in ("movb_l", "movw_l", "movl_l"):
            ld(rd(Rm), mem_size(mn), Rn)
        elif mn in ("movb_p", "movw_p", "movl_p"):
            size = mem_size(mn)
            if m == 15:
                ctype, ty = LOAD_TYPES[size]
                self.pop(ctype, ty, Rn, size, pc)
            else:
                base = rd(Rm)
                ld(base, size, Rn)
                if m != n:
                    wr(Rm, add(base, I(size), pc), pc)
        elif mn == "movl_l4":
            ld(add(rd(Rm), I(4 * f["d"]), pc), 4, Rn)
        elif mn in ("movb_l0d", "movw_l0d"):
            size = mem_size(mn)
            ld(add(rd(Rm), I(size * f["d"]), pc), size, "r0")
        elif mn in ("movb_l0", "movw_l0", "movl_l0"):
            ld(add(rd(Rm), rd("r0"), pc), mem_size(mn), Rn)
        # ---- stores
        elif mn in ("movb_s", "movw_s", "movl_s"):
            st(rd(Rn), rd(Rm), mem_size(mn))
        elif mn in ("movb_m", "movw_m", "movl_m"):
            size = mem_size(mn)
            val = rd(Rm)
            if n == 15:
                self.push(val, size, pc)
            else:
                addr = add(rd(Rn), I(-size), pc)
                st(addr, val, size)
                wr(Rn, addr, pc)
        elif mn == "movl_s4":
            st(add(rd(Rn), I(4 * f["d"]), pc), rd(Rm), 4)
        elif mn in ("movb_s0d", "movw_s0d"):
            size = mem_size(mn)
            st(add(rd(Rn), I(size * f["d"]), pc), rd("r0"), size)
        elif mn in ("movb_s0", "movw_s0", "movl_s0"):
            st(add(rd(Rn), rd("r0"), pc), rd(Rm), mem_size(mn))
        # ---- integer arithmetic
        elif mn == "add" and n == 15:
            x = rd(Rm)
            COVERED.update(x.pcs)
            if x.k == "int":
                self.sp_add(s32(x.a[0]))
            else:
                self.emit(pc, f"/* ? {i.asm}: stack pointer moved by a value the draft does not know */")
        elif mn == "add":
            wr(Rn, add(rd(Rn), rd(Rm), pc), pc)
        elif mn == "addi":
            v = d.sext(f["i"], 8)
            if n == 15:
                self.sp_add(v)
            else:
                wr(Rn, add(rd(Rn), I(v), pc), pc)
        elif mn == "sub":
            wr(Rn, binop("-", rd(Rn), rd(Rm), pc), pc)
        elif mn == "neg":
            x = rd(Rm)
            wr(Rn, I(-s32(x.a[0]), pc) if x.k == "int" else mk("un", ("-", x), x.ty, pc, x), pc)
        elif mn == "not":
            x = rd(Rm)
            wr(Rn, mk("un", ("~", x), "u", pc, x), pc)
        elif mn in ("and", "or", "xor"):
            op = {"and": "&", "or": "|", "xor": "^"}[mn]
            wr(Rn, binop(op, rd(Rn), rd(Rm), pc), pc)
        elif mn in ("andi", "ori", "xori"):
            op = {"andi": "&", "ori": "|", "xori": "^"}[mn]
            wr("r0", binop(op, rd("r0"), I(f["i"]), pc), pc)
        elif mn in ("shll", "shll2", "shll8", "shll16", "shal"):
            k = {"shll": 1, "shal": 1, "shll2": 2, "shll8": 8, "shll16": 16}[mn]
            x = rd(Rn)
            if mn in ("shll", "shal"):
                wr("T", cmp("!=", "e", binop(">>", self.unsigned(x, pc), I(31), pc), I(0), pc), pc)
            wr(Rn, binop("*", I(1 << k), x, pc) if k <= 2 else binop("<<", x, I(k), pc), pc)
        elif mn in ("shlr", "shlr2", "shlr8", "shlr16"):
            k = {"shlr": 1, "shlr2": 2, "shlr8": 8, "shlr16": 16}[mn]
            x = rd(Rn)
            if mn == "shlr":
                wr("T", cmp("!=", "e", binop("&", x, I(1), pc), I(0), pc), pc)
            wr(Rn, binop(">>", self.unsigned(x, pc), I(k), pc), pc)
        elif mn == "shar":
            x = rd(Rn)
            wr("T", cmp("!=", "e", binop("&", x, I(1), pc), I(0), pc), pc)
            wr(Rn, binop(">>", self.signed(x, pc), I(1), pc), pc)
        elif mn in ("shad", "shld"):
            x, s = rd(Rn), rd(Rm)
            if s.k == "int":
                k = s32(s.a[0])
                if k >= 0:
                    r = binop("<<", x, I(k & 31), pc)
                elif mn == "shld":
                    r = binop(">>", self.unsigned(x, pc), I((-k) & 31), pc) if (-k) & 31 else I(0, pc)
                else:
                    r = binop(">>", self.signed(x, pc), I((-k) & 31 or 31), pc)
                r = E(r.k, r.a, r.ty, r.pcs | s.pcs)   # the shift count's constant shows in the result
            else:
                r = mk("fn", ("op_" + mn, (x, s)), "u", pc, x, s) if mn == "shad" else \
                    mk("fn", ("logical_shift", (x, s)), "u", pc, x, s)
            wr(Rn, r, pc)
        elif mn in ("extub", "extuw", "extsb", "extsw"):
            x = rd(Rm)
            size = 1 if mn.endswith("b") else 2
            signed = mn.startswith("exts")
            ctype = ("int8_t" if size == 1 else "int16_t") if signed else ("uint8_t" if size == 1 else "uint16_t")
            if x.k == "load" and LOAD_TYPES[size][0] == x.a[0] and (x.origin is None or self.uses[x.origin] <= 1):
                wr(Rn, mk("load", (ctype, x.a[1]), "i", pc, x), pc)   # 8/16-bit values promote to int
            elif x.k == "load" and x.a[0] == ctype:
                wr(Rn, x, pc)
            elif x.k == "int":
                v = x.a[0] & (0xFF if size == 1 else 0xFFFF)
                wr(Rn, I(d.sext(v, 8 * size) if signed else v, pc), pc)
            else:
                wr(Rn, mk("cast", (ctype, x), "i", pc, x), pc)
        elif mn in ("swapb", "swapw", "xtrct"):
            args = (rd(Rm),) if mn != "xtrct" else (rd(Rm), rd(Rn))
            wr(Rn, mk("fn", ({"swapb": "swap_bytes", "swapw": "swap_halves", "xtrct": "xtrct"}[mn], args), "u",
                      pc, *args), pc)
            self.fn.notes.append((pc, f"{i.asm}: write it out by hand"))
        elif mn in ("addc", "subc", "negc"):
            x, y, t = rd(Rn), rd(Rm), rd("T")
            tv = mk("cast", ("uint32_t", t), "u", None, t)
            if mn == "addc":
                r = binop("+", binop("+", x, y, pc), tv, pc)
            elif mn == "subc":
                r = binop("-", binop("-", x, y, pc), tv, pc)
            else:
                r = binop("-", binop("-", I(0), y, pc), tv, pc)
            wr(Rn, r, pc)
            wr("T", E("unk", (f"carry/borrow of {i.asm}", "t"), "b", frozenset([pc])), pc)
        elif mn in ("rotl", "rotr", "rotcl", "rotcr"):
            x = self.unsigned(rd(Rn), pc)
            left = mn in ("rotl", "rotcl")
            if mn.startswith("rotc"):
                t = rd("T")
                tv = mk("cast", ("uint32_t", t), "u", None, t)
                fill = tv if left else binop("<<", tv, I(31), pc)
            else:
                fill = binop(">>", x, I(31), pc) if left else binop("<<", x, I(31), pc)
            shifted = binop("<<", x, I(1), pc) if left else binop(">>", x, I(1), pc)
            out_bit = cmp("!=", "e", binop(">>", x, I(31), pc) if left else binop("&", x, I(1), pc), I(0), pc)
            wr(Rn, binop("|", shifted, fill, pc), pc)
            wr("T", out_bit, pc)
        elif mn == "dt":
            x = add(rd(Rn), I(-1), pc)
            wr(Rn, x, pc)
            wr("T", cmp("==", "e", x, I(0), pc), pc)
        elif mn == "movt":
            t = rd("T")
            wr(Rn, mk("cast", ("uint32_t", t), "u", pc, t), pc)
        elif mn in ("clrt", "sett"):
            wr("T", mk("raw", ("false" if mn == "clrt" else "true",), "b", pc), pc)
        # ---- compares
        elif mn in ("cmpeq", "cmphs", "cmphi", "cmpge", "cmpgt"):
            op, sign = CMP_SEM[mn]
            wr("T", cmp(op, sign, rd(Rn), rd(Rm), pc), pc)
        elif mn == "cmpeqi":
            wr("T", cmp("==", "e", rd("r0"), I(d.sext(f["i"], 8)), pc), pc)
        elif mn in ("cmppz", "cmppl"):
            wr("T", cmp(">=" if mn == "cmppz" else ">", "s", rd(Rn), I(0), pc), pc)
        elif mn == "tst":
            x, y = rd(Rn), rd(Rm)
            wr("T", cmp("==", "e", x if x is y else binop("&", x, y, pc), I(0), pc), pc)
        elif mn == "tsti":
            wr("T", cmp("==", "e", binop("&", rd("r0"), I(f["i"]), pc), I(0), pc), pc)
        elif mn == "cmpstr":
            x, y = rd(Rn), rd(Rm)
            wr("T", mk("fn", ("any_byte_equal", (x, y)), "b", pc, x, y), pc)
            self.fn.notes.append((pc, "cmp/str: T = some byte of the two words is equal"))
        # ---- multiply
        elif mn == "mull":
            x, y = rd(Rn), rd(Rm)
            wr("macl", binop("*", x, y, pc), pc)
        elif mn in ("mulsw", "muluw"):
            x, y = rd(Rn), rd(Rm)
            wr("macl", mk("fn", ("multiply_s16" if mn == "mulsw" else "multiply_u16", (x, y)), "i", pc, x, y), pc)
        elif mn == "sts_macl":
            wr(Rn, rd("macl"), pc)
        elif mn == "sts_mach":
            wr(Rn, rd("mach"), pc)
        elif mn == "lds_macl":
            wr("macl", rd(Rn), pc)
        elif mn == "lds_mach":
            wr("mach", rd(Rn), pc)
        elif mn == "clrmac":
            wr("macl", I(0, pc), pc)
            wr("mach", I(0, pc), pc)
        # ---- FPU
        elif mn == "fmov":
            wr(FRn, rd(FRm), pc)
        elif mn == "fmov_l":
            wr(FRn, self.load("float", "f", rd(Rm), pc), pc)
        elif mn == "fmov_p":
            if m == 15:
                self.pop("float", "f", FRn, 4, pc)
            else:
                base = rd(Rm)
                wr(FRn, self.load("float", "f", base, pc), pc)
                wr(Rm, add(base, I(4), pc), pc)
        elif mn == "fmov_l0":
            wr(FRn, self.load("float", "f", add(rd(Rm), rd("r0"), pc), pc), pc)
        elif mn == "fmov_s":
            self.store("float", rd(Rn), rd(FRm), pc)
        elif mn == "fmov_m":
            val = rd(FRm)
            if n == 15:
                self.push(val, 4, pc)
            else:
                addr = add(rd(Rn), I(-4), pc)
                self.store("float", addr, val, pc)
                wr(Rn, addr, pc)
        elif mn == "fmov_s0":
            self.store("float", add(rd(Rn), rd("r0"), pc), rd(FRm), pc)
        elif mn in ("fldi0", "fldi1"):
            wr(FRn, mk("flt", (0 if mn == "fldi0" else 0x3F800000,), "f", pc), pc)
        elif mn in ("fadd", "fsub", "fmul", "fdiv"):
            op = {"fadd": "+", "fsub": "-", "fmul": "*", "fdiv": "/"}[mn]
            x, y = rd(FRn), rd(FRm)
            wr(FRn, mk("bin", (op, x, y), "f", pc, x, y), pc)
        elif mn == "fmac":
            a, b, c = rd("fr0"), rd(FRm), rd(FRn)
            prod = mk("bin", ("*", a, b), "f", pc, a, b)
            wr(FRn, mk("bin", ("+", prod, c), "f", pc, prod, c), pc)
        elif mn == "fneg":
            x = rd(FRn)
            wr(FRn, mk("un", ("-", x), "f", pc, x), pc)
        elif mn == "fabs":
            x = rd(FRn)
            wr(FRn, mk("fn", ("std::fabs", (x,)), "f", pc, x), pc)
        elif mn == "fsqrt":
            x = rd(FRn)
            wr(FRn, mk("fn", ("std::sqrt", (x,)), "f", pc, x), pc)
        elif mn == "fsrra":
            x = rd(FRn)
            wr(FRn, mk("fn", ("/* ? fsrra: approximate */ fsrra", (x,)), "f", pc, x), pc)
            self.fn.notes.append((pc, "fsrra (approximate 1/sqrt): check how the port computes it"))
        elif mn in ("fcmpeq", "fcmpgt"):
            op, sign = CMP_SEM[mn]
            wr("T", cmp(op, sign, rd(FRn), rd(FRm), pc), pc)
        elif mn == "flds":
            x = rd(FRn)
            wr("fpul", x if x.k == "fn" and x.a[0] == "std::bit_cast<float>" and False else
               mk("fn", ("std::bit_cast<uint32_t>", (x,)), "u", pc, x), pc)
        elif mn == "fsts":
            x = rd("fpul")
            if x.k == "fn" and x.a[0] == "std::bit_cast<uint32_t>":
                wr(FRn, x.a[1][0], pc)
            elif x.k == "int":
                wr(FRn, mk("flt", (x.a[0],), "f", pc, x), pc)
            else:
                wr(FRn, mk("fn", ("std::bit_cast<float>", (x,)), "f", pc, x), pc)
        elif mn == "float":
            x = rd("fpul")
            wr(FRn, mk("cast", ("float", self.signed(x, pc)), "f", pc, x), pc)
        elif mn == "ftrc":
            x = rd(FRn)
            wr("fpul", mk("fn", ("op_ftrc", (x,)), "i", pc, x), pc)
        elif mn == "lds_fpul":
            wr("fpul", rd(Rn), pc)
        elif mn == "sts_fpul":
            wr(Rn, rd("fpul"), pc)
        elif mn == "fsca":
            x = rd("fpul")
            name = f"sc_{pc:08x}"
            self.emit(pc, f"const math::SineCosine {name} = math::fsca_sin_cos({self.R(x)});")
            wr(f"fr{2 * n}", V(name + ".sin", "f"), pc)
            wr(f"fr{2 * n + 1}", V(name + ".cos", "f"), pc)
        elif mn == "fipr":
            a = [rd(f"fr{4 * m + k}") for k in range(4)]
            b = [rd(f"fr{4 * n + k}") for k in range(4)]
            if m == n == 1 and a[2].k == a[3].k == "flt" and a[2].a[0] == a[3].a[0] == 0:
                r = mk("fn", ("planar_length_squared", (a[0], a[1])), "f", pc, *a)
                self.fn.notes.append((pc, "fipr fv4,fv4 with fr6 = fr7 = 0: planar_length_squared leaves "
                                          "fr4..fr7 as the original does"))
            else:
                va = mk("fn", ("Vec4", tuple(a)), "f", pc, *a)
                vb = mk("fn", ("Vec4", tuple(b)), "f", pc, *b)
                r = mk("fn", ("dot", (va, vb)), "f", pc, va, vb)
                self.fn.notes.append((pc, "fipr: gfx/vector_unit.h dot(); check the fr registers it leaves"))
            wr(f"fr{4 * n + 3}", r, pc)
        elif mn in ("ftrv", "frchg", "fschg", "lds_fpscr", "ldsl_fpscr", "sts_fpscr", "stsl_fpscr", "fcnvsd",
                    "fcnvds"):
            self.emit(pc, f"/* ? {i.asm}: FPU mode / vector unit - keep generated or use gfx/vector_unit.h */")
            self.fn.notes.append((pc, f"{i.asm}: the draft assumes FPSCR.SZ = PR = FR = 0 throughout"))
            for r in rl.rw(i.asm)[2]:
                if r != "r15":
                    self.state[r] = E("unk", (f"after {i.asm}", cvar(r)), "f" if r.startswith(("fr", "xf")) else "u")
        # ---- pr / system registers / stack
        elif mn in ("stsl_pr", "stsl_macl", "stsl_mach", "stsl_fpul") and n == 15:
            self.push(rd(mn.split("_")[1]) if mn != "stsl_pr" else V("pr"), 4, pc)
        elif mn in ("ldsl_pr", "ldsl_macl", "ldsl_mach", "ldsl_fpul") and n == 15:
            reg = mn.split("_")[1]
            self.pop("uint32_t", "u", None if reg == "pr" else reg, 4, pc)
        elif mn in ("nop",):
            pass
        elif mn in ("bt", "bf"):
            self.cond_branch(i)
        elif mn in ("bts", "bfs", "bra", "bsr", "jsr", "jmp", "braf", "bsrf", "rts", "rte"):
            # a delayed branch without its slot in the listing (the slot is another block's leader)
            self.delayed_without_slot(i)
        else:
            ins = ", ".join(f"{r} = {self.R(rd(r))}" for r in sorted(rl.rw(i.asm)[1] - {"r15", "pr"}, key=reg_order))
            self.emit(pc, f"/* ? {i.asm}: no translation - keep generated or write by hand"
                          + (f" (inputs: {ins})" if ins else "") + " */")
            self.fn.notes.append((pc, f"untranslated instruction {i.asm}"))
            for r in rl.rw(i.asm)[2]:
                if r != "r15":
                    self.state[r] = E("unk", (f"after {i.asm}", cvar(r)), "u")

    def delayed_without_slot(self, i):
        self.fn.notes.append((i.pc, f"{i.asm}: delay slot not in this block"))
        if i.mn in ("bts", "bfs"):
            self.cond_branch(i)
        elif i.mn == "bra":
            self.end_of_block()
            self.out.term = ("goto", d.branch_target(i.pc, i.mn, i.f))
        elif i.mn in ("rts", "rte"):
            self.ret(i)
        elif i.mn in ("jsr", "jmp", "bsrf", "bsr"):
            tgt = self.rd(f"r{i.f['n']}") if i.mn != "bsr" else I(d.branch_target(i.pc, i.mn, i.f))
            self.call(i, tgt, tail=(i.mn == "jmp"))
        else:
            self.switch(i, self.rd(f"r{i.f['n']}"))

    def unsigned(self, x, pc):
        if x.ty == "u" or (x.k == "int" and s32(x.a[0]) >= 0):
            return x
        return mk("cast", ("uint32_t", x), "u", None, x)

    def signed(self, x, pc):
        if x.ty == "i":
            return x
        return mk("cast", ("int32_t", x), "i", None, x)


def reg_order(r):
    m = re.match(r"([a-zA-Z]+)(\d*)", r)
    return (m.group(1), int(m.group(2) or 0))


# ----------------------------------------------------------------------------------------------- rendering a block
def render_block(fn, b):
    """Two passes: count uses, then assign values used more than once (or holding loads/large trees)."""
    r1 = BlockRenderer(fn, b)
    r1.run()
    mat = {o for o, n in r1.uses.items() if n > 1}
    trees = {}
    r0 = BlockRenderer(fn, b, trees=trees)
    r0.run()
    keep = set()
    for o in mat:
        t = trees.get(o)
        if t is not None and not t.atomic() and (t.has(("load", "fn")) or t.size() > 3 or t.ty == "f"):
            keep.add(o)
    out = BlockRenderer(fn, b, mat=keep).run()
    return out


# ----------------------------------------------------------------------------------------------- structuring
class Structurer:
    """Lays the blocks out in address order, recovering loops and if/else regions; the rest become gotos."""

    def __init__(self, fn, outs, show_asm):
        self.fn, self.outs, self.show_asm = fn, outs, show_asm
        self.blocks = fn.blocks
        self.idx = {b.start: b.index for b in self.blocks}
        self.emitted, self.gotos, self.open_loops, self.incr_blocks = set(), set(), set(), set()
        self.succ = [[self.idx[x] for x in b.succ] for b in self.blocks]
        self.preds = [sorted(self.idx[p] for p in b.preds) for b in self.blocks]
        self.absorbed = set()
        self.merge_conditions()
        self.dominators()
        self.find_loops()
        self.returns = {b.index: outs[b.start].term[1] for b in self.blocks
                        if outs[b.start].term[0] == "ret" and not outs[b.start].stmts}

    def merge_conditions(self):
        """`if (a) goto L; if (b) goto L;` with nothing in between is one test: a || b (and the other shapes of
        && / ||). The second block is absorbed into the first."""
        changed = True
        while changed:
            changed = False
            for a in self.blocks:
                ta = self.outs[a.start].term
                if a.index in self.absorbed or ta[0] != "cond":
                    continue
                fb = self.idx.get(ta[3])
                if fb is None or fb in self.absorbed or fb == a.index or self.preds[fb] != [a.index]:
                    continue
                b = self.blocks[fb]
                bo = self.outs[b.start]
                if not bo.stmts and bo.term[0] == "goto" and bo.term[1] in self.idx and fb == a.index + 1:
                    # falls into a jump block: branch the other way to the jump's target instead
                    new = ("cond", neg(ta[1]), bo.term[1], ta[2])
                elif bo.stmts or bo.term[0] != "cond":
                    continue
                elif bo.term[2] == ta[2]:      # a -> L, b -> L: (a || b) -> L
                    new = ("cond", E("or", (ta[1], bo.term[1]), "b", pcs_of(ta[1], bo.term[1])), ta[2], bo.term[3])
                elif bo.term[3] == ta[2]:      # a -> L, !b -> L: (!a && b) -> b's target
                    new = ("cond", E("and", (neg(ta[1]), bo.term[1]), "b", pcs_of(ta[1], bo.term[1])), bo.term[2],
                           ta[2])
                else:
                    continue
                self.outs[a.start].term = new
                self.absorbed.add(fb)
                self.emitted.add(fb)
                self.succ[a.index] = [self.idx[t] for t in (new[2], new[3]) if t in self.idx]
                for t in self.succ[fb]:
                    self.preds[t] = sorted((set(self.preds[t]) - {fb}) | {a.index})
                self.succ[fb] = []
                self.preds[fb] = []
                changed = True

    def dominators(self):
        n = len(self.blocks)
        preds = self.preds
        entry = self.fn.entry.index
        dom = [set(range(n)) for _ in range(n)]
        dom[entry] = {entry}
        changed = True
        while changed:
            changed = False
            for i in range(n):
                if i == entry:
                    continue
                ps = [dom[p] for p in preds[i]]
                new = (set.intersection(*ps) if ps else set()) | {i}
                if new != dom[i]:
                    dom[i] = new
                    changed = True
        self.dom, self.preds = dom, preds

    def find_loops(self):
        self.loops = {}
        for b in self.blocks:
            u = b.index
            for h in self.succ[u]:
                if h in self.dom[u]:
                    body = {h, u}
                    work = [u]
                    while work:
                        x = work.pop()
                        for p in self.preds[x]:
                            if p not in body:
                                body.add(p)
                                work.append(p)
                    self.loops.setdefault(h, set()).update(body)

    def contiguous(self, body):
        return body | self.absorbed >= set(range(min(body), max(body) + 1))

    # ---- emission helpers
    def label(self, i):
        return f"L_{self.blocks[i].start:08x}"

    def jump(self, target_start, ctx, follow):
        """Text for control reaching `target_start` (None: falls through naturally)."""
        if target_start is None:   # a branch consumed by the enclosing construct
            return None
        if target_start not in self.idx:
            return f"goto L_{target_start:08x};  /* ? outside the function */"
        t = self.idx[target_start]
        if t == follow:
            return None
        if t in self.returns:
            return self.returns[t]
        if ctx.get("brk") == t:
            return "break;"
        if ctx.get("cont") == t:
            return "continue;"
        self.gotos.add(t)
        return f"goto {self.label(t)};"

    def stmt_lines(self, i, depth):
        out = []
        b = self.blocks[i]
        bo = self.outs[b.start]
        out.append((depth, f"@@LABEL {i}"))
        for pc, text in bo.stmts:
            out.append((depth, self.with_comment(text, pc)))
        return out

    def with_comment(self, text, pc):
        if pc is None:
            return text
        asm = self.fn.ins[pc].asm if pc in self.fn.ins else ""
        c = f"// {pc:08x} {asm}" if self.show_asm else f"// {pc:08x}"
        return text + "  " + c if "\n" not in text else text

    def emit_range(self, lo, hi, ctx, follow, depth):
        """Blocks lo..hi-1; `follow` is the block that runs after the range."""
        out = []
        i = lo
        while i < hi:
            if i in self.emitted:
                i += 1
                continue
            loop = self.loops.get(i)
            if loop and i not in self.open_loops and min(loop) == i and max(loop) < hi and self.contiguous(loop):
                self.open_loops.add(i)
                lines, i = self.emit_loop_top(i, loop, ctx, depth)
                out += lines
                continue
            lines, i = self.emit_block(i, hi, ctx, follow, depth)
            out += lines
        return out

    def emit_block(self, i, hi, ctx, follow, depth):
        self.emitted.add(i)
        b = self.blocks[i]
        bo = self.outs[b.start]
        out = self.stmt_lines(i, depth)
        n1 = self.next_index(i)   # the next block laid out (absorbed blocks have no place)
        nxt = n1 if n1 < hi else follow
        term = bo.term
        kind = term[0]
        tpc = b.term.pc if b.term else None
        if kind in ("fall", "end"):
            if kind == "end":
                out.append((depth, "/* ? falls off the end of the listing */"))
            else:
                j = self.jump(term[1], ctx, nxt)
                if j:
                    out.append((depth, j))
            return out, i + 1
        if kind == "goto":
            t = self.idx.get(term[1])
            loop = self.loops.get(t) if t is not None else None
            if loop and t > n1 and min(loop) == n1 and self.contiguous(loop) and max(loop) < hi:
                lines, nx = self.emit_loop_rotated(n1, t, loop, ctx, depth, tpc)
                if lines is not None:
                    return out + lines, nx
            j = self.jump(term[1], ctx, nxt)
            if j:
                out.append((depth, self.with_comment(j, tpc)))
            return out, i + 1
        if kind in ("ret", "tail"):
            for k, line in enumerate(term[1].split("\n")):
                out.append((depth, self.with_comment(line.strip(), tpc) if k == 0 else line.strip()))
            return out, i + 1
        if kind == "switch":
            _, index, entries = term
            out.append((depth, self.with_comment(f"switch ({index}) {{", tpc)))
            for n, tgt in entries:
                j = self.jump(tgt, ctx, None) or "break;"
                out.append((depth, f"case {n if n is not None else '/* ? */'}: {j}"))
            out.append((depth, "}"))
            return out, i + 1
        # conditional
        _, cond, taken, fall = term
        t = self.idx.get(taken)
        f = self.idx.get(fall)
        # if (cond) return/break/continue; - the taken side leaves
        ex = self.exit_of(taken, ctx)
        if ex and (f == n1 or f == nxt):
            out.append((depth, self.with_comment(f"if ({self.r(cond)}) {ex}", tpc)))
            return out, i + 1
        # if (!cond) return/break/continue; - the fall-through block only leaves
        if f == n1 and f < hi and f not in self.emitted and self.preds[f] == [i] and \
                not self.outs[self.blocks[f].start].stmts:
            ex = self.exit_of(fall, ctx)
            fb = self.outs[self.blocks[f].start]
            if not ex and fb.term[0] == "goto":   # a jump block: `if (...) goto L;`
                ex = self.jump(fb.term[1], ctx, None)
            if ex:
                self.emitted.add(f)
                out.append((depth, f"@@LABEL {f}"))
                out.append((depth, self.with_comment(f"if ({self.r(neg(cond))}) {ex}", tpc)))
                f1 = self.next_index(f)
                j = self.jump(taken, ctx, f1 if f1 < hi else follow)
                if j:
                    out.append((depth, j))
                return out, f1
        if t is not None and (t == n1 or t == nxt) and f != t:   # taken branch skips nothing
            j = self.jump(fall, ctx, None)
            out.append((depth, self.with_comment(f"if ({self.r(neg(cond))}) {j}", tpc)))
            return out, i + 1
        if t is not None and f == n1 and t > f and t <= hi and self.single_entry(f, t, i):
            last = self.blocks[t - 1]
            lterm = self.outs[last.start].term
            jt = self.idx.get(lterm[1]) if lterm[0] == "goto" else None
            leaves = lterm[0] == "goto" and self.exit_of(lterm[1], ctx)
            if jt is not None and not leaves and jt > t and jt <= hi and t - 1 > i and t - 1 not in self.absorbed and \
                    self.single_entry(t, jt, i, allow={t - 1}):
                then = self.emit_range_noterm(f, t, ctx, jt, depth + 1, t - 1)
                els = self.emit_range(t, jt, ctx, jt if jt < hi else follow, depth + 1)
                if all(x[1].startswith("@@LABEL") for x in then):   # nothing on the fall-through side
                    out.append((depth, self.with_comment(f"if ({self.r(cond)}) {{", tpc)))
                    out += els
                    out.append((depth, "}"))
                    out += [(depth, x[1]) for x in then]
                    return out, jt
                out.append((depth, self.with_comment(f"if ({self.r(neg(cond))}) {{", tpc)))
                out += then
                out.append((depth, "} else {"))
                out += els
                out.append((depth, "}"))
                return out, jt
            body = self.emit_range(f, t, ctx, t if t < hi else follow, depth + 1)
            out.append((depth, self.with_comment(f"if ({self.r(neg(cond))}) {{", tpc)))
            out += body
            out.append((depth, "}"))
            return out, t
        j = self.jump(taken, ctx, None)
        out.append((depth, self.with_comment(f"if ({self.r(cond)}) {j}", tpc)))
        if f is not None and f != nxt:
            jf = self.jump(fall, ctx, nxt)
            if jf:
                out.append((depth, jf))
        return out, i + 1

    def next_index(self, i):
        j = i + 1
        while j in self.absorbed:
            j += 1
        return j

    def exit_of(self, start, ctx):
        """`return ...;`, `break;` or `continue;` when reaching block `start` leaves the current construct."""
        for _ in range(3):
            t = self.idx.get(start)
            if t is None:
                return None
            if t in self.returns:
                return self.returns[t]
            if t == ctx.get("brk"):
                return "break;"
            if t == ctx.get("cont"):
                return "continue;"
            bo = self.outs[self.blocks[t].start]
            if bo.stmts or bo.term[0] != "goto":
                return None
            start = bo.term[1]
        return None

    def emit_range_noterm(self, lo, hi, ctx, follow, depth, last):
        """Like emit_range, but the final block's `goto` (to the end of an if/else) is dropped."""
        saved = self.outs[self.blocks[last].start].term
        self.outs[self.blocks[last].start].term = ("fall", self.blocks[follow].start
                                                   if follow < len(self.blocks) else None)
        try:
            return self.emit_range(lo, hi, ctx, follow, depth)
        finally:
            self.outs[self.blocks[last].start].term = saved

    def single_entry(self, lo, hi, head, allow=()):
        for j in range(lo, hi):
            if j in self.absorbed:
                continue
            if j in self.emitted:
                return False
            for p in self.preds[j]:
                if not (lo <= p < hi or p == head or p in allow):
                    return False
            loop = self.loops.get(j)
            if loop and max(loop) >= hi:
                return False
        return True

    def emit_loop_top(self, h, body, ctx, depth):
        """Loop whose header is its first block: do { } while (cond) when the last block tests, else for (;;)."""
        hi = max(body)
        last = self.blocks[hi]
        term = self.outs[last.start].term
        exit_ = self.next_index(hi)
        inner = {"brk": exit_, "cont": None}
        out = []
        if term[0] == "cond" and self.idx.get(term[2]) == h:
            cond = term[1]
            saved = term
            self.outs[last.start].term = ("fall", None)
            inner["cont"] = hi if not self.outs[last.start].stmts and hi != h else None
            try:
                lines = self.emit_range(h, hi + 1, inner, None, depth + 1)
            finally:
                self.outs[last.start].term = saved
            out.append((depth, "do {"))
            out += lines
            out.append((depth, self.with_comment(f"}} while ({self.r(cond)});", last.term.pc)))
            if self.idx.get(term[3]) != exit_:
                j = self.jump(term[3], ctx, exit_)
                if j:
                    out.append((depth, j))
            return out, hi + 1
        inner["cont"] = h
        lines = self.emit_range(h, hi + 1, inner, h, depth + 1)
        out.append((depth, "for (;;) {"))
        out += lines
        out.append((depth, "}"))
        return out, hi + 1

    def emit_loop_rotated(self, lo, h, body, ctx, depth, entry_pc):
        """Loop entered at its test: `bra test` jumps over the body to the header h, whose conditional branch
        leaves the loop on one side. Printed as while (cond) / for (;; incr) / for (;;) { test; if () break; }."""
        hi = max(body)
        hb = self.blocks[h]
        term = self.outs[hb.start].term
        if term[0] != "cond":
            return None, None
        t, f = self.idx.get(term[2]), self.idx.get(term[3])
        if t in body and f not in body:
            stay, cond_stay, exit_ = t, term[1], f
        elif f in body and t not in body:
            stay, cond_stay, exit_ = f, neg(term[1]), t
        else:
            return None, None
        after = self.next_index(h) if h < hi else lo   # the block printed right after the test
        inner = {"brk": self.next_index(hi), "cont": h}
        exit_jump = self.jump(self.blocks[exit_].start, inner, None) if exit_ is not None else "break;"
        if exit_ == self.next_index(hi):
            exit_jump = "break;"   # leaving the loop reaches the block printed after it
        elif exit_jump == "break;":
            exit_jump = None
        # the block just before the test, when the body jumps to it, is the increment of a for loop
        incr = None
        if h - 1 > lo and h - 1 not in self.absorbed:
            last = self.blocks[h - 1]
            lo_ = self.outs[last.start]
            counter = all(re.match(r"^(\w+) = \1 [-+] \d+;$", text) for _, text in lo_.stmts)
            inner_loops = [other for hh, other in self.loops.items() if hh != h and other < body]

            def entry_ok(p):
                # the fall-through, a jump at this loop's level (a `continue`), or the exit of a loop nested
                # in it that ends right before the increment (its `break` falls into the increment)
                if p not in body:
                    return False
                around = [lp for lp in inner_loops if p in lp]
                return not around or any(self.next_index(max(lp)) == h - 1 for lp in around)
            entries_ok = all(entry_ok(p) for p in self.preds[h - 1])
            if lo_.stmts and lo_.term[0] == "fall" and (len(self.preds[h - 1]) > 1 or counter) and \
                    entries_ok and len(lo_.stmts) <= 3 and \
                    all(text.endswith(";") and "/*" not in text and "\n" not in text for _, text in lo_.stmts):
                incr = h - 1
        self.emitted.add(h)
        head = self.stmt_lines(h, depth + 1)
        out = []
        if incr is not None:
            self.emitted.add(incr)
            inner["cont"] = incr
        if self.next_index(h) <= hi:
            tail_lines = self.emit_range(h + 1, hi + 1, inner, lo, depth + 1)
            end = incr if incr is not None else h
            body_lines = tail_lines + self.emit_range(lo, end, inner, end, depth + 1)
        else:
            body_lines = self.emit_range(lo, incr if incr is not None else h, inner, incr if incr is not None
                                         else h, depth + 1)
        if stay != after:
            body_lines.insert(0, (depth + 1, self.jump(self.blocks[stay].start, inner, None) or ""))
        pc = hb.term.pc
        inc = ", ".join(text[:-1] for _, text in self.outs[self.blocks[incr].start].stmts) if incr is not None \
            else ""
        for p2, _ in (self.outs[self.blocks[incr].start].stmts if incr is not None else []):
            COVERED.add(p2)
        if incr is not None:
            out.append((depth, f"@@LABEL {incr}"))
        if len(head) == 1 and exit_jump in ("break;", None) and exit_ == self.next_index(hi):
            out.append((depth, f"@@LABEL {h}"))
            if incr is not None:
                out.append((depth, self.with_comment(f"for (; {self.r(cond_stay)}; {inc}) {{", pc)))
            else:
                out.append((depth, self.with_comment(f"while ({self.r(cond_stay)}) {{", pc)))
            out += body_lines
            out.append((depth, "}"))
        else:
            # `continue` runs the increment and then the test, as in the original
            out.append((depth, f"for (;; {inc}) {{" if incr is not None else "for (;;) {"))
            out += head
            ex = exit_jump or self.jump(self.blocks[exit_].start, ctx, None)
            out.append((depth + 1, self.with_comment(f"if ({self.r(neg(cond_stay))}) {ex}", pc)))
            out += body_lines
            out.append((depth, "}"))
        if incr is not None:
            self.incr_blocks.add(incr)
        return out, hi + 1

    CHAIN = re.compile(r"^if \((\w+) == (-?\w+)\) ((?:goto L_\w+|return|break|continue);)(?:  // (\S+).*)?$")

    def fold_compare_chains(self, lines):
        """Runs of `if (x == N) goto L;` (the compiler's switch) become one switch statement."""
        out, k = [], 0
        while k < len(lines):
            run, j, var = [], k, None
            while j < len(lines):
                depth, text = lines[j]
                if text.startswith("@@LABEL "):
                    if int(text.split()[1]) in self.gotos:
                        break
                    j += 1
                    continue
                m = self.CHAIN.match(text)
                if not m or (var is not None and (m.group(1) != var or depth != run[0][0])) or \
                        any(r[2] == m.group(2) for r in run):
                    break
                var = m.group(1)
                run.append((depth, m.group(1), m.group(2), m.group(3), m.group(4)))
                j += 1
            if len(run) < 3:
                out.append(lines[k])
                k += 1
                continue
            depth = run[0][0]
            groups = {}
            for _, _, value, action, _ in run:
                groups.setdefault(action, []).append(value)
            out.append((depth, f"switch ({var}) {{  // compare chain {run[0][4]}..{run[-1][4]}"))
            for action, values in groups.items():
                for c in range(0, len(values), 8):
                    cases = " ".join(f"case {v}:" for v in values[c:c + 8])
                    out.append((depth, cases + (f" {action}" if c + 8 >= len(values) else "")))
            out.append((depth, "}"))
            # keep the label markers the run passed over (none of them is a goto target)
            k = j
        return out

    def run(self):
        self.r = Render(self.fn.frame_base)
        lines = self.emit_range(0, len(self.blocks), {}, None, 1)
        entry = self.fn.entry.index
        if entry != 0:   # the entry is not the lowest block: start there, as the generated code does
            self.gotos.add(entry)
            lines.insert(0, (1, f"goto {self.label(entry)};  // the entry is below shared code"))
        missing = [b for b in self.blocks if b.index not in self.emitted]   # absorbed ones count as emitted
        for b in missing:   # only reachable through gotos from blocks laid out before them
            lines += self.emit_range(b.index, b.index + 1, {}, None, 1)
            self.gotos.add(b.index)
        lines = self.fold_compare_chains(lines)
        for k in self.incr_blocks & self.gotos:   # should not happen: the for header hides the increment
            lines.append((1, f"/* ? a goto targets {self.label(k)}, the increment of a for loop: write it out */"))
        out = []
        for depth, text in lines:
            if text.startswith("@@LABEL "):
                k = int(text.split()[1])
                if k in self.gotos:
                    out.append((max(depth - 1, 0), self.label(k) + ":"))
                continue
            out.append((depth, text))
        # a trailing `return;` of a void function says nothing
        while out and out[-1][1].startswith("return;") and out[-1][0] == 1:
            out.pop()
        return out, [b for b in self.blocks if b.index not in self.emitted]


# ----------------------------------------------------------------------------------------------- self-check
def self_check(fn):
    """Compare loads, stores and compares as decoded here with the generated C of the same instruction."""
    bad, n = [], 0
    for pc, i in fn.ins.items():
        gen = fn.listing.gen.get(pc, "")
        if i.slot:
            continue
        mn, f = i.mn, i.f
        exp = None
        if mn in ("cmpeq", "cmphs", "cmphi", "cmpge", "cmpgt"):
            op, sign = CMP_SEM[mn]
            a, b = f"r{f['n']}", f"r{f['m']}"
            if sign == "s":
                exp = f"c->t = (int32_t){a} {op} (int32_t){b};"
            elif sign == "e":
                exp = f"c->t = {a} == {b};"
            else:
                exp = f"c->t = {a} {op} {b};"
        elif mn in ("fcmpeq", "fcmpgt"):
            op, _ = CMP_SEM[mn]
            exp = f"c->t = c->fr.f[{f['n']}] {op} c->fr.f[{f['m']}];"
        elif mn in ("movb_l", "movw_l", "movl_l", "movb_l0", "movw_l0", "movl_l0", "movl_l4", "movb_l0d",
                    "movw_l0d", "movb_p", "movw_p", "movl_p", "movw_pc"):
            exp = {1: "SX8(R8(", 2: "SX16(R16(", 4: "R32("}[mem_size(mn) if mn != "movw_pc" else 2]
        elif mn in ("movb_s", "movw_s", "movl_s", "movb_s0", "movw_s0", "movl_s0", "movl_s4", "movb_s0d",
                    "movw_s0d", "movb_m", "movw_m", "movl_m"):
            exp = {1: "W8(", 2: "W16(", 4: "W32("}[mem_size(mn)]
        if exp is None:
            continue
        n += 1
        if exp not in gen:
            bad.append((pc, i.asm, exp, gen[:120]))
    return n, bad


# ----------------------------------------------------------------------------------------------- report
def header_lines(fn, addr):
    lst = fn.listing
    name, desc = FUNCS.get(addr, (f"sub_{addr:08x}", ""))
    out = [f"// ==== {name} @ {addr:08X} - DRAFT from tools/rewrite_draft.py: unverified, check every line ===="]
    if desc:
        out.append(f"// {desc}")
    out.append(f"// generated: {lst.path}   instructions: {len(fn.ins)}   blocks: {len(fn.blocks)}")
    fp, cc = read_stats(addr)
    if fp is not None:
        mask = 0
        for m in fp.split("|")[0].split():
            try:
                mask |= int(m, 16)
            except ValueError:
                pass
        names = {1: "PR=0 SZ=0", 2: "PR=1", 4: "SZ=1", 8: "PR=1 SZ=1"}
        legend = ", ".join(n for bit, n in names.items() if mask & bit) or "?"
        out.append(f"// FPU entry modes (fpaudit, entry | changed): {fp}   -> entered with {legend}"
                   + ("   /* ? entered with SZ=1 or PR=1: the generated fsz branches are real */" if mask & 14
                      else ""))
    else:
        out.append("// FPU entry mode: not in work/out/fpaudit_all.txt (never ran in the audit)")
    out.append(f"// seed-77 calls: {cc if cc is not None else '0 (not in work/out/cc/exact77.txt)'}")
    if fn.callers:
        by = defaultdict(list)
        for f_, pc, asm in fn.callers:
            by[f_].append(f"{pc:08x} {asm.split()[0]}")
        out.append(f"// callers ({len(fn.callers)} sites):")
        for f_ in sorted(by):
            out.append(f"//   {f_:08X} {func_name(f_):40s} {', '.join(by[f_][:6])}")
    else:
        out.append("// callers: none found in gen/recomp (dispatch table, task or callback?)")
    if fn.taken:
        out.append("// address loaded from a pool by: " + ", ".join(f"{a:08X} {func_name(a)}" for a in fn.taken[:8]))
    ev = fn.ret_evidence
    ret = " and ".join(sorted(fn.returns)) or "nothing"
    out.append(f"// result: {ret}   (callers reading r0 after the call: {ev['r0'][0]}/{ev['r0'][1]}, "
               f"fr0: {ev['fr0'][0]}/{ev['fr0'][1]} - a guess)")
    try:
        ins, notes, _ = rl.analyse(addr)
    except Exception as ex:
        ins, notes = {}, [f"reg_liveness failed: {ex}"]
    xf = sorted((r for r in ins if r.startswith("xf")), key=reg_order)
    regs = [r for r in sorted(ins, key=reg_order) if not r.startswith("xf")]
    out.append("// entry inputs (tools/reg_liveness.py): " + (", ".join(regs + (["XMTRX"] if xf else [])) or "none"))
    for r in regs:
        out.append(f"//   {r:5s} {ins[r]}")
    if xf:
        out.append(f"//   XMTRX ({xf[0]}..{xf[-1]}) {ins[xf[0]]}")
    helpers = {func_name(a) for a in RUNTIME_HELPERS} | {func_name(a) for a in rl.HELPERS}
    shown = [n for n in notes if not any(f"IMPL callee {h} " in n for h in helpers)]
    for n in shown[:12]:
        out.append(f"//   note {n}")
    if len(shown) > 12:
        out.append(f"//   ... {len(shown) - 12} more notes: python3 tools/reg_liveness.py {addr:08x}")
    # callees
    callees = {}
    for i in fn.ins.values():
        if i.mn in CALLS or i.mn == "jmp":
            t = fn.call_target(i)
            callees.setdefault(t, []).append(i.pc)
    if callees:
        out.append("// callees:")
        for t in sorted(callees, key=lambda x: (x is None, x or 0)):
            sites = ", ".join(f"{p:08x}" for p in callees[t][:6])
            if t is None:
                out.append(f"//   ?         (indirect)                               at {sites}")
                continue
            info = fn.callee(t)
            regs = " ".join(info[0] + info[1]) if info else "?"
            extra = (" + reads " + " ".join(info[2])) if info and info[2] else ""
            out.append(f"//   {t:08X}  {func_name(t):40s} args: {regs or '-'}{extra}   at {sites}")
    return out


def frame_lines(fn, outs):
    out = ["// ---- stack frame"]
    if not fn.prologue:
        out.append("//   no prologue pushes (leaf frame)")
    pos = fn.frame_size
    parts = []
    for pc, what, size in fn.prologue:
        pos -= size
        parts.append(f"{what}@frame[{pos}]" if what != "locals" else f"{size} bytes of locals at frame[0]")
    if fn.prologue:
        saved = [w for _, w, _ in fn.prologue if w not in ("locals",)]
        out.append(f"//   prologue: {', '.join(parts)}")
        out.append(f"//   -> GuestFrame frame({fn.frame_size});   // {len(saved)} saved words + "
                   f"{fn.frame_size - 4 * len(saved)} bytes of locals; frame[k] = r15 after the prologue + k")
    if any(w == "macl" for _, w, _ in fn.prologue):
        out.append("//   the prologue saves MACL: a rewrite keeps it with `const SavedMacl savedMacl;` (abi.h)")
    acc = defaultdict(list)
    for b in fn.blocks:
        for off, kind, ctype, pc in outs[b.start].frame_acc:
            acc[off].append((kind, ctype, pc))
    if acc:
        out.append("//   frame offsets used by the body (W write, R read, & address passed or kept):")
        for off in sorted(acc):
            items = acc[off]
            kinds = "".join(sorted({k for k, _, _ in items}))
            types = "/".join(sorted({t for _, t, _ in items if t}))
            where = ", ".join(f"{k}{pc:08x}" for k, _, pc in items[:6])
            label = f"frame[{off}]" if off < fn.frame_size else f"frame[{off}] = stack argument {(off - fn.frame_size) // 4}"
            out.append(f"//     {label:22s} {kinds:3s} {types:22s} {where}")
    return out


def constant_lines():
    out = []
    if NAMES.used:
        out.append("// ---- named addresses used below")
        for n, (v, name, desc, kind) in sorted(NAMES.used.items(), key=lambda x: x[1][0]):
            out.append(f"constexpr uint32_t {n} = 0x{v:08X};  // {name}: {desc[:90]}")
    if FLOATS_USED:
        out.append("// ---- float constants (decimal, exact literal, bits)")
        for bits, (short, hexf) in sorted(FLOATS_USED.items(), key=lambda x: struct.unpack(
                "<f", struct.pack("<I", x[0]))[0]):
            out.append(f"//   {short:>14s}  {hexf:24s} 0x{bits:08X}")
    return out


def coverage_lines(fn):
    """Instructions whose effect shows nowhere in the draft: results nothing reads, or values folded into
    expressions that were never printed. Bookkeeping (prologue, epilogue, branches, nops) is left out."""
    dead, lost = [], []
    for b in fn.blocks:
        la = fn.live_after(b)
        for i in b.exec_order(fn.ins):
            mn, f = i.mn, i.f
            if i.pc in COVERED or i.pc in fn.prologue_pcs or mn in TERMINATORS or mn in CALLS or mn == "nop":
                continue
            if (mn in ("movl_p", "fmov_p") and f.get("m") == 15) or (mn.startswith("ldsl") and f.get("n") == 15) \
                    or (mn in ("addi", "add") and f.get("n") == 15) or (mn in STORES and f.get("n") == 15):
                continue
            writes = fn.rw_cache[i.pc][1] - {"r15"}
            is_dead = bool(writes) and not (writes & la.get(i.pc, set())) and mn not in STORES
            if mn in ("mov", "fmov", "lds_fpul", "sts_fpul", "lds_macl", "sts_macl", "lds_mach", "sts_mach",
                      "flds", "fsts") and not is_dead:
                continue   # a copy: the value it moves is shown where it is used
            if i.pc in fn.frame_setup_pcs or (mn.startswith(("stsl", "stcl")) and f.get("n") == 15):
                continue
            (dead if is_dead else lost).append(i)
    out = []
    if dead or lost:
        out.append(f"// ---- not reflected in the draft ({len(dead)} results nothing reads, {len(lost)} other):")
        for i in (dead + lost)[:30]:
            why = "result never read" if i in dead else "/* ? */ feeds only unread results, or a value dropped"
            out.append(f"//   {i.pc:08x} {i.asm:28s} {why}")
        if len(dead) + len(lost) > 30:
            out.append(f"//   ... {len(dead) + len(lost) - 30} more")
    return out


def draft(addr, show_asm=True):
    NAMES.used.clear()
    FLOATS_USED.clear()
    STACK_ARGS.clear()
    COVERED.clear()
    lst = find_listing(addr)
    if lst is None:
        return None
    fn = Function(addr, lst)
    fn.taken = find_callers(addr, func_name(addr))[1] if not ARGS.no_callers else []
    fn.find_invariants()
    outs = {b.start: render_block(fn, b) for b in fn.blocks}
    st = Structurer(fn, outs, show_asm)
    body, missing = st.run()
    fn.stack_args = set(STACK_ARGS)
    lines = header_lines(fn, addr)
    lines += frame_lines(fn, outs)
    if fn.invariants:
        lines.append("// ---- registers with one value for the whole function (inlined below)")
        R = Render(fn.frame_base)
        for reg in sorted(fn.invariants, key=reg_order):
            lines.append(f"//   {reg:5s} = {R(fn.invariants[reg])}")
    body_text = []
    for depth, text in body:
        body_text.append("    " * depth + text)
    lines += constant_lines()
    name = FUNCS.get(addr, (f"sub_{addr:08x}",))[0]
    params = []
    for r in INT_ARGS + ["r14"] + FLOAT_ARGS:
        if r in fn.live_in[fn.addr]:
            n = fn.entry_names[r]
            params.append(("ContextPointer " if n == "context" else "float " if r.startswith("fr") else "uint32_t ")
                          + n)
    if fn.stack_args:
        params.append(f"/* + stack arguments: {', '.join(str(k) for k in sorted(fn.stack_args))} */")
    ret = "uint32_t" if "r0" in fn.returns else "float" if "fr0" in fn.returns else "void"
    lines.append("")
    lines.append(f"{ret} {name}_draft({', '.join(params)}) {{")
    if fn.frame_size:
        lines.append(f"    GuestFrame frame({fn.frame_size});")
    lines += body_text
    lines.append("}")
    # notes and checks
    n, bad = self_check(fn)
    lines.append("")
    lines.append(f"// ---- self-check: {n} loads/stores/compares decoded here agree with the generated C"
                 + ("" if not bad else f" except {len(bad)}:"))
    for pc, asm, exp, gen in bad[:20]:
        lines.append(f"//   {pc:08x} {asm}: expected `{exp}` in `{gen}`")
    covered = set()
    for b in fn.blocks:
        covered.update(b.pcs)
    if missing or covered != set(fn.ins):
        lines.append(f"// ---- /* ? */ blocks not laid out: {[f'{b.start:08x}' for b in missing]}")
    lines += coverage_lines(fn)
    if fn.notes:
        lines.append("// ---- notes")
        by_text = defaultdict(set)
        for pc, text in fn.notes:
            by_text[text].add(pc)
        for text, pcs in sorted(by_text.items(), key=lambda x: min(x[1])):
            pcs = sorted(pcs)
            more = f" (and {len(pcs) - 1} more: {', '.join(f'{p:08x}' for p in pcs[1:6])}" + \
                   (", ..." if len(pcs) > 6 else "") + ")" if len(pcs) > 1 else ""
            lines.append(f"//   {pcs[0]:08x} {text}{more}")
    return "\n".join(lines) + "\n"


def main():
    global ARGS, HEX_OFFSETS
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("addr", help="function address (hex), as in RC_ENTER")
    ap.add_argument("--out", help="write the draft to this file instead of stdout")
    ap.add_argument("--no-asm", action="store_true", help="only the address in each statement's comment")
    ap.add_argument("--hex", action="store_true", help="print offsets of 16 and more in hex")
    ap.add_argument("--no-callers", action="store_true", help="skip the scan of gen/recomp for callers (faster)")
    ARGS = ap.parse_args()
    HEX_OFFSETS = ARGS.hex
    addr = int(ARGS.addr, 16) & 0xFFFFFFFF
    if addr >> 24 in (0x8C, 0xAC):
        addr = phys(addr)
    text = draft(addr, show_asm=not ARGS.no_asm)
    if text is None:
        sys.exit(f"{addr:08x}: no RC_ENTER(c, 0x{addr:08x}u) in {GEN}/*.cpp")
    if ARGS.out:
        with open(ARGS.out, "w") as fh:
            fh.write(text)
        print(f"wrote {ARGS.out} ({text.count(chr(10))} lines)", file=sys.stderr)
    else:
        sys.stdout.write(text)


ARGS = None
if __name__ == "__main__":
    main()
