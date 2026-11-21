"""SH-4 instruction decoder / disassembler (little-endian, 16-bit opcodes).

Shared by the analysis tools and the static recompiler.  `decode(op)` returns
(mnemonic, fields) where fields is a dict with any of n, m, i (imm), d (disp).
"""
import struct

# (pattern, mnemonic, operand-format). Pattern letters: n m i d = field bits.
TABLE = [
    ("0000000000001001", "nop", ""),
    ("0000000000001011", "rts", ""),
    ("0000000000001000", "clrt", ""),
    ("0000000000011000", "sett", ""),
    ("0000000000101000", "clrmac", ""),
    ("0000000001001000", "clrs", ""),
    ("0000000001011000", "sets", ""),
    ("0000000000011001", "div0u", ""),
    ("0000000000011011", "sleep", ""),
    ("0000000000101011", "rte", ""),
    ("0000000000111000", "ldtlb", ""),
    ("0000nnnn00000010", "stc_sr", "Rn"),
    ("0000nnnn00010010", "stc_gbr", "Rn"),
    ("0000nnnn00100010", "stc_vbr", "Rn"),
    ("0000nnnn00110010", "stc_ssr", "Rn"),
    ("0000nnnn01000010", "stc_spc", "Rn"),
    ("0000nnnn00111010", "stc_sgr", "Rn"),
    ("0000nnnn11111010", "stc_dbr", "Rn"),
    ("0000nnnn1mmm0010", "stc_bank", "Rm_BANK,Rn"),
    ("0000nnnn00000011", "bsrf", "Rn"),
    ("0000nnnn00100011", "braf", "Rn"),
    ("0000nnnn10000011", "pref", "@Rn"),
    ("0000nnnn10010011", "ocbi", "@Rn"),
    ("0000nnnn10100011", "ocbp", "@Rn"),
    ("0000nnnn10110011", "ocbwb", "@Rn"),
    ("0000nnnn11000011", "movca", "R0,@Rn"),
    ("0000nnnnmmmm0100", "movb_s0", "Rm,@(R0,Rn)"),
    ("0000nnnnmmmm0101", "movw_s0", "Rm,@(R0,Rn)"),
    ("0000nnnnmmmm0110", "movl_s0", "Rm,@(R0,Rn)"),
    ("0000nnnnmmmm0111", "mull", "Rm,Rn"),
    ("0000nnnn00001010", "sts_mach", "Rn"),
    ("0000nnnn00011010", "sts_macl", "Rn"),
    ("0000nnnn00101010", "sts_pr", "Rn"),
    ("0000nnnn01011010", "sts_fpul", "Rn"),
    ("0000nnnn01101010", "sts_fpscr", "Rn"),
    ("0000nnnn00101001", "movt", "Rn"),
    ("0000nnnnmmmm1100", "movb_l0", "@(R0,Rm),Rn"),
    ("0000nnnnmmmm1101", "movw_l0", "@(R0,Rm),Rn"),
    ("0000nnnnmmmm1110", "movl_l0", "@(R0,Rm),Rn"),
    ("0000nnnnmmmm1111", "macl_", "@Rm+,@Rn+"),
    ("0001nnnnmmmmdddd", "movl_s4", "Rm,@(d4,Rn)"),
    ("0010nnnnmmmm0000", "movb_s", "Rm,@Rn"),
    ("0010nnnnmmmm0001", "movw_s", "Rm,@Rn"),
    ("0010nnnnmmmm0010", "movl_s", "Rm,@Rn"),
    ("0010nnnnmmmm0100", "movb_m", "Rm,@-Rn"),
    ("0010nnnnmmmm0101", "movw_m", "Rm,@-Rn"),
    ("0010nnnnmmmm0110", "movl_m", "Rm,@-Rn"),
    ("0010nnnnmmmm0111", "div0s", "Rm,Rn"),
    ("0010nnnnmmmm1000", "tst", "Rm,Rn"),
    ("0010nnnnmmmm1001", "and", "Rm,Rn"),
    ("0010nnnnmmmm1010", "xor", "Rm,Rn"),
    ("0010nnnnmmmm1011", "or", "Rm,Rn"),
    ("0010nnnnmmmm1100", "cmpstr", "Rm,Rn"),
    ("0010nnnnmmmm1101", "xtrct", "Rm,Rn"),
    ("0010nnnnmmmm1110", "muluw", "Rm,Rn"),
    ("0010nnnnmmmm1111", "mulsw", "Rm,Rn"),
    ("0011nnnnmmmm0000", "cmpeq", "Rm,Rn"),
    ("0011nnnnmmmm0010", "cmphs", "Rm,Rn"),
    ("0011nnnnmmmm0011", "cmpge", "Rm,Rn"),
    ("0011nnnnmmmm0100", "div1", "Rm,Rn"),
    ("0011nnnnmmmm0101", "dmulu", "Rm,Rn"),
    ("0011nnnnmmmm0110", "cmphi", "Rm,Rn"),
    ("0011nnnnmmmm0111", "cmpgt", "Rm,Rn"),
    ("0011nnnnmmmm1000", "sub", "Rm,Rn"),
    ("0011nnnnmmmm1010", "subc", "Rm,Rn"),
    ("0011nnnnmmmm1011", "subv", "Rm,Rn"),
    ("0011nnnnmmmm1100", "add", "Rm,Rn"),
    ("0011nnnnmmmm1101", "dmuls", "Rm,Rn"),
    ("0011nnnnmmmm1110", "addc", "Rm,Rn"),
    ("0011nnnnmmmm1111", "addv", "Rm,Rn"),
    ("0100nnnn00000000", "shll", "Rn"),
    ("0100nnnn00000001", "shlr", "Rn"),
    ("0100nnnn00000010", "stsl_mach", "@-Rn"),
    ("0100nnnn00000011", "stcl_sr", "@-Rn"),
    ("0100nnnn00000100", "rotl", "Rn"),
    ("0100nnnn00000101", "rotr", "Rn"),
    ("0100nnnn00000110", "ldsl_mach", "@Rn+"),
    ("0100nnnn00000111", "ldcl_sr", "@Rn+"),
    ("0100nnnn00001000", "shll2", "Rn"),
    ("0100nnnn00001001", "shlr2", "Rn"),
    ("0100nnnn00001010", "lds_mach", "Rn"),
    ("0100nnnn00001011", "jsr", "@Rn"),
    ("0100nnnn00001110", "ldc_sr", "Rn"),
    ("0100nnnn00010000", "dt", "Rn"),
    ("0100nnnn00010001", "cmppz", "Rn"),
    ("0100nnnn00010010", "stsl_macl", "@-Rn"),
    ("0100nnnn00010011", "stcl_gbr", "@-Rn"),
    ("0100nnnn00010101", "cmppl", "Rn"),
    ("0100nnnn00010110", "ldsl_macl", "@Rn+"),
    ("0100nnnn00010111", "ldcl_gbr", "@Rn+"),
    ("0100nnnn00011000", "shll8", "Rn"),
    ("0100nnnn00011001", "shlr8", "Rn"),
    ("0100nnnn00011010", "lds_macl", "Rn"),
    ("0100nnnn00011011", "tas", "@Rn"),
    ("0100nnnn00011110", "ldc_gbr", "Rn"),
    ("0100nnnn00100000", "shal", "Rn"),
    ("0100nnnn00100001", "shar", "Rn"),
    ("0100nnnn00100010", "stsl_pr", "@-Rn"),
    ("0100nnnn00100011", "stcl_vbr", "@-Rn"),
    ("0100nnnn00100100", "rotcl", "Rn"),
    ("0100nnnn00100101", "rotcr", "Rn"),
    ("0100nnnn00100110", "ldsl_pr", "@Rn+"),
    ("0100nnnn00100111", "ldcl_vbr", "@Rn+"),
    ("0100nnnn00101000", "shll16", "Rn"),
    ("0100nnnn00101001", "shlr16", "Rn"),
    ("0100nnnn00101010", "lds_pr", "Rn"),
    ("0100nnnn00101011", "jmp", "@Rn"),
    ("0100nnnn00101110", "ldc_vbr", "Rn"),
    ("0100nnnn00110010", "stcl_sgr", "@-Rn"),
    ("0100nnnn00110011", "stcl_ssr", "@-Rn"),
    ("0100nnnn00110111", "ldcl_ssr", "@Rn+"),
    ("0100nnnn00111110", "ldc_ssr", "Rn"),
    ("0100nnnn01000011", "stcl_spc", "@-Rn"),
    ("0100nnnn01000111", "ldcl_spc", "@Rn+"),
    ("0100nnnn01001110", "ldc_spc", "Rn"),
    ("0100nnnn01010010", "stsl_fpul", "@-Rn"),
    ("0100nnnn01010110", "ldsl_fpul", "@Rn+"),
    ("0100nnnn01011010", "lds_fpul", "Rn"),
    ("0100nnnn01100010", "stsl_fpscr", "@-Rn"),
    ("0100nnnn01100110", "ldsl_fpscr", "@Rn+"),
    ("0100nnnn01101010", "lds_fpscr", "Rn"),
    ("0100nnnn11110010", "stcl_dbr", "@-Rn"),
    ("0100nnnn11110110", "ldcl_dbr", "@Rn+"),
    ("0100nnnn11111010", "ldc_dbr", "Rn"),
    ("0100nnnn1mmm0011", "stcl_bank", "Rm_BANK,@-Rn"),
    ("0100nnnn1mmm0111", "ldcl_bank", "@Rn+,Rm_BANK"),
    ("0100nnnn1mmm1110", "ldc_bank", "Rn,Rm_BANK"),
    ("0100nnnnmmmm1100", "shad", "Rm,Rn"),
    ("0100nnnnmmmm1101", "shld", "Rm,Rn"),
    ("0100nnnnmmmm1111", "macw", "@Rm+,@Rn+"),
    ("0101nnnnmmmmdddd", "movl_l4", "@(d4,Rm),Rn"),
    ("0110nnnnmmmm0000", "movb_l", "@Rm,Rn"),
    ("0110nnnnmmmm0001", "movw_l", "@Rm,Rn"),
    ("0110nnnnmmmm0010", "movl_l", "@Rm,Rn"),
    ("0110nnnnmmmm0011", "mov", "Rm,Rn"),
    ("0110nnnnmmmm0100", "movb_p", "@Rm+,Rn"),
    ("0110nnnnmmmm0101", "movw_p", "@Rm+,Rn"),
    ("0110nnnnmmmm0110", "movl_p", "@Rm+,Rn"),
    ("0110nnnnmmmm0111", "not", "Rm,Rn"),
    ("0110nnnnmmmm1000", "swapb", "Rm,Rn"),
    ("0110nnnnmmmm1001", "swapw", "Rm,Rn"),
    ("0110nnnnmmmm1010", "negc", "Rm,Rn"),
    ("0110nnnnmmmm1011", "neg", "Rm,Rn"),
    ("0110nnnnmmmm1100", "extub", "Rm,Rn"),
    ("0110nnnnmmmm1101", "extuw", "Rm,Rn"),
    ("0110nnnnmmmm1110", "extsb", "Rm,Rn"),
    ("0110nnnnmmmm1111", "extsw", "Rm,Rn"),
    ("0111nnnniiiiiiii", "addi", "#i,Rn"),
    ("10000000nnnndddd", "movb_s0d", "R0,@(d,Rn)"),
    ("10000001nnnndddd", "movw_s0d", "R0,@(d2,Rn)"),
    ("10000100mmmmdddd", "movb_l0d", "@(d,Rm),R0"),
    ("10000101mmmmdddd", "movw_l0d", "@(d2,Rm),R0"),
    ("10001000iiiiiiii", "cmpeqi", "#i,R0"),
    ("10001001dddddddd", "bt", "b8"),
    ("10001011dddddddd", "bf", "b8"),
    ("10001101dddddddd", "bts", "b8"),
    ("10001111dddddddd", "bfs", "b8"),
    ("1001nnnndddddddd", "movw_pc", "@(pc2),Rn"),
    ("1010dddddddddddd", "bra", "b12"),
    ("1011dddddddddddd", "bsr", "b12"),
    ("11000000dddddddd", "movb_sg", "R0,@(d,GBR)"),
    ("11000001dddddddd", "movw_sg", "R0,@(d2,GBR)"),
    ("11000010dddddddd", "movl_sg", "R0,@(d4,GBR)"),
    ("11000011iiiiiiii", "trapa", "#u"),
    ("11000100dddddddd", "movb_lg", "@(d,GBR),R0"),
    ("11000101dddddddd", "movw_lg", "@(d2,GBR),R0"),
    ("11000110dddddddd", "movl_lg", "@(d4,GBR),R0"),
    ("11000111dddddddd", "mova", "@(pc4),R0"),
    ("11001000iiiiiiii", "tsti", "#u,R0"),
    ("11001001iiiiiiii", "andi", "#u,R0"),
    ("11001010iiiiiiii", "xori", "#u,R0"),
    ("11001011iiiiiiii", "ori", "#u,R0"),
    ("11001100iiiiiiii", "tstb", "#u,@(R0,GBR)"),
    ("11001101iiiiiiii", "andb", "#u,@(R0,GBR)"),
    ("11001110iiiiiiii", "xorb", "#u,@(R0,GBR)"),
    ("11001111iiiiiiii", "orb", "#u,@(R0,GBR)"),
    ("1101nnnndddddddd", "movl_pc", "@(pc4),Rn"),
    ("1110nnnniiiiiiii", "movi", "#i,Rn"),
    # FPU
    ("1111nnnnmmmm0000", "fadd", "FRm,FRn"),
    ("1111nnnnmmmm0001", "fsub", "FRm,FRn"),
    ("1111nnnnmmmm0010", "fmul", "FRm,FRn"),
    ("1111nnnnmmmm0011", "fdiv", "FRm,FRn"),
    ("1111nnnnmmmm0100", "fcmpeq", "FRm,FRn"),
    ("1111nnnnmmmm0101", "fcmpgt", "FRm,FRn"),
    ("1111nnnnmmmm0110", "fmov_l0", "@(R0,Rm),FRn"),
    ("1111nnnnmmmm0111", "fmov_s0", "FRm,@(R0,Rn)"),
    ("1111nnnnmmmm1000", "fmov_l", "@Rm,FRn"),
    ("1111nnnnmmmm1001", "fmov_p", "@Rm+,FRn"),
    ("1111nnnnmmmm1010", "fmov_s", "FRm,@Rn"),
    ("1111nnnnmmmm1011", "fmov_m", "FRm,@-Rn"),
    ("1111nnnnmmmm1100", "fmov", "FRm,FRn"),
    ("1111nnnnmmmm1110", "fmac", "FR0,FRm,FRn"),
    ("1111nnnn00001101", "fsts", "FPUL,FRn"),
    ("1111nnnn00011101", "flds", "FRn,FPUL"),
    ("1111nnnn00101101", "float", "FPUL,FRn"),
    ("1111nnnn00111101", "ftrc", "FRn,FPUL"),
    ("1111nnnn01001101", "fneg", "FRn"),
    ("1111nnnn01011101", "fabs", "FRn"),
    ("1111nnnn01101101", "fsqrt", "FRn"),
    ("1111nnnn01111101", "fsrra", "FRn"),
    ("1111nnnn10001101", "fldi0", "FRn"),
    ("1111nnnn10011101", "fldi1", "FRn"),
    ("1111nnnn10101101", "fcnvsd", "FPUL,DRn"),
    ("1111nnnn10111101", "fcnvds", "DRn,FPUL"),
    ("1111nnnn11101101", "fipr", "FVm,FVn"),
    ("1111nn0111111101", "ftrv", "XMTRX,FVn"),
    ("1111nnn011111101", "fsca", "FPUL,DRn"),
    ("1111101111111101", "frchg", ""),
    ("1111001111111101", "fschg", ""),
]

