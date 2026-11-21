"""Static recompiler for the AICA's ARM7 sound driver (SNDDRV.BIN) -> C++.

The driver calls functions with `stmdb sp!,{pc}; b f` and returns through stack
pops, and nests interrupts, so instead of mapping ARM calls onto host calls
every word-aligned address gets a precompiled basic block:

    uint32_t AB_xxxxxx(Arm* a)   // runs the block, returns the next PC

A dispatch loop (src/hw/aica.cpp) chains blocks through a table indexed by
PC/4. Every possible entry exists, so there are no coverage misses.

usage: armrecomp.py <SNDDRV.BIN> <out.cpp>
"""
import struct
import sys

MAX_BLOCK = 24
COND = ["a->z", "!a->z", "a->c", "!a->c", "a->n", "!a->n", "a->v", "!a->v",
        "(a->c && !a->z)", "(!a->c || a->z)", "(a->n == a->v)", "(a->n != a->v)",
        "(!a->z && a->n == a->v)", "(a->z || a->n != a->v)", None, "0"]


def R(n, addr, regshift=False):
    if n == 15:
        return f"0x{(addr + (12 if regshift else 8)) & 0xFFFFFFFF:08x}u"
    return f"a->r[{n}]"


def shifter(ins, addr):
    """Return (C expression for operand2, needs_carry_expr) using variable `co` for carry-out."""
    if ins & (1 << 25):
        imm, rot = ins & 0xFF, ((ins >> 8) & 0xF) * 2
        v = ((imm >> rot) | (imm << (32 - rot))) & 0xFFFFFFFF if rot else imm
        co = f"co = {v >> 31}u;" if rot else ""
        return f"0x{v:08x}u", co
    rm, typ = ins & 0xF, (ins >> 5) & 3
    if ins & 0x10:   # register-specified shift
        rs = (ins >> 8) & 0xF
        return f"arm_shr(a, {R(rm, addr, True)}, {typ}, {R(rs, addr, True)} & 0xFF, &co)", ""
    amt = (ins >> 7) & 0x1F
    if typ == 0 and amt == 0:
        return R(rm, addr), ""
    return f"arm_shi(a, {R(rm, addr)}, {typ}, {amt}, &co)", ""


def emit_dp(ins, addr):
    op, s = (ins >> 21) & 0xF, (ins >> 20) & 1
    rn, rd = (ins >> 16) & 0xF, (ins >> 12) & 0xF
    op2, co_init = shifter(ins, addr)
    regshift = not (ins & (1 << 25)) and (ins & 0x10)
    n = R(rn, addr, regshift)
    L = ["uint32_t co = a->c;", co_init, f"uint32_t o2 = {op2};", f"uint32_t rn = {n}; (void)rn;"]
    logic = {0: "rn & o2", 1: "rn ^ o2", 8: "rn & o2", 9: "rn ^ o2", 12: "rn | o2", 13: "o2", 14: "rn & ~o2", 15: "~o2"}
    if op in logic:
        L.append(f"uint32_t res = {logic[op]};")
        if s:
            L.append("a->n = res >> 31; a->z = res == 0; a->c = co;")
    else:
        if op in (2, 10):     # SUB, CMP
            L.append("uint32_t res = rn - o2;")
            fl = "a->c = rn >= o2; a->v = ((rn ^ o2) & (rn ^ res)) >> 31;"
        elif op == 3:         # RSB
            L.append("uint32_t res = o2 - rn;")
            fl = "a->c = o2 >= rn; a->v = ((o2 ^ rn) & (o2 ^ res)) >> 31;"
        elif op in (4, 11):   # ADD, CMN
            L.append("uint64_t w = (uint64_t)rn + o2; uint32_t res = (uint32_t)w;")
            fl = "a->c = (uint32_t)(w >> 32); a->v = (~(rn ^ o2) & (rn ^ res)) >> 31;"
        elif op == 5:         # ADC
            L.append("uint64_t w = (uint64_t)rn + o2 + a->c; uint32_t res = (uint32_t)w;")
            fl = "a->c = (uint32_t)(w >> 32); a->v = (~(rn ^ o2) & (rn ^ res)) >> 31;"
        elif op == 6:         # SBC
            L.append("uint32_t bw = !a->c; uint32_t res = rn - o2 - bw;")
            fl = "a->c = (uint64_t)rn >= (uint64_t)o2 + bw; a->v = ((rn ^ o2) & (rn ^ res)) >> 31;"
        else:                 # RSC
            L.append("uint32_t bw = !a->c; uint32_t res = o2 - rn - bw;")
            fl = "a->c = (uint64_t)o2 >= (uint64_t)rn + bw; a->v = ((o2 ^ rn) & (o2 ^ res)) >> 31;"
        if s:
            L.append("a->n = res >> 31; a->z = res == 0; " + fl)
    ends = False
    if op not in (8, 9, 10, 11):
        if rd == 15:
            if s:
                L.append("arm_set_cpsr(a, a->spsr);")
            L.append("return res & ~3u;")
            ends = True
        else:
            L.append(f"a->r[{rd}] = res;")
    return " ".join(x for x in L if x), ends


