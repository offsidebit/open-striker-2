"""Static recompiler: SH-4 machine code of Virtua Striker 2 -> C++.

Each discovered function becomes `void F_xxxxxxxx(Sh4Ctx* c)`. Direct branches
become gotos, calls become C calls, indirect transfers go through rc_dispatch.
Instruction semantics come from sem.py (shared with the reference interpreter).

usage: recomp.py <1ST_READ.BIN> <flow.txt> <outdir> [function_index.tsv] [--sysram file]
"""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(__file__))
import sem  # noqa: E402
from sh4dis import decode, sext, DELAYED  # noqa: E402

PHYS = 0x1FFFFFFF
# First byte after the game's code (the last function is at 0C1259A0). What follows is data - it starts with the
# SDK's "syRtc Ver 1.00" string - that the literal scan would otherwise decode as 844 bogus functions.
CODE_END = 0x0C129B60

# Functions replaced by native implementations (src/port, src/game). The original body is
# still emitted as F_xxxxxxxx_orig so the native code can delegate to it.
OVERRIDES = {
    0x0C0439EA: "task sleep(n): cooperative task yields to the scheduler",
    0x0C043A2C: "task scheduler tick: resumes ready tasks",
    0x0C0437B6: "task create: set up a task context",
    0x0C04A0B0: "render-done wait callback: idles to the next hardware event",
}


# Hand-written rewrites of game functions declare themselves in src/game with
# VS2_GAME_FUNCTION(address, symbol, native) (see src/game/abi.h).
GAME_SRC = os.path.join(os.path.dirname(__file__), "..", "..", "src", "game")
REWRITES = {}               # address -> (symbol, source file)
for _root, _dirs, _files in os.walk(GAME_SRC):
    for _f in sorted(_files):
        if _f.endswith(".cpp"):
            _path = os.path.join(_root, _f)
            for _m in re.finditer(r"^VS2_GAME_FUNCTION\(0x([0-9A-Fa-f]{8}),\s*(\w+),", open(_path).read(), re.M):
                _rel = os.path.relpath(_path, os.path.join(GAME_SRC, "..", ".."))
                # Keyed by physical address; the binding itself may name the mirror the code runs from (P2 for
                # the boot shims), which is the address its entry safe point resumes at.
                REWRITES[int(_m.group(1), 16) & 0x1FFFFFFF] = (_m.group(2), _rel)
                OVERRIDES[int(_m.group(1), 16) & 0x1FFFFFFF] = f"native rewrite ({_rel})"


class Code:
    """Runtime view of code memory (physical addresses)."""

    def __init__(self, exe, sysram):
        self.segs = []
        # Stage-2 of the startup shim runs from 0x0C004000 (copied from file 0x100..0x4000).
        self.segs.append((0x0C004000, exe[0x100:0x4000]))
        self.segs.append((0x0C010000, exe))
        # Handlers the shim installs in the Katana system area (VBR 0x8C00F400).
        if sysram:
            self.segs.append((0x0C008000, sysram[0x8000:0x10000]))
            self.segs.append((0x0C000000, sysram[0x0000:0x4000]))

    def u16(self, a):
        a &= PHYS
        for base, d in self.segs:
            if base <= a < base + len(d) - 1:
                return struct.unpack_from("<H", d, a - base)[0]
        return None

    def u32(self, a):
        a &= PHYS
        for base, d in self.segs:
            if base <= a < base + len(d) - 3:
                return struct.unpack_from("<I", d, a - base)[0]
        return None


def write_if_changed(path, text):
    """Leaves an unchanged file alone, so its mtime stays and the build does not recompile it."""
    try:
        with open(path) as f:
            if f.read() == text:
                return
    except FileNotFoundError:
        pass
    with open(path, "w") as f:
        f.write(text)


def is_hle(a):
    return (a & PHYS) & 0x1FFFFF00 == 0x0C001000


class Func:
    def __init__(self, entry):
        self.entry = entry
        self.insns = {}        # addr -> (op, mn, f)
        self.slots = set()     # delay-slot addresses
        self.labels = set()
        self.calls = set()     # direct call targets
        self.dyn = {}          # site -> set of indirect targets (jmp/braf)


def switch_targets(code, pc, mn, f, insns_before):
    """Heuristic decode of SHC switch tables feeding braf/jmp."""
    out = set()
    if mn != "braf":
        return out
    # Hand-written tables: `and #k,r0 ; shll/shll2... ; braf r0` -> pc+4 + i*stride.
    if f["n"] == 0:
        mult, a = 1, pc - 2
        for _ in range(8):
            op = code.u16(a)
            if op is None:
                break
            m2, f2 = decode(op)
            if m2 == "shll2" and f2["n"] == 0:
                mult *= 4
            elif m2 in ("shll", "shal", "add") and f2.get("n") == 0 and (m2 != "add" or f2.get("m") == 0):
                mult *= 2
            elif m2 == "shll8" and f2["n"] == 0:
                mult *= 256
            elif m2 == "andi":
                k = f2["i"]
                if k < 64 and (k & (k + 1)) == 0 and mult > 1:
                    for i in range(k + 1):
                        out.add((pc + 4 + i * mult) & 0xFFFFFFFF)
                    return out
                break
            elif m2 in sem.CONTROL:
                break
            elif f2.get("n") == 0 and m2 not in ("tsti", "cmpeqi", "tst", "cmpeq"):
                break
            a -= 2
    # Look back for `mova @(disp,pc),r0` giving the table base.
    for back in range(2, 24, 2):
        a = pc - back
        op = code.u16(a)
        if op is None:
            break
        m2, f2 = decode(op)
        if m2 == "mova":
            base = ((a & ~3) + 4 + f2["d"] * 4) & 0xFFFFFFFF
            for i in range(256):
                e = code.u16(base + i * 2)
                if e is None:
                    break
                t = (pc + 4 + sext(e, 16)) & 0xFFFFFFFF
                if t & 1 or abs(t - pc) > 0x4000:
                    break
                if t == base or (base <= t < base + i * 2 + 2):
                    break
                tm, _ = decode(code.u16(t) or 0)
                if tm == "unknown":
                    break
                out.add(t)
            break
        if m2 in sem.CONTROL:
            break
    return out