_COMPILED = []
for pat, mn, fmt in TABLE:
    mask = val = 0
    fields = {}
    for bit, ch in enumerate(pat):
        sh = 15 - bit
        if ch in "01":
            mask |= 1 << sh
            val |= int(ch) << sh
        else:
            fields.setdefault(ch, []).append(sh)
    fl = {k: (min(v), len(v)) for k, v in fields.items()}
    _COMPILED.append((mask, val, mn, fmt, fl))
# More specific patterns (more fixed bits) must win.
_COMPILED.sort(key=lambda e: -bin(e[0]).count("1"))

_CACHE = {}


def decode(op):
    r = _CACHE.get(op)
    if r is not None:
        return r
    for mask, val, mn, fmt, fl in _COMPILED:
        if op & mask == val:
            f = {}
            for k, (lo, ln) in fl.items():
                f[k] = (op >> lo) & ((1 << ln) - 1)
            if mn == "fipr":
                f["n"], f["m"] = (op >> 10) & 3, (op >> 8) & 3
            elif mn == "ftrv":
                f["n"] = (op >> 10) & 3
            elif mn == "fsca":
                f["n"] = (op >> 9) & 7
            r = (mn, f)
            break
    else:
        r = ("unknown", {})
    _CACHE[op] = r
    return r