def emit_mul(ins, addr):
    rd, rn, rs, rm = (ins >> 16) & 0xF, (ins >> 12) & 0xF, (ins >> 8) & 0xF, ins & 0xF
    s = (ins >> 20) & 1
    if (ins >> 23) & 1:   # long multiply
        sign, acc = (ins >> 22) & 1, (ins >> 21) & 1
        lo, hi = rn, rd
        if sign:
            m = f"(uint64_t)((int64_t)(int32_t)a->r[{rm}] * (int64_t)(int32_t)a->r[{rs}])"
        else:
            m = f"((uint64_t)a->r[{rm}] * (uint64_t)a->r[{rs}])"
        if acc:
            m = f"({m} + (((uint64_t)a->r[{hi}] << 32) | a->r[{lo}]))"
        c = f"uint64_t p = {m}; a->r[{lo}] = (uint32_t)p; a->r[{hi}] = (uint32_t)(p >> 32);"
        if s:
            c += " a->n = (uint32_t)(p >> 63); a->z = p == 0;"
        return c
    acc = (ins >> 21) & 1
    c = f"uint32_t res = a->r[{rm}] * a->r[{rs}]" + (f" + a->r[{rn}];" if acc else ";") + f" a->r[{rd}] = res;"
    if s:
        c += " a->n = res >> 31; a->z = res == 0;"
    return c


def emit_sdt(ins, addr):
    p, u, b, w, l = (ins >> 24) & 1, (ins >> 23) & 1, (ins >> 22) & 1, (ins >> 21) & 1, (ins >> 20) & 1
    rn, rd = (ins >> 16) & 0xF, (ins >> 12) & 0xF
    if ins & (1 << 25):
        rm, typ, amt = ins & 0xF, (ins >> 5) & 3, (ins >> 7) & 0x1F
        off = R(rm, addr) if (typ == 0 and amt == 0) else f"arm_shi(a, {R(rm, addr)}, {typ}, {amt}, &co)"
    else:
        off = f"{ins & 0xFFF}u"
    sign = "+" if u else "-"
    L = ["uint32_t co = a->c; (void)co;", f"uint32_t base = {R(rn, addr)};", f"uint32_t off = {off};",
         f"uint32_t ea = {'base ' + sign + ' off' if p else 'base'};"]
    wb = (not p) or w
    ends = False
    if l:
        L.append(f"uint32_t val = {'arm_rd8(ea)' if b else 'arm_rd32r(ea)'};")
        if wb and rn != 15:
            L.append(f"a->r[{rn}] = base {sign} off;")
        if rd == 15:
            L.append("return val & ~3u;")
            ends = True
        else:
            L.append(f"a->r[{rd}] = val;")
    else:
        src = f"0x{addr + 12:08x}u" if rd == 15 else f"a->r[{rd}]"
        L.append(f"{'arm_wr8(ea, (uint8_t)' + src + ')' if b else 'arm_wr32(ea & ~3u, ' + src + ')'};")
        if wb and rn != 15:
            L.append(f"a->r[{rn}] = base {sign} off;")
    return " ".join(L), ends