def explore(code, entry, trace_dyn, known_entries):
    fn = Func(entry)
    work = [entry]
    seen = set()
    regconst = {}   # very small constant propagation keyed by (addr) for jsr/jmp targets

    def push(a):
        if a not in seen:
            seen.add(a)
            work.append(a)

    seen.add(entry)
    while work:
        pc = work.pop()
        op = code.u16(pc)
        if op is None:
            fn.insns[pc] = (None, "unknown", {})
            continue
        mn, f = decode(op)
        fn.insns[pc] = (op, mn, f)
        if mn == "unknown":
            continue
        if mn not in sem.CONTROL:
            if mn != "trapa":
                push(pc + 2)
            else:
                push(pc + 2)
            continue
        # control transfer
        def slot():
            sa = pc + 2
            sop = code.u16(sa)
            smn, sf = decode(sop) if sop is not None else ("unknown", {})
            fn.insns[sa] = (sop, smn, sf)
            fn.slots.add(sa)

        if mn in ("bt", "bf"):
            t = pc + 4 + sext(f["d"], 8) * 2
            fn.labels.add(t); push(t); push(pc + 2)
        elif mn in ("bts", "bfs"):
            slot()
            t = pc + 4 + sext(f["d"], 8) * 2
            fn.labels.add(t); fn.labels.add(pc + 4); push(t); push(pc + 4)
        elif mn == "bra":
            slot()
            t = pc + 4 + sext(f["d"], 12) * 2
            if (t & PHYS) in OVERRIDES and t != entry:
                fn.calls.add(t & PHYS)
            else:
                fn.labels.add(t); push(t)
        elif mn == "bsr":
            slot()
            t = (pc + 4 + sext(f["d"], 12) * 2) & PHYS
            fn.calls.add(t)
            fn.labels.add(pc + 4); push(pc + 4)
        elif mn in ("jsr", "bsrf"):
            slot()
            fn.labels.add(pc + 4); push(pc + 4)
            c = const_reg(code, pc, f["n"]) if mn == "jsr" else None
            if c is not None:
                fn.calls.add(c & PHYS)
                fn.dyn.setdefault(pc, set()).add(c & PHYS)
        elif mn in ("jmp", "braf"):
            slot()
            ts = set(trace_dyn.get(pc & PHYS, ()))
            if mn == "jmp":
                c = const_reg(code, pc, f["n"])
                if c is not None:
                    ts.add(c & PHYS)
            ts |= switch_targets(code, pc, mn, f, fn.insns)
            fn.dyn.setdefault(pc, set()).update(ts)
            for t in ts:
                # intra-function targets: anything that is not a known entry
                if (t & PHYS) not in known_entries and abs((t & PHYS) - (pc & PHYS)) < 0x8000:
                    t2 = (t & PHYS) | (pc & ~PHYS)
                    fn.labels.add(t2); push(t2)
        elif mn in ("rts", "rte"):
            slot()
    return fn


def const_reg(code, pc, n):
    """If Rn was loaded from a PC-relative literal shortly before pc, return it."""
    for back in range(2, 20, 2):
        a = pc - back
        op = code.u16(a)
        if op is None:
            return None
        mn, f = decode(op)
        if mn in sem.CONTROL:
            return None
        if f.get("n") == n and mn not in ("movl_s", "movw_s", "movb_s", "movl_m", "movw_m", "movb_m", "movl_s4",
                                         "movl_s0", "movw_s0", "movb_s0", "tst", "cmpeq", "cmphs", "cmpge",
                                         "cmphi", "cmpgt", "cmpstr", "fmov_s", "fmov_m", "fmov_s0", "pref"):
            if mn == "movl_pc":
                return code.u32((a & ~3) + 4 + f["d"] * 4)
            return None
    return None


def plausible_code(code, v, n=8):
    """Decodes cleanly for n instructions, or up to a terminating branch + delay slot."""
    for i in range(n):
        op = code.u16(v + 2 * i)
        if op is None:
            return False
        mn = decode(op)[0]
        if mn == "unknown":
            return False
        if mn in ("rts", "rte", "jmp", "bra", "braf"):
            slot = code.u16(v + 2 * i + 2)
            return slot is not None and decode(slot)[0] not in ("unknown",) and decode(slot)[0] not in sem.CONTROL
    return True


def fname(a):
    return f"F_{a & PHYS:08x}"


def lbl(a):
    return f"L_{a & 0xFFFFFFFF:08x}"