def sext(v, bits):
    s = 1 << (bits - 1)
    return (v & (s - 1)) - (v & s)


BRANCHES = {"bt", "bf", "bts", "bfs", "bra", "bsr", "jmp", "jsr", "braf", "bsrf", "rts", "rte"}
DELAYED = {"bts", "bfs", "bra", "bsr", "jmp", "jsr", "braf", "bsrf", "rts", "rte"}


def branch_target(pc, mn, f):
    if mn in ("bt", "bf", "bts", "bfs"):
        return (pc + 4 + sext(f["d"], 8) * 2) & 0xFFFFFFFF
    if mn in ("bra", "bsr"):
        return (pc + 4 + sext(f["d"], 12) * 2) & 0xFFFFFFFF
    return None


def pc_literal_addr(pc, mn, f):
    if mn == "movl_pc" or mn == "mova":
        return ((pc & ~3) + 4 + f["d"] * 4) & 0xFFFFFFFF
    if mn == "movw_pc":
        return (pc + 4 + f["d"] * 2) & 0xFFFFFFFF
    return None


class Image:
    """Address-space view of code: list of (vaddr, bytes)."""

    def __init__(self, segs):
        self.segs = segs

    def _find(self, a):
        a &= 0x1FFFFFFF
        for base, data in self.segs:
            b = base & 0x1FFFFFFF
            if b <= a < b + len(data):
                return data, a - b
        return None, None

    def u16(self, a):
        d, o = self._find(a)
        if d is None or o + 2 > len(d):
            return None
        return struct.unpack_from("<H", d, o)[0]

    def u32(self, a):
        d, o = self._find(a)
        if d is None or o + 4 > len(d):
            return None
        return struct.unpack_from("<I", d, o)[0]

    def contains(self, a):
        return self._find(a)[0] is not None


