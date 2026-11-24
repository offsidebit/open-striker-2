"""Static reachability of the recompiled SH-4 functions: which of them can be called at all.

recomp.py finds functions from the execution trace AND from guesses (every code-range word of the image that
decodes as code, stub tables, a function index). A guessed function is only needed if something can reach it.
This pass proves which cannot, by a conservative reference graph:

  roots   functions executed in the trace (traced or seeded), the two fixed entries, entry stub tables, every
          address named in src/game (the rewrites call game functions by address), and every function address that
          appears as a word in DATA (image words outside the body or literal pool of an explored function): a
          table we cannot prove unused keeps its targets alive;
  edges   direct calls and tail calls, indirect targets seen in the trace, every word loaded from a literal pool
          (mov.l @(pc)) or reached through mova by a live function, and the targets of its switch tables.

A function outside the closure of the roots is dead under these assumptions (stated in the report):
  1. code addresses are never computed by arithmetic (base + index) except in the stub tables treated as roots and
     the switch tables recomp.py decodes;
  2. the image has no self-modifying code or code copied elsewhere before it runs (the guest memory the program
     writes into is not scanned);
  3. an address seen only in a dead function's literal pool is not an address anyone else can produce.
"""
import os
import re
import struct

PHYS = 0x1FFFFFFF


def body_words(code, fn):
    """Literal-pool words a function loads: the values it can produce from its own pool, and the pool addresses."""
    from sh4dis import pc_literal_addr
    vals, pool = set(), set()
    for pc, (_op, mn, f) in fn.insns.items():
        if mn in ("movl_pc", "mova"):
            a = pc_literal_addr(pc, mn, f)
            if mn == "movl_pc":
                pool.add(a)
                v = code.u32(a)
                if v is not None:
                    vals.add(v & PHYS)
            else:   # mova: the address of a word table in the code area; every word until the next function is live
                for k in range(0, 64):
                    w = code.u32(a + 4 * k)
                    if w is None:
                        break
                    pool.add(a + 4 * k)
                    vals.add(w & PHYS)
        elif mn == "movw_pc":
            pool.add(pc_literal_addr(pc, mn, f))
    return vals, pool


def analyse(code, exe, funcs, executed, entries, game_src, code_end, out_path, rewrites=()):
    base = 0x0C010000
    fn_entries = set(funcs)
    covered = set()   # image addresses belonging to explored bodies (instructions and their literal pools)
    refs = {}
    for e, fn in funcs.items():
        vals, pool = body_words(code, fn)
        refs[e] = vals
        for a in fn.insns:
            covered.update((a, a + 1))
        for a in pool:
            covered.update(range(a, a + 4))
    # data words: image words outside every explored body that name a function entry
    data_refs = set()
    for o in range(0, len(exe) - 3, 4):
        a = base + o
        if a in covered or a + 2 in covered:
            continue
        v = struct.unpack_from("<I", exe, o)[0] & PHYS
        if v in fn_entries:
            data_refs.add(v)
    # addresses the native rewrites name
    game_refs = set()
    for root, _d, files in os.walk(game_src):
        for f in files:
            if f.endswith((".cpp", ".h")):
                text = open(os.path.join(root, f), errors="ignore").read()
                text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)   # an address in a comment calls nothing
                text = re.sub(r"//[^\n]*", "", text)
                text = re.sub(r"^VS2_GAME_FUNCTION\w*\(.*$", "", text, flags=re.M)   # bindings: kept via `rewrites`
                for m in re.finditer(r"0[xX]([0-9A-Fa-f]{8})\b", text):
                    v = int(m.group(1), 16) & PHYS
                    if v in fn_entries:
                        game_refs.add(v)
    # stub tables (task entry tables addressed as table + 4k): detected by recomp.py as runs of bra/movi stubs
    stubs = set()
    for a in sorted(fn_entries):
        if all((a + 4 * i) in fn_entries for i in range(3)):
            stubs.update((a, a + 4, a + 8))
    game_refs |= {a for a in rewrites if a in fn_entries}   # a rewrite may delegate to the generated original
    roots = (set(executed) | {0x0C010000, 0x0C020000} | stubs | data_refs | game_refs) & fn_entries
    live, work = set(roots), list(roots)
    reason = {r: "root" for r in roots}
    while work:
        e = work.pop()
        fn = funcs[e]
        nxt = set(fn.calls)
        for ts in fn.dyn.values():
            nxt.update(t & PHYS for t in ts)
        nxt.update(refs[e])
        for t in nxt:
            if t in fn_entries and t not in live:
                live.add(t)
                reason[t] = f"from {e:08X}"
                work.append(t)
    dead = sorted(fn_entries - live)
    insns = lambda s: sum(len(funcs[e].insns) for e in s)
    with open(out_path, "w") as o:
        o.write("# statically unreachable functions (tools/recomp/reach.py); address, instruction count\n")
        for e in dead:
            o.write(f"{e:08x} {len(funcs[e].insns)}\n")
    print(f"functions explored       {len(fn_entries)}  ({insns(fn_entries)} instructions)")
    print(f"roots                    {len(roots)}  (executed {len(set(executed) & fn_entries)}, data {len(data_refs)}, "
          f"game {len(game_refs)}, stubs {len(stubs)})")
    print(f"reachable                {len(live)}  ({insns(live)} instructions)")
    print(f"provably unreachable     {len(dead)}  ({insns(dead)} instructions)  -> {out_path}")
    return dead