def run_alias(a):
    """Address-space alias the code at physical address `a` executes from."""
    if 0x0C004000 <= a < 0x0C008000 or 0x0C010000 <= a < 0x0C010100:
        return 0xA0000000      # startup shim runs uncached (P2)
    if 0x0C008000 <= a < 0x0C010000:
        return 0x80000000      # Katana system-area handlers (VBR 0x8C00F400, P1)
    return 0


REG = "r{}".format          # general registers live in C locals inside a function
NAMES = {}                  # address -> (identifier, description), from recomp/names.txt
IDLE_LOOPS = {}             # loop head -> what the game waits for, from recomp/idle_loops.txt
NOTES = {}                  # function entry -> comment lines for functions that stay generated, from recomp/notes.txt


SUBSYSTEMS = {}             # subsystem -> description, from recomp/subsystems.txt (in file order)
SUBSYSTEM_OF_PREFIX = {}
SUBSYSTEM_RANGES = []       # (start, end, subsystem)


def load_subsystems():
    for line in open(os.path.join(os.path.dirname(__file__), "subsystems.txt")):
        if line.startswith("#") or not line.strip():
            continue
        name, prefixes, description = re.split(r"\s{2,}", line.strip(), maxsplit=2)
        SUBSYSTEMS[name] = description
        for p in prefixes.split():
            if p.startswith("@"):
                start, end = (int(x, 16) for x in p[1:].split("-"))
                SUBSYSTEM_RANGES.append((start, end, name))
            elif p != "-":
                SUBSYSTEM_OF_PREFIX[p] = name


def subsystem_of_name(a):
    """Subsystem a function's address range or (possibly tentative) name places it in, or None."""
    for start, end, sub in SUBSYSTEM_RANGES:
        if start <= a < end:
            return sub
    name = ident(a)
    if name.startswith("sub_") and a in NAMES:
        m = re.match(r"tentative: (\w+)", NAMES[a][1])
        name = m.group(1) if m else name
    if re.match(r"^[a-z]{1,5}[A-Z]", name):
        return "sdk"
    return SUBSYSTEM_OF_PREFIX.get(name.split("_")[0])


def group_by_subsystem(keys, funcs, max_insns=16000):
    """Split the functions into per-subsystem files of bounded size.

    Unnamed functions follow the nearest named function before them (the
    linker keeps a source file's functions together)."""
    groups = {s: [] for s in SUBSYSTEMS}
    current = "startup"
    for k in keys:
        current = subsystem_of_name(k) or current
        groups[current].append(k)
    files = {}
    for sub, ks in groups.items():
        parts, size = [[]], 0
        for k in ks:
            n = len(funcs[k].insns)
            if parts[-1] and size + n > max_insns:
                parts.append([])
                size = 0
            parts[-1].append(k)
            size += n
        if parts[0]:
            files[sub] = parts
    return files


GLOBALS = {}                # address -> (identifier, description), from recomp/globals.txt
CODE = None                 # the program image, for annotating literal-pool constants
# Literal-pool words that --widescreen patches at boot (src/port/widescreen_boot.cpp).
PATCHED_LITERALS = {0x0C0E0C90, 0x0C09097C, 0x0C0F9458, 0x0C0F97D8}
LITERAL_LOAD = re.compile(r"\b(SX16\(R16|R32)\(0x([0-9a-f]{8})u\)")
MOVA = re.compile(r"^r0 = 0x([0-9a-f]{8})u;$")


def describe_word(v):
    """A 32-bit constant as a reader wants to see it: a named address, a float or a number."""
    if 0x0C000000 <= (v & PHYS) < 0x0D000000 and v >= 0x0C000000:
        a = v & PHYS
        if a in GLOBALS:
            return f"&{GLOBALS[a][0]}"
        if a in NAMES:
            return NAMES[a][0]
        return f"0x{v:08X}"
    if v < 0x10000 or v >= 0xFFFF0000:
        return str(v if v < 0x80000000 else v - (1 << 32))
    f = struct.unpack("<f", struct.pack("<I", v))[0]
    if 1e-6 < abs(f) < 1e9:
        return f"{f:.9g}f (0x{v:08X})"
    return f"0x{v:08X}"


def annotate(text):
    """Comment for a statement that loads literal-pool constants: their values."""
    if CODE is None:
        return ""
    notes = []
    for m in LITERAL_LOAD.finditer(text):
        a = int(m.group(2), 16)
        if m.group(1) == "R32":
            v = CODE.u32(a)
            if v is not None:
                notes.append(describe_word(v) + (" (patched by --widescreen)" if (a & PHYS) in PATCHED_LITERALS else ""))
        else:
            v = CODE.u16(a)
            if v is not None:
                notes.append(str(v - 0x10000 if v & 0x8000 else v))
    m = MOVA.match(text)
    if m:
        v = CODE.u32(int(m.group(1), 16))
        if v is not None:
            notes.append("@ " + describe_word(v))
    return ("  ; = " + ", ".join(notes)) if notes else ""


def ident(a):
    """Readable C identifier for the function at address a."""
    a &= PHYS
    return NAMES[a][0] if a in NAMES else f"sub_{a:08x}"


KEEP = None   # --keep: the generated functions still allowed to run (tools/recomp/migration_keep.txt)