def fmt_insn(img, pc, op):
    mn, f = decode(op)
    s = mn
    n, m = f.get("n"), f.get("m")
    parts = []
    if n is not None:
        parts.append(f"n={n}")
    if m is not None:
        parts.append(f"m={m}")
    if "i" in f:
        parts.append(f"#{sext(f['i'], 8)}" if mn in ("addi", "movi", "cmpeqi") else f"#0x{f['i']:x}")
    t = branch_target(pc, mn, f)
    if t is not None:
        parts.append(f"-> {t:08x}")
    elif "d" in f:
        parts.append(f"d={f['d']}")
    la = pc_literal_addr(pc, mn, f)
    if la is not None:
        if mn == "movl_pc":
            v = img.u32(la)
            parts.append(f"[{la:08x}]={v:08x}" if v is not None else f"[{la:08x}]")
        elif mn == "movw_pc":
            v = img.u16(la)
            parts.append(f"[{la:08x}]={sext(v,16) & 0xFFFFFFFF:08x}" if v is not None else f"[{la:08x}]")
        else:
            parts.append(f"={la:08x}")
    return f"{s:10s} " + " ".join(parts)


def vs2_image(path):
    data = open(path, "rb").read()
    # Stage-2 runs at 0x0C004000 (copied from file 0x100..0x4000); the rest at 0x0C010000.
    return Image([(0x0C004000, data[0x100:0x4000]), (0x0C010000, data)])


