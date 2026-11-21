"""Single source of truth for SH-4 instruction semantics, as C statements.

`emit(mn, f, pc)` returns C code for a non-branch instruction. Field values in
`f` and `pc` may be ints (static recompiler: constants get folded) or C
identifiers (generated interpreter: decoded at run time). Branches are handled
by each backend, because their control flow differs.
"""

R = "c->r[{}]".format
FR = "c->fr.f[{}]".format
FU = "c->fr.u[{}]".format


# Instructions whose behaviour depends on FPSCR.SZ (64-bit transfer mode).
SZ_DEPENDENT = {"fmov_l0", "fmov_s0", "fmov_l", "fmov_p", "fmov_s", "fmov_m", "fmov"}


def emit(mn, f, pc, reg=None, static_fpu=False):
    """reg(n) names general register n (default: the context field c->r[n]).

    static_fpu (static recompiler): FPSCR.PR is 0 everywhere (the game never
    enables double precision; set_fpscr enforces it at run time), so only the
    single-precision form is emitted; FPSCR.SZ is read from the function-local
    mirror `fsz` instead of memory.
    """
    R = reg or (lambda k: f"c->r[{k}]")
    n = f.get("n")
    m = f.get("m")
    i = f.get("i")
    d = f.get("d")
    rn, rm = (R(n) if n is not None else None), (R(m) if m is not None else None)
    r0 = R(0)
    const = isinstance(pc, int)
    # readable constants when fields are known (static recompiler)
    def simm(v):
        if v is None: return ""
        return str((v & 0x7F) - (v & 0x80)) if isinstance(v, int) else f"SX8({v})"
    def lit4():
        if d is None: return ""
        return f"0x{((pc & ~3) + 4 + d * 4) & 0xFFFFFFFF:08x}u" if const else f"((({pc}) & ~3u) + 4 + ({d}) * 4)"
    def lit2():
        if d is None: return ""
        return f"0x{(pc + 4 + d * 2) & 0xFFFFFFFF:08x}u" if const else f"(({pc}) + 4 + ({d}) * 2)"
    def disp(scale):
        if d is None: return ""
        return str(d * scale) if isinstance(d, int) else (f"({d}) * {scale}" if scale != 1 else f"({d})")
    PR = "(c->fpscr & FPSCR_PR)"
    SZ = "(fsz)" if static_fpu else "(c->fpscr & FPSCR_SZ)"
    T = {
        "nop": "",
        "clrt": "c->t = 0;",
        "sett": "c->t = 1;",
        "clrmac": "c->mach = c->macl = 0;",
        "clrs": "c->s = 0;",
        "sets": "c->s = 1;",
        "div0u": "c->m = c->q = c->t = 0;",
        "sleep": "sh4_sleep(c);",
        "ldtlb": "",
        "stc_sr": f"{rn} = get_sr(c);",
        "stc_gbr": f"{rn} = c->gbr;",
        "stc_vbr": f"{rn} = c->vbr;",
        "stc_ssr": f"{rn} = c->ssr;",
        "stc_spc": f"{rn} = c->spc;",
        "stc_sgr": f"{rn} = c->sgr;",
        "stc_dbr": f"{rn} = c->dbr;",
        "stc_bank": f"{rn} = c->rbank[{m}];",
        "pref": f"mem_pref({rn});",
        "ocbi": "", "ocbp": "", "ocbwb": "",
        "movca": f"W32({rn}, {r0});",
        "movb_s0": f"W8({rn} + {r0}, (uint8_t){rm});",
        "movw_s0": f"W16({rn} + {r0}, (uint16_t){rm});",
        "movl_s0": f"W32({rn} + {r0}, {rm});",
        "mull": f"c->macl = {rn} * {rm};",
        "sts_mach": f"{rn} = c->mach;",
        "sts_macl": f"{rn} = c->macl;",
        "sts_pr": f"{rn} = c->pr;",
        "sts_fpul": f"{rn} = c->fpul;",
        "sts_fpscr": f"{rn} = c->fpscr;",
        "movt": f"{rn} = c->t;",
        "movb_l0": f"{rn} = SX8(R8({R(m)} + {r0}));",
        "movw_l0": f"{rn} = SX16(R16({R(m)} + {r0}));",
        "movl_l0": f"{rn} = R32({R(m)} + {r0});",
        "macl_": f"op_macl(c, {rn}, {rm});",
        "movl_s4": f"W32({rn} + {disp(4)}, {rm});",
        "movb_s": f"W8({rn}, (uint8_t){rm});",
        "movw_s": f"W16({rn}, (uint16_t){rm});",
        "movl_s": f"W32({rn}, {rm});",
        "movb_m": f"{{ uint32_t a = {rn} - 1; W8(a, (uint8_t){rm}); {rn} = a; }}",
        "movw_m": f"{{ uint32_t a = {rn} - 2; W16(a, (uint16_t){rm}); {rn} = a; }}",
        "movl_m": f"{{ uint32_t a = {rn} - 4; W32(a, {rm}); {rn} = a; }}",
        "div0s": f"c->q = {rn} >> 31; c->m = {rm} >> 31; c->t = c->q ^ c->m;",
        "tst": f"c->t = ({rn} & {rm}) == 0;",
        "and": f"{rn} &= {rm};",
        "xor": f"{rn} ^= {rm};",
        "or": f"{rn} |= {rm};",
        "cmpstr": f"c->t = op_cmpstr({rn}, {rm});",
        "xtrct": f"{rn} = ({rn} >> 16) | ({rm} << 16);",
        "muluw": f"c->macl = (uint32_t)(uint16_t){rn} * (uint32_t)(uint16_t){rm};",
        "mulsw": f"c->macl = (uint32_t)((int32_t)(int16_t){rn} * (int32_t)(int16_t){rm});",
        "cmpeq": f"c->t = {rn} == {rm};",
        "cmphs": f"c->t = {rn} >= {rm};",
        "cmpge": f"c->t = (int32_t){rn} >= (int32_t){rm};",
        "cmphi": f"c->t = {rn} > {rm};",
        "cmpgt": f"c->t = (int32_t){rn} > (int32_t){rm};",
        "div1": f"op_div1(c, {rn}, {rm});",
        "dmulu": f"{{ uint64_t p = (uint64_t){rn} * (uint64_t){rm}; c->mach = (uint32_t)(p >> 32); c->macl = (uint32_t)p; }}",
        "dmuls": f"{{ int64_t p = (int64_t)(int32_t){rn} * (int64_t)(int32_t){rm}; c->mach = (uint32_t)((uint64_t)p >> 32); c->macl = (uint32_t)p; }}",
        "sub": f"{rn} -= {rm};",
        "add": f"{rn} += {rm};",
        "subc": f"{{ uint32_t t1 = {rn} - {rm}, t0 = {rn}; {rn} = t1 - c->t; c->t = (t0 < t1) | (t1 < {rn}); }}",
        "addc": f"{{ uint32_t t1 = {rn} + {rm}, t0 = {rn}; {rn} = t1 + c->t; c->t = (t0 > t1) | (t1 > {rn}); }}",
        "subv": f"{{ int64_t r = (int64_t)(int32_t){rn} - (int32_t){rm}; {rn} = (uint32_t)r; c->t = r != (int32_t)r; }}",
        "addv": f"{{ int64_t r = (int64_t)(int32_t){rn} + (int32_t){rm}; {rn} = (uint32_t)r; c->t = r != (int32_t)r; }}",
        "shll": f"c->t = {rn} >> 31; {rn} <<= 1;",
        "shal": f"c->t = {rn} >> 31; {rn} <<= 1;",
        "shlr": f"c->t = {rn} & 1; {rn} >>= 1;",
        "shar": f"c->t = {rn} & 1; {rn} = (uint32_t)((int32_t){rn} >> 1);",
        "rotl": f"c->t = {rn} >> 31; {rn} = ({rn} << 1) | c->t;",
        "rotr": f"c->t = {rn} & 1; {rn} = ({rn} >> 1) | (c->t << 31);",
        "rotcl": f"{{ uint32_t x = {rn} >> 31; {rn} = ({rn} << 1) | c->t; c->t = x; }}",
        "rotcr": f"{{ uint32_t x = {rn} & 1; {rn} = ({rn} >> 1) | (c->t << 31); c->t = x; }}",
        "shll2": f"{rn} <<= 2;", "shlr2": f"{rn} >>= 2;",
        "shll8": f"{rn} <<= 8;", "shlr8": f"{rn} >>= 8;",
        "shll16": f"{rn} <<= 16;", "shlr16": f"{rn} >>= 16;",
        "dt": f"{rn} -= 1; c->t = {rn} == 0;",
        "cmppz": f"c->t = (int32_t){rn} >= 0;",
        "cmppl": f"c->t = (int32_t){rn} > 0;",
        "tas": f"{{ uint32_t a = {rn}; uint8_t v = R8(a); c->t = v == 0; W8(a, v | 0x80); }}",
        "stsl_mach": f"{rn} -= 4; W32({rn}, c->mach);",
        "stsl_macl": f"{rn} -= 4; W32({rn}, c->macl);",
        "stsl_pr": f"{rn} -= 4; W32({rn}, c->pr);",
        "stsl_fpul": f"{rn} -= 4; W32({rn}, c->fpul);",
        "stsl_fpscr": f"{rn} -= 4; W32({rn}, c->fpscr);",
        "stcl_sr": f"{rn} -= 4; W32({rn}, get_sr(c));",
        "stcl_gbr": f"{rn} -= 4; W32({rn}, c->gbr);",
        "stcl_vbr": f"{rn} -= 4; W32({rn}, c->vbr);",
        "stcl_ssr": f"{rn} -= 4; W32({rn}, c->ssr);",
        "stcl_spc": f"{rn} -= 4; W32({rn}, c->spc);",
        "stcl_sgr": f"{rn} -= 4; W32({rn}, c->sgr);",
        "stcl_dbr": f"{rn} -= 4; W32({rn}, c->dbr);",
        "stcl_bank": f"{rn} -= 4; W32({rn}, c->rbank[{m}]);",
        "ldsl_mach": f"c->mach = R32({rn}); {rn} += 4;",
        "ldsl_macl": f"c->macl = R32({rn}); {rn} += 4;",
        "ldsl_pr": f"c->pr = R32({rn}); {rn} += 4;",
        "ldsl_fpul": f"c->fpul = R32({rn}); {rn} += 4;",
        "ldsl_fpscr": f"{{ uint32_t v = R32({rn}); {rn} += 4; set_fpscr(c, v); }}",
        "ldcl_sr": f"{{ uint32_t v = R32({rn}); {rn} += 4; set_sr(c, v); }}",
        "ldcl_gbr": f"c->gbr = R32({rn}); {rn} += 4;",
        "ldcl_vbr": f"c->vbr = R32({rn}); {rn} += 4;",
        "ldcl_ssr": f"c->ssr = R32({rn}); {rn} += 4;",
        "ldcl_spc": f"c->spc = R32({rn}); {rn} += 4;",
        "ldcl_dbr": f"c->dbr = R32({rn}); {rn} += 4;",
        "ldcl_bank": f"c->rbank[{m}] = R32({rn}); {rn} += 4;",
        "lds_mach": f"c->mach = {rn};",
        "lds_macl": f"c->macl = {rn};",
        "lds_pr": f"c->pr = {rn};",
        "lds_fpul": f"c->fpul = {rn};",
        "lds_fpscr": f"set_fpscr(c, {rn});",
        "ldc_sr": f"set_sr(c, {rn});",
        "ldc_gbr": f"c->gbr = {rn};",
        "ldc_vbr": f"c->vbr = {rn};",
        "ldc_ssr": f"c->ssr = {rn};",
        "ldc_spc": f"c->spc = {rn};",
        "ldc_dbr": f"c->dbr = {rn};",
        "ldc_bank": f"c->rbank[{m}] = {rn};",
        "shad": f"{rn} = op_shad({rn}, {rm});",
        "shld": f"{rn} = op_shld({rn}, {rm});",
        "macw": f"op_macw(c, {rn}, {rm});",
        "movl_l4": f"{rn} = R32({rm} + {disp(4)});",
        "movb_l": f"{rn} = SX8(R8({rm}));",
        "movw_l": f"{rn} = SX16(R16({rm}));",
        "movl_l": f"{rn} = R32({rm});",
        "mov": f"{rn} = {rm};",
        "movb_p": f"{{ uint32_t v = SX8(R8({rm})); {rm} += 1; {rn} = v; }}",
        "movw_p": f"{{ uint32_t v = SX16(R16({rm})); {rm} += 2; {rn} = v; }}",
        "movl_p": f"{{ uint32_t v = R32({rm}); {rm} += 4; {rn} = v; }}",
        "not": f"{rn} = ~{rm};",
        "swapb": f"{rn} = ({rm} & 0xFFFF0000u) | (({rm} & 0xFFu) << 8) | (({rm} >> 8) & 0xFFu);",
        "swapw": f"{rn} = ({rm} >> 16) | ({rm} << 16);",
        "negc": f"{{ uint32_t t1 = 0u - {rm}; {rn} = t1 - c->t; c->t = (0u < t1) | (t1 < {rn}); }}",
        "neg": f"{rn} = 0u - {rm};",
        "extub": f"{rn} = (uint8_t){rm};",
        "extuw": f"{rn} = (uint16_t){rm};",
        "extsb": f"{rn} = SX8({rm});",
        "extsw": f"{rn} = SX16({rm});",
        "addi": f"{rn} += {simm(i)};",
        "movb_s0d": f"W8({rn} + {disp(1)}, (uint8_t){r0});",
        "movw_s0d": f"W16({rn} + {disp(2)}, (uint16_t){r0});",
        "movb_l0d": f"{r0} = SX8(R8({R(m)} + {disp(1)}));",
        "movw_l0d": f"{r0} = SX16(R16({R(m)} + {disp(2)}));",
        "cmpeqi": f"c->t = {r0} == (uint32_t){simm(i)};",
        "movw_pc": f"{rn} = SX16(R16({lit2()}));",
        "movb_sg": f"W8(c->gbr + {disp(1)}, (uint8_t){r0});",
        "movw_sg": f"W16(c->gbr + {disp(2)}, (uint16_t){r0});",
        "movl_sg": f"W32(c->gbr + {disp(4)}, {r0});",
        "movb_lg": f"{r0} = SX8(R8(c->gbr + {disp(1)}));",
        "movw_lg": f"{r0} = SX16(R16(c->gbr + {disp(2)}));",
        "movl_lg": f"{r0} = R32(c->gbr + {disp(4)});",
        "mova": f"{r0} = {lit4()};",
        "tsti": f"c->t = ({r0} & ({i})) == 0;",
        "andi": f"{r0} &= ({i});",
        "xori": f"{r0} ^= ({i});",
        "ori": f"{r0} |= ({i});",
        "tstb": f"c->t = (R8(c->gbr + {r0}) & ({i})) == 0;",
        "andb": f"{{ uint32_t a = c->gbr + {r0}; W8(a, R8(a) & ({i})); }}",
        "xorb": f"{{ uint32_t a = c->gbr + {r0}; W8(a, R8(a) ^ ({i})); }}",
        "orb": f"{{ uint32_t a = c->gbr + {r0}; W8(a, R8(a) | ({i})); }}",
        "movl_pc": f"{rn} = R32({lit4()});",
        "movi": f"{rn} = {simm(i)};",
        "trapa": f"sh4_trapa(c, {i}, {pc});",
        # ---- FPU ----
        "fadd": f"if {PR} set_dr(c, ({n}) & 14, get_dr(c, ({n}) & 14) + get_dr(c, ({m}) & 14)); else {FR(n)} += {FR(m)};",
        "fsub": f"if {PR} set_dr(c, ({n}) & 14, get_dr(c, ({n}) & 14) - get_dr(c, ({m}) & 14)); else {FR(n)} -= {FR(m)};",
        "fmul": f"if {PR} set_dr(c, ({n}) & 14, get_dr(c, ({n}) & 14) * get_dr(c, ({m}) & 14)); else {FR(n)} *= {FR(m)};",
        "fdiv": f"if {PR} set_dr(c, ({n}) & 14, get_dr(c, ({n}) & 14) / get_dr(c, ({m}) & 14)); else {FR(n)} /= {FR(m)};",
        "fcmpeq": f"if {PR} c->t = get_dr(c, ({n}) & 14) == get_dr(c, ({m}) & 14); else c->t = {FR(n)} == {FR(m)};",
        "fcmpgt": f"if {PR} c->t = get_dr(c, ({n}) & 14) > get_dr(c, ({m}) & 14); else c->t = {FR(n)} > {FR(m)};",
        "fmov_l0": f"if {SZ} {{ uint32_t a = {R(m)} + {r0}; uint32_t* p = dpair(c, {n}); p[0] = R32(a); p[1] = R32(a + 4); }} else {FU(n)} = R32({R(m)} + {r0});",
        "fmov_s0": f"if {SZ} {{ uint32_t a = {R(n)} + {r0}; uint32_t* p = dpair(c, {m}); W32(a, p[0]); W32(a + 4, p[1]); }} else W32({R(n)} + {r0}, {FU(m)});",
        "fmov_l": f"if {SZ} {{ uint32_t a = {R(m)}; uint32_t* p = dpair(c, {n}); p[0] = R32(a); p[1] = R32(a + 4); }} else {FU(n)} = R32({R(m)});",
        "fmov_p": f"if {SZ} {{ uint32_t a = {R(m)}; uint32_t* p = dpair(c, {n}); p[0] = R32(a); p[1] = R32(a + 4); {R(m)} += 8; }} else {{ {FU(n)} = R32({R(m)}); {R(m)} += 4; }}",
        "fmov_s": f"if {SZ} {{ uint32_t a = {R(n)}; uint32_t* p = dpair(c, {m}); W32(a, p[0]); W32(a + 4, p[1]); }} else W32({R(n)}, {FU(m)});",
        "fmov_m": f"if {SZ} {{ uint32_t a = {R(n)} - 8; uint32_t* p = dpair(c, {m}); W32(a, p[0]); W32(a + 4, p[1]); {R(n)} = a; }} else {{ uint32_t a = {R(n)} - 4; W32(a, {FU(m)}); {R(n)} = a; }}",
        "fmov": f"if {SZ} {{ uint32_t* s = dpair(c, {m}); uint32_t* t = dpair(c, {n}); uint32_t a = s[0], b = s[1]; t[0] = a; t[1] = b; }} else {FU(n)} = {FU(m)};",
        "fmac": f"{FR(n)} = {FR(0)} * {FR(m)} + {FR(n)};",
        "fsts": f"{FU(n)} = c->fpul;",
        "flds": f"c->fpul = {FU(n)};",
        "float": f"if {PR} set_dr(c, ({n}) & 14, (double)(int32_t)c->fpul); else {FR(n)} = (float)(int32_t)c->fpul;",
        "ftrc": f"if {PR} c->fpul = op_ftrc_d(get_dr(c, ({n}) & 14)); else c->fpul = op_ftrc({FR(n)});",
        "fneg": f"if {PR} {FU(f'({n}) & 14')} ^= 0x80000000u; else {FU(n)} ^= 0x80000000u;",
        "fabs": f"if {PR} {FU(f'({n}) & 14')} &= 0x7FFFFFFFu; else {FU(n)} &= 0x7FFFFFFFu;",
        "fsqrt": f"if {PR} set_dr(c, ({n}) & 14, std::sqrt(get_dr(c, ({n}) & 14))); else {FR(n)} = std::sqrt({FR(n)});",
        "fsrra": f"{FR(n)} = 1.0f / std::sqrt({FR(n)});",
        "fldi0": f"{FU(n)} = 0;",
        "fldi1": f"{FU(n)} = 0x3F800000u;",
        "fcnvsd": f"{{ float x; std::memcpy(&x, &c->fpul, 4); set_dr(c, ({n}) & 14, (double)x); }}",
        "fcnvds": f"{{ float x = (float)get_dr(c, ({n}) & 14); std::memcpy(&c->fpul, &x, 4); }}",
        "fipr": f"op_fipr(c, {n}, {m});",
        "ftrv": f"op_ftrv(c, {n});",
        "fsca": f"op_fsca(c, ({n}) * 2);",
        "frchg": "set_fpscr(c, c->fpscr ^ FPSCR_FR);",
        "fschg": "c->fpscr ^= FPSCR_SZ;",
    }
    if mn not in T:
        raise KeyError(mn)
    code = T[mn]
    if static_fpu:
        if code.startswith(f"if {PR} "):
            code = code.split("; else ", 1)[1]          # single precision only
        if mn == "fschg":
            code += " fsz ^= FPSCR_SZ;"
        elif mn in ("lds_fpscr", "ldsl_fpscr"):
            code += " fsz = c->fpscr & FPSCR_SZ;"
    return code


# Instructions whose semantics `emit` does not cover (control transfer).
CONTROL = {"bt", "bf", "bts", "bfs", "bra", "bsr", "jmp", "jsr", "braf", "bsrf", "rts", "rte"}