def emit_half(ins, addr):
    p, u, imm, w, l = (ins >> 24) & 1, (ins >> 23) & 1, (ins >> 22) & 1, (ins >> 21) & 1, (ins >> 20) & 1
    rn, rd, sh = (ins >> 16) & 0xF, (ins >> 12) & 0xF, (ins >> 5) & 3
    off = f"{((ins >> 4) & 0xF0) | (ins & 0xF)}u" if imm else R(ins & 0xF, addr)
    sign = "+" if u else "-"
    L = [f"uint32_t base = {R(rn, addr)};", f"uint32_t off = {off};",
         f"uint32_t ea = {'base ' + sign + ' off' if p else 'base'};"]
    wb = (not p) or w
    if l:
        ld = {1: "arm_rd16(ea)", 2: "(uint32_t)(int32_t)(int8_t)arm_rd8(ea)", 3: "(uint32_t)(int32_t)(int16_t)arm_rd16(ea)"}[sh]
        L.append(f"uint32_t val = {ld};")
        if wb:
            L.append(f"a->r[{rn}] = base {sign} off;")
        L.append(f"a->r[{rd}] = val;")
    else:
        L.append(f"arm_wr16(ea, (uint16_t){R(rd, addr)});")
        if wb:
            L.append(f"a->r[{rn}] = base {sign} off;")
    return " ".join(L), (l and rd == 15)


def emit_bdt(ins, addr):
    p, u, s, w, l = (ins >> 24) & 1, (ins >> 23) & 1, (ins >> 22) & 1, (ins >> 21) & 1, (ins >> 20) & 1
    rn, lst = (ins >> 16) & 0xF, ins & 0xFFFF
    regs = [i for i in range(16) if lst & (1 << i)]
    n = len(regs)
    if u:
        start = "base + 4" if p else "base"
    else:
        start = f"base - {4 * n}" if p else f"base - {4 * n - 4}"
    L = [f"uint32_t base = a->r[{rn}];", f"uint32_t ea = {start};"]
    newbase = f"base + {4 * n}" if u else f"base - {4 * n}"
    ends = False
    if l:
        if w:
            L.append(f"a->r[{rn}] = {newbase};")
        user = s and 15 not in regs
        for r in regs:
            if r == 15:
                L.append("uint32_t npc = arm_rd32(ea);")
            elif user:
                L.append(f"arm_set_user_reg(a, {r}, arm_rd32(ea));")
            else:
                L.append(f"a->r[{r}] = arm_rd32(ea);")
            L.append("ea += 4;")
        if 15 in regs:
            if s:
                L.append("arm_set_cpsr(a, a->spsr);")
            L.append("return npc & ~3u;")
            ends = True
    else:
        for r in regs:
            if r == 15:
                v = f"0x{addr + 12:08x}u"
            elif s:
                v = f"arm_get_user_reg(a, {r})"
            elif r == rn:
                v = "base"
            else:
                v = f"a->r[{r}]"
            L.append(f"arm_wr32(ea, {v}); ea += 4;")
        if w:
            L.append(f"a->r[{rn}] = {newbase};")
    return " ".join(L), ends