def emit_function(fn, all_funcs, out):
    """Emit one SH-4 function as structured C++.

    1. Each instruction becomes C statements plus a terminator
       (fall / goto / cond / exit); delay slots are folded into their branch.
    2. Instructions are grouped into basic blocks.
    3. structure() turns the block graph into for(;;)/if/else with
       break/continue; edges it cannot express stay as goto, so any control
       flow remains correct.
    Registers r0..r15 live in locals; SPILL/RELOAD (per-function macros)
    synchronise them with the context around calls, interrupt checks, bank
    switches and returns. Every statement carries the original instruction.
    """
    import re
    from sh4dis import asm_text
    A = run_alias(fn.entry)
    name = ident(fn.entry) + ("_orig" if fn.entry in OVERRIDES else "")
    addrs = sorted(fn.insns)
    emitted = [x for x in addrs if x not in fn.slots or x in fn.labels]
    pinned = set()          # labels reached by switch tables / traps (always keep)

    def asm(pc):
        op = fn.insns[pc][0]
        return asm_text(pc | A, op) if op is not None else "???"

    def call(target, ret, site):
        t = target & PHYS
        if is_hle(t) or t not in all_funcs:
            return f"SPILL rc_call(c, 0x{target & 0xFFFFFFFF:08x}u, 0x{ret:08x}u); RELOAD"
        return f"SPILL {ident(t)}(c); RC_RET(c, 0x{ret:08x}u, 0x{site:08x}u); RELOAD"

    def slot_code(pc):
        sop, smn, sf = fn.insns.get(pc + 2, (None, "unknown", {}))
        if smn in sem.CONTROL or smn == "unknown" or smn == "trapa":
            return f"SPILL rc_bad_slot(c, 0x{pc + 2:08x}u);"
        code = sem.emit(smn, sf, (pc + 2) | A, REG, static_fpu=True)
        return f"SPILL {code} RELOAD" if "set_sr(" in code else code

    def check(t):
        if t & PHYS in IDLE_LOOPS:      # the game waits here for an interrupt or a DMA
            return f"RC_IDLE_L(0x{t | A:08x}u);"
        return f"RC_CHECK_L(0x{t | A:08x}u);"

    # ---- 1. instructions -> (statements, terminator)
    insn = []   # (pc, stmts, term, comment)
    for pc in emitted:
        op, mn, f = fn.insns[pc]
        comment = asm(pc)
        if mn in DELAYED and pc + 2 in fn.insns:
            comment += f"  ;  {asm(pc + 2)}  (delay slot)"
        st, term = [], ("fall", pc + 2)
        if mn == "unknown":
            st, term = [f"SPILL rc_bad_op(c, 0x{pc:08x}u);"], ("exit",)
        elif mn not in sem.CONTROL:
            if mn == "trapa":
                st = [f"SPILL rc_trapa(c, {f['i']}u, 0x{pc | A:08x}u); RELOAD"]
            elif mn == "sleep":
                st = [f"sh4_sleep(c); {check(pc + 2)}"]
            else:
                x = sem.emit(mn, f, pc | A, REG, static_fpu=True)
                st = [f"SPILL {x} RELOAD" if "set_sr(" in x else x]
        elif mn in ("bt", "bf"):
            t = pc + 4 + sext(f["d"], 8) * 2
            term = ("cond", "c->t" if mn == "bt" else "!c->t", t, check(t) if t <= pc else "", pc + 2)
        elif mn in ("bts", "bfs"):
            t = pc + 4 + sext(f["d"], 8) * 2
            st = ["taken = c->t;", slot_code(pc)]
            term = ("cond", "taken" if mn == "bts" else "!taken", t, check(t) if t <= pc else "", pc + 4)
        elif mn == "bra":
            t = pc + 4 + sext(f["d"], 12) * 2
            if t & PHYS in OVERRIDES and t != fn.entry:
                st, term = [slot_code(pc), f"SPILL {ident(t & PHYS)}(c); return;   /* tail call */"], ("exit",)
            else:
                st, term = [slot_code(pc)], ("goto", t, check(t) if t <= pc else "")
        elif mn == "bsr":
            t = (pc + 4 + sext(f["d"], 12) * 2) & 0xFFFFFFFF
            R = (pc + 4) | A
            st, term = [f"c->pr = 0x{R:08x}u;", slot_code(pc), call(t, R, pc).replace("SPILL ", f"SPILL RC_TCALL(c, 0x{t:08x}u); ", 1)], ("fall", pc + 4)
        elif mn in ("jsr", "bsrf"):
            n = f["n"]
            R = (pc + 4) | A
            tg = REG(n) if mn == "jsr" else f"0x{R:08x}u + {REG(n)}"
            consts = fn.dyn.get(pc, set())
            st = [f"target = {tg};", f"c->pr = 0x{R:08x}u;", slot_code(pc)]
            if len(consts) == 1 and mn == "jsr":
                t = next(iter(consts))
                st.append(f"if ((target & 0x1FFFFFFFu) == 0x{t & PHYS:08x}u) {{ {call(t, R, pc).replace('SPILL ', 'SPILL RC_TCALL(c, target); ', 1)} }} "
                          f"else {{ SPILL RC_TCALL(c, target); rc_call(c, target, 0x{R:08x}u); RELOAD }}")
            else:
                st.append(f"SPILL RC_TCALL(c, target); rc_call(c, target, 0x{R:08x}u); RELOAD")
            term = ("fall", pc + 4)
        elif mn in ("jmp", "braf"):
            n = f["n"]
            tg = REG(n) if mn == "jmp" else f"0x{(pc + 4) | A:08x}u + {REG(n)}"
            cases = []
            for t in sorted(fn.dyn.get(pc, ())):
                tp = t & PHYS
                if tp in fn.insns and tp in fn.labels:
                    cases.append(f"case 0x{tp:08x}u: goto {lbl(tp)};")
                    pinned.add(tp)
            sw = f"switch (target & 0x1FFFFFFFu) {{ {' '.join(cases)} default: break; }} " if cases else ""
            st, term = [f"target = {tg};", slot_code(pc), f"{sw}SPILL rc_jump(c, target); return;"], ("exit",)
        elif mn == "rts":
            st, term = ["target = c->pr;", slot_code(pc), "c->pc = target; SPILL return;"], ("exit",)
        elif mn == "rte":
            st, term = ["target = c->spc;", "SPILL set_sr(c, c->ssr); RELOAD", slot_code(pc), "c->pc = target; SPILL return;"], ("exit",)
        insn.append((pc, [x for x in st if x], term, comment))

    # ---- 2. basic blocks
    targets = {fn.entry}
    for pc, st, term, _ in insn:
        if term[0] == "goto":
            targets.add(term[1])
        elif term[0] == "cond":
            targets.add(term[2]); targets.add(term[4])
        elif term[0] == "fall":
            targets.add(term[1]) if term[1] not in fn.insns or emitted.index(pc) + 1 >= len(emitted) or emitted[emitted.index(pc) + 1] != term[1] else None
    targets |= pinned
    blocks = []   # dict(addr, items[(pc, stmts, comment)], term)
    for i, (pc, st, term, comment) in enumerate(insn):
        if not blocks or pc in targets or blocks[-1]["term"][0] != "fall" or blocks[-1]["term"][1] != pc:
            blocks.append({"addr": pc, "items": [], "term": ("fall", pc)})
        blocks[-1]["items"].append((pc, st, comment))
        blocks[-1]["term"] = term
    index = {b["addr"]: i for i, b in enumerate(blocks)}

    def succs(b):
        t = b["term"]
        if t[0] == "fall": return [t[1]]
        if t[0] == "goto": return [t[1]]
        if t[0] == "cond": return [t[2], t[4]]
        return []
    preds = {b["addr"]: set() for b in blocks}
    for i, b in enumerate(blocks):
        for t in succs(b):
            if t in preds:
                preds[t].add(i)
    external = set(pinned) | {fn.entry}

    def only_from(lo, hi, mlo, mhi):
        """Blocks lo..hi-1 are entered only from blocks mlo..mhi-1."""
        for m in range(lo, hi):
            a = blocks[m]["addr"]
            if a in external or any(not (mlo <= p < mhi) for p in preds[a]):
                return False
        return True

    referenced = set()

    def exit_tail(t):
        """Short block ending the function (an epilogue): inlined instead of goto."""
        i = index.get(t)
        if i is None or t in pinned:
            return None
        b = blocks[i]
        if b["term"][0] != "exit" or len(b["items"]) > 10:
            return None
        parts = [" ".join(st) for _, st, _ in b["items"] if st]
        return "{ " + " ".join(parts) + " }   /* shared exit @ " + f"{t | A:08x}" + " */"

    def jump(t, after, brk, cont):
        if t == after: return ""
        if t == cont: return "continue;"
        if t == brk: return "break;"
        tail = exit_tail(t)
        if tail:
            return tail
        referenced.add(t)
        return f"goto {lbl(t)};"

    # ---- 3. structuring
    def structure(i, j, after_range, brk, cont, ind):
        L = []
        k = i
        while k < j:
            b = blocks[k]
            a = b["addr"]
            back = [m for m in range(k, j) if a in succs(blocks[m])]
            last = max(back) if back else -1
            if last >= k and only_from(k + 1, last + 1, k, last + 1):
                # `break` resumes right after the loop statement in this region
                exit_addr = blocks[last + 1]["addr"] if last + 1 < j else after_range
                L.append(("LABEL", a))   # outside gotos to the head enter the loop
                L.append(f"{ind}for (;;) {{   // loop @ {a | A:08x}")
                L += structure_body(k, last + 1, None, exit_addr, a, ind + "  ", loop_head=True)
                L.append(f"{ind}}}")
                k = last + 1
                continue
            t = b["term"]
            nxt_addr = blocks[k + 1]["addr"] if k + 1 < j else after_range
            if t[0] == "cond" and t[4] == nxt_addr and not t[3] and t[2] in index and k + 1 < index[t[2]] <= j \
                    and (index[t[2]] < j or t[2] == after_range):
                tj = index[t[2]]
                if only_from(k + 1, tj, k, tj):
                    L += render_block(k, None, brk, cont, ind, with_term=False)
                    then_last = blocks[tj - 1]["term"]
                    ej = index.get(then_last[1]) if then_last[0] == "goto" and not then_last[2] else None
                    join = blocks[tj]["addr"] if tj < j else after_range
                    if ej is not None and tj < ej <= j and (ej < j or then_last[1] == after_range) and only_from(tj, ej, k, ej):
                        endaddr = blocks[ej]["addr"] if ej < j else after_range
                        L.append(f"{ind}if ({negate(t[1])}) {{")
                        L += structure(k + 1, tj, endaddr, brk, cont, ind + "  ")
                        L.append(f"{ind}}} else {{")
                        L += structure(tj, ej, endaddr, brk, cont, ind + "  ")
                        L.append(f"{ind}}}")
                        k = ej
                    else:
                        L.append(f"{ind}if ({negate(t[1])}) {{")
                        L += structure(k + 1, tj, join, brk, cont, ind + "  ")
                        L.append(f"{ind}}}")
                        k = tj
                    continue
            L += render_block(k, nxt_addr, brk, cont, ind)
            k += 1
        return L

    def structure_body(i, j, after_range, brk, cont, ind, loop_head=False):
        # inside a loop: the head is the continue target; falling off the end exits
        L = []
        b = blocks[i]
        L += render_block(i, blocks[i + 1]["addr"] if i + 1 < j else None, brk, cont, ind, label=False)
        L += structure(i + 1, j, None, brk, cont, ind)
        return L

    def negate(cnd):
        return cnd[1:] if cnd.startswith("!") else "!" + cnd

    def render_block(k, after, brk, cont, ind, with_term=True, label=True):
        b = blocks[k]
        L = []
        if label:
            L.append(("LABEL", b["addr"]))
        for pc, st, comment in b["items"]:
            text = " ".join(st)
            L.append(f"{ind}{text:<66} // {pc | A:08x}  {comment}{annotate(text)}" if text
                     else f"{ind}{'':<66} // {pc | A:08x}  {comment}")
        if not with_term:
            return L
        t = b["term"]
        if t[0] == "fall":
            j_ = jump(t[1], after, brk, cont)
            if j_: L.append(f"{ind}{j_}")
        elif t[0] == "goto":
            j_ = jump(t[1], after, brk, cont)
            if t[2] or j_: L.append(f"{ind}{(t[2] + ' ') if t[2] else ''}{j_}")
        elif t[0] == "cond":
            j_ = jump(t[2], None, brk, cont)
            L.append(f"{ind}if ({t[1]}) {{ {(t[3] + ' ') if t[3] else ''}{j_} }}")
            j2 = jump(t[4], after, brk, cont)
            if j2: L.append(f"{ind}{j2}")
        return L

    lines = structure(0, len(blocks), None, None, None, "  ")
    # entry not first: jump to it
    if blocks and blocks[0]["addr"] != fn.entry:
        referenced.add(fn.entry)
        lines.insert(0, f"  goto {lbl(fn.entry)};   // entry is above shared code")
    referenced |= pinned
    final = []
    for ln in lines:
        if isinstance(ln, tuple):
            if ln[1] in referenced:
                final.append(f"{lbl(ln[1])}:")
        else:
            final.append(ln)
    # labels referenced but not present (e.g. inside a delay slot) -> trap
    present = {b["addr"] for b in blocks}
    for t in sorted(referenced - present):
        final.append(f"{lbl(t)}: SPILL rc_jump(c, 0x{t:08x}u); return;")

    used = sorted({int(x) for ln in final for x in re.findall(r"\br(1[0-5]|[0-9])\b", ln.split("//")[0])})
    out.append("")
    if fn.entry in NAMES:
        out.append(f"// {NAMES[fn.entry][0]} @ {fn.entry:08x}: {NAMES[fn.entry][1]}")
    else:
        out.append(f"// sub_{fn.entry:08x}")
    if fn.entry in NOTES:
        out.append("//")
        out.extend(f"// {line}".rstrip() for line in NOTES[fn.entry])
    out.append(f"void {name}(Sh4Ctx* c) {{")
    if KEEP is not None and fn.entry not in OVERRIDES and fn.entry not in KEEP:
        # not migrated and not on the backlog: a strict build (VS2_STRICT_GEN) stops here and reports the address
        out.append(f'  RC_NOT_MIGRATED(c, 0x{fn.entry | A:08x}u, "{ident(fn.entry)}");')
    out.append(f"  RC_ENTER(c, 0x{fn.entry | A:08x}u);")
    if used:
        out.append("  uint32_t " + ", ".join(f"r{k} = c->r[{k}]" for k in used) + ";")
    out.append("  uint32_t target, taken;")
    # FPSCR.SZ mirror: refreshed wherever the mode can change behind our back
    # (after calls, interrupts and SR writes - i.e. at every RELOAD).
    uses_fsz = any("fsz" in ln.split("//")[0] for ln in final)
    if uses_fsz:
        out.append("  uint32_t fsz = c->fpscr & FPSCR_SZ;")
    out.append("#define SPILL  " + " ".join(f"c->r[{k}] = r{k};" for k in used))
    out.append("#define RELOAD " + " ".join(f"r{k} = c->r[{k}];" for k in used) + (" fsz = c->fpscr & FPSCR_SZ;" if uses_fsz else ""))
    out += final
    out.append("  SPILL rc_fell_off_end(c, 0x" + f"{fn.entry:08x}" + "u);")
    out.append("#undef SPILL")
    out.append("#undef RELOAD")
    out.append("}")