if __name__ == "__main__":
    import sys
    img = vs2_image(sys.argv[1])
    a = int(sys.argv[2], 16)
    cnt = int(sys.argv[3]) if len(sys.argv) > 3 else 40
    for _ in range(cnt):
        op = img.u16(a)
        if op is None:
            break
        print(f"{a:08x}: {op:04x}  {fmt_insn(img, a, op)}")
        a += 2


# ---------------------------------------------------------------------------
# Real SH-4 assembly text (for comments in generated code)
ASM_NAME = {
    "stc_sr": "stc", "stc_gbr": "stc", "stc_vbr": "stc", "stc_ssr": "stc", "stc_spc": "stc", "stc_sgr": "stc",
    "stc_dbr": "stc", "stc_bank": "stc", "movca": "movca.l", "movb_s0": "mov.b", "movw_s0": "mov.w", "movl_s0": "mov.l",
    "mull": "mul.l", "sts_mach": "sts", "sts_macl": "sts", "sts_pr": "sts", "sts_fpul": "sts", "sts_fpscr": "sts",
    "movb_l0": "mov.b", "movw_l0": "mov.w", "movl_l0": "mov.l", "macl_": "mac.l", "movl_s4": "mov.l", "movb_s": "mov.b",
    "movw_s": "mov.w", "movl_s": "mov.l", "movb_m": "mov.b", "movw_m": "mov.w", "movl_m": "mov.l", "cmpstr": "cmp/str",
    "muluw": "mulu.w", "mulsw": "muls.w", "cmpeq": "cmp/eq", "cmphs": "cmp/hs", "cmpge": "cmp/ge", "cmphi": "cmp/hi",
    "cmpgt": "cmp/gt", "dmulu": "dmulu.l", "dmuls": "dmuls.l", "cmppz": "cmp/pz", "cmppl": "cmp/pl", "tas": "tas.b",
    "macw": "mac.w", "movl_l4": "mov.l", "movb_l": "mov.b", "movw_l": "mov.w", "movl_l": "mov.l", "movb_p": "mov.b",
    "movw_p": "mov.w", "movl_p": "mov.l", "swapb": "swap.b", "swapw": "swap.w", "extub": "extu.b", "extuw": "extu.w",
    "extsb": "exts.b", "extsw": "exts.w", "addi": "add", "movb_s0d": "mov.b", "movw_s0d": "mov.w", "movb_l0d": "mov.b",
    "movw_l0d": "mov.w", "cmpeqi": "cmp/eq", "bts": "bt/s", "bfs": "bf/s", "movw_pc": "mov.w", "movb_sg": "mov.b",
    "movw_sg": "mov.w", "movl_sg": "mov.l", "movb_lg": "mov.b", "movw_lg": "mov.w", "movl_lg": "mov.l", "tsti": "tst",
    "andi": "and", "xori": "xor", "ori": "or", "tstb": "tst.b", "andb": "and.b", "xorb": "xor.b", "orb": "or.b",
    "movl_pc": "mov.l", "movi": "mov", "fcmpeq": "fcmp/eq", "fcmpgt": "fcmp/gt", "fmov_l0": "fmov.s", "fmov_s0": "fmov.s",
    "fmov_l": "fmov.s", "fmov_p": "fmov.s", "fmov_s": "fmov.s", "fmov_m": "fmov.s",
}
_OPERAND = {
    "stc_sr": "sr,Rn", "stc_gbr": "gbr,Rn", "stc_vbr": "vbr,Rn", "stc_ssr": "ssr,Rn", "stc_spc": "spc,Rn",
    "stc_sgr": "sgr,Rn", "stc_dbr": "dbr,Rn", "sts_mach": "mach,Rn", "sts_macl": "macl,Rn", "sts_pr": "pr,Rn",
    "sts_fpul": "fpul,Rn", "sts_fpscr": "fpscr,Rn",
}