def analyse_rewritten(code, exe, funcs, executed, game_src, rewrites, names_path, src_root, out_path):
    """The same graph for the program as it runs now: a rewritten function's generated body (kept as `_orig`) runs
    only if some source file names that `_orig` symbol, and the trace no longer makes anything a root (the trace is
    of the original program, which the rewrites bypass). Roots: the fixed entries, stubs, data words, every address
    in src/game outside comments and bindings, the rewrites whose `_orig` is named, and entries with no body here."""
    fn_entries = set(funcs)
    name_to_addr = {}
    if os.path.exists(names_path):
        for line in open(names_path):
            parts = line.split(" ", 2)
            if len(parts) >= 2 and not line.startswith("#"):
                try:
                    name_to_addr[parts[1]] = int(parts[0], 16) & PHYS
                except ValueError:
                    pass
    used_orig = set()
    for root, _d, files in os.walk(src_root):
        for f in files:
            if f.endswith((".cpp", ".h")):
                for m in re.finditer(r"\b(\w+)_orig\b", open(os.path.join(root, f), errors="ignore").read()):
                    n = m.group(1)
                    mm = re.fullmatch(r"F_([0-9a-fA-F]{8})", n)
                    a = int(mm.group(1), 16) & PHYS if mm else name_to_addr.get(n)
                    if a is not None:
                        used_orig.add(a)
    refs, cut = {}, set()
    covered = set()
    for e, fn in funcs.items():
        vals, pool = body_words(code, fn)
        refs[e] = vals
        for a in fn.insns:
            covered.update((a, a + 1))
        for a in pool:
            covered.update(range(a, a + 4))
        if e in rewrites and e not in used_orig:
            cut.add(e)   # the rewrite replaces it and never calls the original
    base = 0x0C010000
    data_refs = set()
    for o in range(0, len(exe) - 3, 4):
        a = base + o
        if a in covered or a + 2 in covered:
            continue
        v = struct.unpack_from("<I", exe, o)[0] & PHYS
        if v in fn_entries:
            data_refs.add(v)
    game_refs = set()
    for root, _d, files in os.walk(game_src):
        for f in files:
            if f.endswith((".cpp", ".h")):
                text = open(os.path.join(root, f), errors="ignore").read()
                text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
                text = re.sub(r"//[^\n]*", "", text)
                text = re.sub(r"^VS2_GAME_FUNCTION\w*\(.*$", "", text, flags=re.M)
                for m in re.finditer(r"0[xX]([0-9A-Fa-f]{8})\b", text):
                    v = int(m.group(1), 16) & PHYS
                    if v in fn_entries:
                        game_refs.add(v)
    stubs = set()
    for a in sorted(fn_entries):
        if all((a + 4 * i) in fn_entries for i in range(3)):
            stubs.update((a, a + 4, a + 8))
    # the IP.BIN / BIOS area below the game's own code is entered from code outside this image's graph
    low = {e for e in fn_entries if e < 0x0C010000}
    roots = ({0x0C010000, 0x0C020000} | stubs | data_refs | game_refs | used_orig | low) & fn_entries
    live, work = set(roots), list(roots)
    while work:
        e = work.pop()
        if e in cut and e not in used_orig:
            continue   # reached only as an address; its replaced body does not run
        fn = funcs[e]
        nxt = set(fn.calls) | refs[e]
        for ts in fn.dyn.values():
            nxt.update(t & PHYS for t in ts)
        for t in nxt:
            if t in fn_entries and t not in live:
                live.add(t)
                work.append(t)
    # a rewrite's body does not run, but the function itself must still exist for callers that reach it by address
    dead = sorted(fn_entries - live)
    with open(out_path, "w") as o:
        o.write("# functions not reachable in the program as it runs now (rewrites bypass originals); address insns\n")
        for e in dead:
            o.write(f"{e:08x} {len(funcs[e].insns)}\n")
    ins = lambda s: sum(len(funcs[e].insns) for e in s)
    print(f"rewritten (original body unused) {len(cut)}  `_orig` named in src: {len(used_orig)}")
    print(f"reachable now            {len(live)}  ({ins(live)} instructions)")
    print(f"unreachable now          {len(dead)}  ({ins(dead)} instructions)  -> {out_path}")
    return dead