def main():
    exe = open(sys.argv[1], "rb").read()
    trace_path, outdir = sys.argv[2], sys.argv[3]
    args = sys.argv[4:]
    sysram_path = trace_path + ".sysram"
    if "--sysram" in args:
        sysram_path = args[args.index("--sysram") + 1]
        args = [a for a in args if a not in ("--sysram", sysram_path)]
    reach_out = None
    if "--reach" in args:   # report the functions no root can reach (reach.py) and stop
        reach_out = args[args.index("--reach") + 1]
        args = [a for a in args if a not in ("--reach", reach_out)]
    prune_path = None
    if "--prune" in args:   # drop the functions listed in the file (reach.py's "unreachable now" list)
        prune_path = args[args.index("--prune") + 1]
        args = [a for a in args if a not in ("--prune", prune_path)]
    global KEEP
    if "--keep" in args:   # the migration backlog: every other generated function aborts in a strict build
        keep_path = args[args.index("--keep") + 1]
        args = [a for a in args if a not in ("--keep", keep_path)]
        KEEP = {int(l.split()[0], 16) & PHYS for l in open(keep_path) if l.strip() and not l.startswith("#")}
    function_idx = args[0] if args else None
    sysram = open(sysram_path, "rb").read() if os.path.exists(sysram_path) else None
    code = Code(exe, sysram)
    global CODE
    CODE = code

    entries = set()
    trace_dyn = {}
    for line in open(trace_path):
        if not line.strip() or line.startswith("#"):
            continue
        k, s, t = line.split()
        s, t = int(s, 16), int(t, 16)
        if k == "C":
            entries.add(t & PHYS)
        else:
            trace_dyn.setdefault(s & PHYS, set()).add(t & PHYS)
            if not (abs(t - s) < 0x8000):
                entries.add(t & PHYS)   # far jumps are tail calls into other functions
    entries |= {0x0C010000, 0x0C020000}
    # Addresses the recompiled build reported as coverage misses (VS2_SEEDS).
    if os.path.exists(trace_path + ".seeds"):
        for line in open(trace_path + ".seeds"):
            if line.strip():
                entries.add(int(line, 16) & PHYS)
    executed = set(entries)   # traced or seeded: real executions
    if function_idx:
        for line in open(function_idx):
            a = int(line.split()[0], 16)
            if a >= 0x0C020000:
                entries.add(a)
    # Functions only reachable through data pointers (task entries, callbacks):
    # any code-range literal whose target decodes cleanly is a candidate entry.
    for o in range(0x10000, len(exe) - 3, 4):
        v = struct.unpack_from("<I", exe, o)[0] & PHYS
        if not (0x0C020000 <= v < CODE_END) or v & 1:
            continue
        if plausible_code(code, v):
            entries.add(v)
    # Entry tables: runs of `bra common ; mov #k,r4` stubs (task entries are
    # computed as table + 4*k, so they never appear as literals).
    for a in range(0x0C020000, 0x0C010000 + len(exe) - 12, 2):
        def stub(x):
            o1, o2 = code.u16(x), code.u16(x + 2)
            if o1 is None or o2 is None:
                return False
            return decode(o1)[0] == "bra" and decode(o2)[0] == "movi"
        if stub(a) and stub(a + 4) and stub(a + 8):
            entries.update((a, a + 4, a + 8))
    executed_past_end = sorted(e for e in executed if e >= CODE_END and code.u16(e) is not None)
    if executed_past_end:   # code that really ran there would be dropped: stop instead
        sys.exit("executed entries past CODE_END: " + " ".join(f"{e:08X}" for e in executed_past_end))
    entries = {e for e in entries if e < CODE_END and not is_hle(e) and code.u16(e) is not None}

    funcs = {}
    pending = sorted(entries)
    while pending:
        e = pending.pop()
        if e in funcs:
            continue
        fn = explore(code, e, trace_dyn, entries)
        funcs[e] = fn
        for t in fn.calls:
            if t not in funcs and t < CODE_END and not is_hle(t) and code.u16(t) is not None:
                entries.add(t)
                pending.append(t)
        for site, ts in fn.dyn.items():
            for t in ts:
                tp = t & PHYS
                if tp in entries and tp not in funcs and code.u16(tp) is not None:
                    pending.append(tp)

    if reach_out:
        import reach
        reach.analyse(code, exe, funcs, executed, entries, GAME_SRC, CODE_END, reach_out, REWRITES.keys())
        reach.analyse_rewritten(code, exe, funcs, executed, GAME_SRC, set(REWRITES) | set(OVERRIDES),
                                os.path.join(os.path.dirname(__file__), "names.txt"),
                                os.path.join(os.path.dirname(__file__), "..", "..", "src"), reach_out + ".now")
        return

    idle_path = os.path.join(os.path.dirname(__file__), "idle_loops.txt")
    if os.path.exists(idle_path):
        for line in open(idle_path):
            if line.startswith("#") or not line.strip():
                continue
            a, why = line.rstrip("\n").split(" ", 1)
            IDLE_LOOPS[int(a, 16) & PHYS] = why
    # notes.txt: "@<address>" starts a function's note, the lines up to the next "@" are its text ("#" lines are
    # comments of the file itself).
    notes_path = os.path.join(os.path.dirname(__file__), "notes.txt")
    if os.path.exists(notes_path):
        current = None
        for line in open(notes_path):
            line = line.rstrip("\n")
            if line.startswith("#"):
                continue
            if line.startswith("@"):
                current = NOTES.setdefault(int(line[1:].split()[0], 16) & PHYS, [])
            elif current is not None:
                current.append(line)
        for lines in NOTES.values():
            while lines and not lines[-1].strip():
                lines.pop()
    globals_path = os.path.join(os.path.dirname(__file__), "globals.txt")
    for line in open(globals_path):
        if line.startswith("#") or not line.strip():
            continue
        a, nm, *d = line.rstrip("\n").split(" ", 2)
        GLOBALS[int(a, 16) & PHYS] = (nm, d[0] if d else "")
    names_path = os.path.join(os.path.dirname(__file__), "names.txt")
    seen_ids = set()
    if os.path.exists(names_path):
        for line in open(names_path):
            if line.startswith("#") or not line.strip():
                continue
            parts = line.rstrip("\n").split(" ", 2)
            a, nm = int(parts[0], 16), parts[1]
            if nm in seen_ids:
                nm = f"{nm}_{a:08x}"
            seen_ids.add(nm)
            NAMES[a] = (nm, parts[2] if len(parts) > 2 else "")
    for a, (symbol, src) in REWRITES.items():
        if a & PHYS not in funcs:
            sys.exit(f"{src}: VS2_GAME_FUNCTION(0x{a:08X}, ...) is not a function the recompiler found")
        if ident(a) != symbol:
            sys.exit(f"{src}: VS2_GAME_FUNCTION(0x{a:08X}, {symbol}, ...) - names.txt calls it {ident(a)}")
        # An idle loop is where emulated time passes in the synchronous timing model: a rewrite may contain one
        # if its source calls idle_back_edge(<loop head>) at the loop's back-edge, as the original does.
        text = open(os.path.join(GAME_SRC, "..", "..", src)).read()
        waits = [h for h in IDLE_LOOPS if h in funcs[a & PHYS].insns and "idle_back_edge(" not in text]
        if waits:
            sys.exit(f"{src}: 0x{a:08X} contains the idle loop at 0x{waits[0]:08X} (idle_loops.txt): time passes "
                     "there in the synchronous timing model; call idle_back_edge(<loop head>) at its back-edge "
                     "(src/game/abi.h) or the function must stay generated")
    load_subsystems()
    os.makedirs(outdir, exist_ok=True)
    pruned_stubs = set()
    if prune_path:
        # A function nothing can reach is not generated. The original of a native rewrite is still referenced by
        # its binding (symbol##_orig), so it stays as a stub that records the address and stops if it ever runs.
        dead = {int(l.split()[0], 16) for l in open(prune_path) if l.strip() and not l.startswith("#")}
        for k in sorted(dead & set(funcs)):
            if k in OVERRIDES:
                pruned_stubs.add(k)
            else:
                del funcs[k]
        print(f"pruned {len(dead & set(OVERRIDES))} rewritten originals to stubs and "
              f"{len(dead) - len(dead & set(OVERRIDES))} functions removed")
    keys = sorted(funcs)
    total_insns = sum(len(f.insns) for k, f in funcs.items() if k not in pruned_stubs)
    decl = [f"void {ident(k)}(Sh4Ctx* c);" for k in keys]
    decl += [f"void {ident(k)}_orig(Sh4Ctx* c);  // original body of a native override: {OVERRIDES[k]}" for k in keys if k in OVERRIDES]
    # address-based aliases (F_xxxxxxxx) for native code and tools
    decl += [f"#define {fname(k)} {ident(k)}" for k in keys if ident(k) != fname(k)]
    decl += [f"#define {fname(k)}_orig {ident(k)}_orig" for k in keys if k in OVERRIDES]
    hdr = ["// GENERATED by tools/recomp/recomp.py", "#pragma once", '#include "rc_runtime.h"', "namespace vs2 {"] + decl + ["}"]
    write_if_changed(os.path.join(outdir, "rc_funcs.h"), "\n".join(hdr) + "\n")
    for sub, files in group_by_subsystem(keys, funcs).items():
        for fi, part in enumerate(files):
            out = [f"// {sub}: {SUBSYSTEMS[sub]}",
                   f"// Functions {part[0]:08X}..{part[-1]:08X}, in program order.",
                   "//",
                   "// GENERATED by tools/recomp/recomp.py from Virtua Striker 2's SH-4 code - do not edit.",
                   "// One C++ function per game function; comments show the original instruction.",
                   '#include "rc_funcs.h"', "namespace vs2 {",
                   "#pragma GCC diagnostic ignored \"-Wunused-label\"",
                   "#pragma GCC diagnostic ignored \"-Wunused-variable\""]
            for k in part:
                if k in pruned_stubs:
                    out.append(f"void {ident(k)}_orig(Sh4Ctx* c) {{ rc_pruned(c, 0x{k:08x}u); }}   // unreachable: not generated")
                else:
                    emit_function(funcs[k], funcs, out)
            out.append("}")
            write_if_changed(os.path.join(outdir, f"{sub}_{fi + 1:02d}.cpp"), "\n".join(out) + "\n")
    tab = ["// GENERATED by tools/recomp/recomp.py", '#include "rc_funcs.h"', "namespace vs2 {",
           "const RcEntry g_rcTable[] = {"]
    tab += [f"  {{0x{k:08x}u, {ident(k)}}}," for k in keys]
    tab += ["};", f"const unsigned g_rcTableSize = {len(keys)};", "}"]
    write_if_changed(os.path.join(outdir, "rc_table.cpp"), "\n".join(tab) + "\n")
    wanted = {"rc_funcs.h", "rc_table.cpp"} | {f"{sub}_{fi + 1:02d}.cpp" for sub, files in group_by_subsystem(keys, funcs).items()
                                               for fi in range(len(files))}
    for old in os.listdir(outdir):          # files of a previous layout
        if old.endswith(".cpp") and old not in wanted:
            os.remove(os.path.join(outdir, old))
    print(f"recompiled {len(funcs)} functions, {total_insns} instructions -> {outdir}")


if __name__ == "__main__":
    main()