def asm_text(pc, op):
    """Render one instruction in standard SH-4 assembler syntax."""
    mn, f = decode(op)
    if mn == "unknown":
        return f".word 0x{op:04x}"
    fmt = next(fm for _, m, fm in TABLE if m == mn)
    fmt = _OPERAND.get(mn, fmt)
    name = ASM_NAME.get(mn, mn.split("_")[0] if "_" in mn and mn.split("_")[0] in ("ldc", "lds", "ldcl", "ldsl", "stcl", "stsl") else mn)
    if name.startswith(("ldcl", "ldsl", "stcl", "stsl")):
        name = name[:3] + ".l"
        reg = mn.split("_", 1)[1]
        fmt = (f"@Rn+,{reg}" if mn.startswith("ld") else f"{reg},@-Rn") if reg != "bank" else fmt
    elif name in ("ldc", "lds"):
        reg = mn.split("_", 1)[1]
        fmt = f"Rn,{reg}" if reg != "bank" else fmt
    s = fmt
    n, m = f.get("n"), f.get("m")
    rep = {"Rm_BANK": f"r{m}_bank", "FRm": f"fr{m}", "FRn": f"fr{n}", "DRn": f"dr{n}", "FVm": f"fv{m}", "FVn": f"fv{n}",
           "Rm": f"r{m}", "Rn": f"r{n}", "R0": "r0", "GBR": "gbr"}
    for k in sorted(rep, key=len, reverse=True):
        if k in s and rep[k] is not None:
            s = s.replace(k, rep[k])
    if "i" in f:
        s = s.replace("#i", f"#{sext(f['i'], 8)}").replace("#u", f"#0x{f['i']:x}")
    if "d" in f:
        d = f["d"]
        s = s.replace("d4,", f"{d * 4},").replace("d2,", f"{d * 2},").replace("(d,", f"({d},")
        t = branch_target(pc, mn, f)
        if t is not None:
            s = f"0x{t:08x}"
        la = pc_literal_addr(pc, mn, f)
        if la is not None:
            s = s.replace("@(pc4)", f"@(0x{la:08x})").replace("@(pc2)", f"@(0x{la:08x})")
    return f"{name} {s}".strip()