def emit(ins, addr):
    """Return (C statement, ends_block, static_next_or_None)."""
    cond = ins >> 28
    c = COND[cond]
    body, ends = None, False
    if (ins & 0x0E000000) == 0x0A000000:       # B / BL
        off = ins & 0xFFFFFF
        if off & 0x800000:
            off -= 1 << 24
        tgt = (addr + 8 + off * 4) & 0xFFFFFFFF
        body = (f"a->r[14] = 0x{addr + 4:08x}u; " if ins & (1 << 24) else "") + f"return 0x{tgt:08x}u;"
        ends = True
    elif (ins & 0x0FFFFFF0) == 0x012FFF10:     # BX (ARMv4T; no Thumb on this core)
        body = f"return a->r[{ins & 0xF}] & ~3u;"
        ends = True
    elif (ins & 0x0FC000F0) == 0x00000090 or (ins & 0x0F8000F0) == 0x00800090:
        body = emit_mul(ins, addr)
    elif (ins & 0x0FB00FF0) == 0x01000090:     # SWP / SWPB
        rn, rd, rm = (ins >> 16) & 0xF, (ins >> 12) & 0xF, ins & 0xF
        if ins & (1 << 22):
            body = f"uint32_t ad = a->r[{rn}]; uint32_t t = arm_rd8(ad); arm_wr8(ad, (uint8_t)a->r[{rm}]); a->r[{rd}] = t;"
        else:
            body = f"uint32_t ad = a->r[{rn}]; uint32_t t = arm_rd32r(ad); arm_wr32(ad & ~3u, a->r[{rm}]); a->r[{rd}] = t;"
    elif (ins & 0x0E000090) == 0x00000090 and (ins & 0x60):
        body, ends = emit_half(ins, addr)
    elif (ins & 0x0FBF0FFF) == 0x010F0000:     # MRS
        rd = (ins >> 12) & 0xF
        body = f"a->r[{rd}] = {'a->spsr' if ins & (1 << 22) else 'arm_get_cpsr(a)'};"
    elif (ins & 0x0DB0F000) == 0x0120F000:     # MSR
        if ins & (1 << 25):
            imm, rot = ins & 0xFF, ((ins >> 8) & 0xF) * 2
            v = ((imm >> rot) | (imm << (32 - rot))) & 0xFFFFFFFF if rot else imm
            src = f"0x{v:08x}u"
        else:
            src = f"a->r[{ins & 0xF}]"
        mask = 0
        if ins & (1 << 16): mask |= 0x000000FF
        if ins & (1 << 17): mask |= 0x0000FF00
        if ins & (1 << 18): mask |= 0x00FF0000
        if ins & (1 << 19): mask |= 0xFF000000
        if ins & (1 << 22):
            body = f"a->spsr = (a->spsr & ~0x{mask:08x}u) | ({src} & 0x{mask:08x}u);"
        else:
            body = f"arm_msr_cpsr(a, {src}, 0x{mask:08x}u);"
    elif (ins & 0x0C000000) == 0x00000000:
        body, ends = emit_dp(ins, addr)
    elif (ins & 0x0E000010) == 0x06000010:     # undefined
        body, ends = f"return arm_undefined(a, 0x{addr:08x}u);", True
    elif (ins & 0x0C000000) == 0x04000000:
        body, ends = emit_sdt(ins, addr)
    elif (ins & 0x0E000000) == 0x08000000:
        body, ends = emit_bdt(ins, addr)
    elif (ins & 0x0F000000) == 0x0F000000:     # SWI
        body, ends = f"return arm_swi(a, 0x{addr:08x}u);", True
    else:                                      # coprocessor: none on this core
        body, ends = f"return arm_undefined(a, 0x{addr:08x}u);", True
    if c is None:
        return body, ends
    if c == "0":
        return "", False
    # conditional: an ending instruction only ends the block when taken
    return f"if ({c}) {{ {body} }}", False


def main():
    code = open(sys.argv[1], "rb").read()
    outdir = sys.argv[2]
    import os
    os.makedirs(outdir, exist_ok=True)
    nwords = len(code) // 4
    nparts = 16
    per = (nwords + nparts - 1) // nparts
    hdr = ["// GENERATED by recomp/armrecomp.py from SNDDRV.BIN - do not edit", '#include "arm.h"',
           "#pragma GCC diagnostic ignored \"-Wunused-variable\"", "namespace vs2 {"]
    for part in range(nparts):
        L = list(hdr)
        for wi in range(part * per, min(nwords, (part + 1) * per)):
            addr = wi * 4
            L.append(f"uint32_t AB_{addr:06x}(Arm* a) {{")
            n, a2, stmts, ends = 0, addr, [], False
            while True:
                ins = struct.unpack_from("<I", code, a2)[0]
                body, ends = emit(ins, a2)
                if body:
                    stmts.append(f"  {{ {body} }}")
                n += 1
                a2 += 4
                if ends or n >= MAX_BLOCK or a2 >= len(code):
                    break
            L.append(f"  a->budget -= {n};")
            L.extend(stmts)
            if not ends:
                L.append(f"  return 0x{a2:08x}u;")
            L.append("}")
        L.append("}")
        open(os.path.join(outdir, f"arm_part{part:02d}.cpp"), "w").write("\n".join(L) + "\n")
    T = list(hdr)
    T += [f"uint32_t AB_{wi * 4:06x}(Arm* a);" for wi in range(nwords)]
    T.append(f"const unsigned g_armBlockCount = {nwords};")
    T.append("ArmBlock const g_armBlocks[] = {")
    T += [f"  AB_{wi * 4:06x}," for wi in range(nwords)]
    T.append("};")
    T.append(f"const uint32_t g_armImageSize = {len(code)};")
    T.append("const uint8_t g_armImage[] = {")
    for i in range(0, len(code), 32):
        T.append("  " + ",".join(str(b) for b in code[i:i + 32]) + ",")
    T.append("};")
    T.append("}")
    open(os.path.join(outdir, "arm_table.cpp"), "w").write("\n".join(T) + "\n")
    print(f"armrecomp: {nwords} block entries -> {outdir}")


if __name__ == "__main__":
    main()
