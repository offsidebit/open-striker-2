// The SH-4 instruction set: how to recognise each instruction, and what it does to the CPU state. (The program
// counter, branches and the instructions around them are the business of original.cpp, which includes this file.)
enum MnId : uint8_t {
  MN_unknown = 0,
  MN_nop = 1,
  MN_rts = 2,
  MN_clrt = 3,
  MN_sett = 4,
  MN_clrmac = 5,
  MN_clrs = 6,
  MN_sets = 7,
  MN_div0u = 8,
  MN_sleep = 9,
  MN_rte = 10,
  MN_ldtlb = 11,
  MN_stc_sr = 12,
  MN_stc_gbr = 13,
  MN_stc_vbr = 14,
  MN_stc_ssr = 15,
  MN_stc_spc = 16,
  MN_stc_sgr = 17,
  MN_stc_dbr = 18,
  MN_stc_bank = 19,
  MN_bsrf = 20,
  MN_braf = 21,
  MN_pref = 22,
  MN_ocbi = 23,
  MN_ocbp = 24,
  MN_ocbwb = 25,
  MN_movca = 26,
  MN_movb_s0 = 27,
  MN_movw_s0 = 28,
  MN_movl_s0 = 29,
  MN_mull = 30,
  MN_sts_mach = 31,
  MN_sts_macl = 32,
  MN_sts_pr = 33,
  MN_sts_fpul = 34,
  MN_sts_fpscr = 35,
  MN_movt = 36,
  MN_movb_l0 = 37,
  MN_movw_l0 = 38,
  MN_movl_l0 = 39,
  MN_macl_ = 40,
  MN_movl_s4 = 41,
  MN_movb_s = 42,
  MN_movw_s = 43,
  MN_movl_s = 44,
  MN_movb_m = 45,
  MN_movw_m = 46,
  MN_movl_m = 47,
  MN_div0s = 48,
  MN_tst = 49,
  MN_and = 50,
  MN_xor = 51,
  MN_or = 52,
  MN_cmpstr = 53,
  MN_xtrct = 54,
  MN_muluw = 55,
  MN_mulsw = 56,
  MN_cmpeq = 57,
  MN_cmphs = 58,
  MN_cmpge = 59,
  MN_div1 = 60,
  MN_dmulu = 61,
  MN_cmphi = 62,
  MN_cmpgt = 63,
  MN_sub = 64,
  MN_subc = 65,
  MN_subv = 66,
  MN_add = 67,
  MN_dmuls = 68,
  MN_addc = 69,
  MN_addv = 70,
  MN_shll = 71,
  MN_shlr = 72,
  MN_stsl_mach = 73,
  MN_stcl_sr = 74,
  MN_rotl = 75,
  MN_rotr = 76,
  MN_ldsl_mach = 77,
  MN_ldcl_sr = 78,
  MN_shll2 = 79,
  MN_shlr2 = 80,
  MN_lds_mach = 81,
  MN_jsr = 82,
  MN_ldc_sr = 83,
  MN_dt = 84,
  MN_cmppz = 85,
  MN_stsl_macl = 86,
  MN_stcl_gbr = 87,
  MN_cmppl = 88,
  MN_ldsl_macl = 89,
  MN_ldcl_gbr = 90,
  MN_shll8 = 91,
  MN_shlr8 = 92,
  MN_lds_macl = 93,
  MN_tas = 94,
  MN_ldc_gbr = 95,
  MN_shal = 96,
  MN_shar = 97,
  MN_stsl_pr = 98,
  MN_stcl_vbr = 99,
  MN_rotcl = 100,
  MN_rotcr = 101,
  MN_ldsl_pr = 102,
  MN_ldcl_vbr = 103,
  MN_shll16 = 104,
  MN_shlr16 = 105,
  MN_lds_pr = 106,
  MN_jmp = 107,
  MN_ldc_vbr = 108,
  MN_stcl_sgr = 109,
  MN_stcl_ssr = 110,
  MN_ldcl_ssr = 111,
  MN_ldc_ssr = 112,
  MN_stcl_spc = 113,
  MN_ldcl_spc = 114,
  MN_ldc_spc = 115,
  MN_stsl_fpul = 116,
  MN_ldsl_fpul = 117,
  MN_lds_fpul = 118,
  MN_stsl_fpscr = 119,
  MN_ldsl_fpscr = 120,
  MN_lds_fpscr = 121,
  MN_stcl_dbr = 122,
  MN_ldcl_dbr = 123,
  MN_ldc_dbr = 124,
  MN_stcl_bank = 125,
  MN_ldcl_bank = 126,
  MN_ldc_bank = 127,
  MN_shad = 128,
  MN_shld = 129,
  MN_macw = 130,
  MN_movl_l4 = 131,
  MN_movb_l = 132,
  MN_movw_l = 133,
  MN_movl_l = 134,
  MN_mov = 135,
  MN_movb_p = 136,
  MN_movw_p = 137,
  MN_movl_p = 138,
  MN_not = 139,
  MN_swapb = 140,
  MN_swapw = 141,
  MN_negc = 142,
  MN_neg = 143,
  MN_extub = 144,
  MN_extuw = 145,
  MN_extsb = 146,
  MN_extsw = 147,
  MN_addi = 148,
  MN_movb_s0d = 149,
  MN_movw_s0d = 150,
  MN_movb_l0d = 151,
  MN_movw_l0d = 152,
  MN_cmpeqi = 153,
  MN_bt = 154,
  MN_bf = 155,
  MN_bts = 156,
  MN_bfs = 157,
  MN_movw_pc = 158,
  MN_bra = 159,
  MN_bsr = 160,
  MN_movb_sg = 161,
  MN_movw_sg = 162,
  MN_movl_sg = 163,
  MN_trapa = 164,
  MN_movb_lg = 165,
  MN_movw_lg = 166,
  MN_movl_lg = 167,
  MN_mova = 168,
  MN_tsti = 169,
  MN_andi = 170,
  MN_xori = 171,
  MN_ori = 172,
  MN_tstb = 173,
  MN_andb = 174,
  MN_xorb = 175,
  MN_orb = 176,
  MN_movl_pc = 177,
  MN_movi = 178,
  MN_fadd = 179,
  MN_fsub = 180,
  MN_fmul = 181,
  MN_fdiv = 182,
  MN_fcmpeq = 183,
  MN_fcmpgt = 184,
  MN_fmov_l0 = 185,
  MN_fmov_s0 = 186,
  MN_fmov_l = 187,
  MN_fmov_p = 188,
  MN_fmov_s = 189,
  MN_fmov_m = 190,
  MN_fmov = 191,
  MN_fmac = 192,
  MN_fsts = 193,
  MN_flds = 194,
  MN_float = 195,
  MN_ftrc = 196,
  MN_fneg = 197,
  MN_fabs = 198,
  MN_fsqrt = 199,
  MN_fsrra = 200,
  MN_fldi0 = 201,
  MN_fldi1 = 202,
  MN_fcnvsd = 203,
  MN_fcnvds = 204,
  MN_fipr = 205,
  MN_ftrv = 206,
  MN_fsca = 207,
  MN_frchg = 208,
  MN_fschg = 209,
};
static const char* const kMnNames[] = {"unknown", "nop", "rts", "clrt", "sett", "clrmac", "clrs", "sets", "div0u", "sleep", "rte", "ldtlb", "stc_sr", "stc_gbr", "stc_vbr", "stc_ssr", "stc_spc", "stc_sgr", "stc_dbr", "stc_bank", "bsrf", "braf", "pref", "ocbi", "ocbp", "ocbwb", "movca", "movb_s0", "movw_s0", "movl_s0", "mull", "sts_mach", "sts_macl", "sts_pr", "sts_fpul", "sts_fpscr", "movt", "movb_l0", "movw_l0", "movl_l0", "macl_", "movl_s4", "movb_s", "movw_s", "movl_s", "movb_m", "movw_m", "movl_m", "div0s", "tst", "and", "xor", "or", "cmpstr", "xtrct", "muluw", "mulsw", "cmpeq", "cmphs", "cmpge", "div1", "dmulu", "cmphi", "cmpgt", "sub", "subc", "subv", "add", "dmuls", "addc", "addv", "shll", "shlr", "stsl_mach", "stcl_sr", "rotl", "rotr", "ldsl_mach", "ldcl_sr", "shll2", "shlr2", "lds_mach", "jsr", "ldc_sr", "dt", "cmppz", "stsl_macl", "stcl_gbr", "cmppl", "ldsl_macl", "ldcl_gbr", "shll8", "shlr8", "lds_macl", "tas", "ldc_gbr", "shal", "shar", "stsl_pr", "stcl_vbr", "rotcl", "rotcr", "ldsl_pr", "ldcl_vbr", "shll16", "shlr16", "lds_pr", "jmp", "ldc_vbr", "stcl_sgr", "stcl_ssr", "ldcl_ssr", "ldc_ssr", "stcl_spc", "ldcl_spc", "ldc_spc", "stsl_fpul", "ldsl_fpul", "lds_fpul", "stsl_fpscr", "ldsl_fpscr", "lds_fpscr", "stcl_dbr", "ldcl_dbr", "ldc_dbr", "stcl_bank", "ldcl_bank", "ldc_bank", "shad", "shld", "macw", "movl_l4", "movb_l", "movw_l", "movl_l", "mov", "movb_p", "movw_p", "movl_p", "not", "swapb", "swapw", "negc", "neg", "extub", "extuw", "extsb", "extsw", "addi", "movb_s0d", "movw_s0d", "movb_l0d", "movw_l0d", "cmpeqi", "bt", "bf", "bts", "bfs", "movw_pc", "bra", "bsr", "movb_sg", "movw_sg", "movl_sg", "trapa", "movb_lg", "movw_lg", "movl_lg", "mova", "tsti", "andi", "xori", "ori", "tstb", "andb", "xorb", "orb", "movl_pc", "movi", "fadd", "fsub", "fmul", "fdiv", "fcmpeq", "fcmpgt", "fmov_l0", "fmov_s0", "fmov_l", "fmov_p", "fmov_s", "fmov_m", "fmov", "fmac", "fsts", "flds", "float", "ftrc", "fneg", "fabs", "fsqrt", "fsrra", "fldi0", "fldi1", "fcnvsd", "fcnvds", "fipr", "ftrv", "fsca", "frchg", "fschg"};
struct Pat { uint16_t mask, val; uint8_t id; };
static const Pat kPats[] = {
  {0xffff, 0x0009, MN_nop},
  {0xffff, 0x000b, MN_rts},
  {0xffff, 0x0008, MN_clrt},
  {0xffff, 0x0018, MN_sett},
  {0xffff, 0x0028, MN_clrmac},
  {0xffff, 0x0048, MN_clrs},
  {0xffff, 0x0058, MN_sets},
  {0xffff, 0x0019, MN_div0u},
  {0xffff, 0x001b, MN_sleep},
  {0xffff, 0x002b, MN_rte},
  {0xffff, 0x0038, MN_ldtlb},
  {0xffff, 0xfbfd, MN_frchg},
  {0xffff, 0xf3fd, MN_fschg},
  {0xf3ff, 0xf1fd, MN_ftrv},
  {0xf1ff, 0xf0fd, MN_fsca},
  {0xf0ff, 0x0002, MN_stc_sr},
  {0xf0ff, 0x0012, MN_stc_gbr},
  {0xf0ff, 0x0022, MN_stc_vbr},
  {0xf0ff, 0x0032, MN_stc_ssr},
  {0xf0ff, 0x0042, MN_stc_spc},
  {0xf0ff, 0x003a, MN_stc_sgr},
  {0xf0ff, 0x00fa, MN_stc_dbr},
  {0xf0ff, 0x0003, MN_bsrf},
  {0xf0ff, 0x0023, MN_braf},
  {0xf0ff, 0x0083, MN_pref},
  {0xf0ff, 0x0093, MN_ocbi},
  {0xf0ff, 0x00a3, MN_ocbp},
  {0xf0ff, 0x00b3, MN_ocbwb},
  {0xf0ff, 0x00c3, MN_movca},
  {0xf0ff, 0x000a, MN_sts_mach},
  {0xf0ff, 0x001a, MN_sts_macl},
  {0xf0ff, 0x002a, MN_sts_pr},
  {0xf0ff, 0x005a, MN_sts_fpul},
  {0xf0ff, 0x006a, MN_sts_fpscr},
  {0xf0ff, 0x0029, MN_movt},
  {0xf0ff, 0x4000, MN_shll},
  {0xf0ff, 0x4001, MN_shlr},
  {0xf0ff, 0x4002, MN_stsl_mach},
  {0xf0ff, 0x4003, MN_stcl_sr},
  {0xf0ff, 0x4004, MN_rotl},
  {0xf0ff, 0x4005, MN_rotr},
  {0xf0ff, 0x4006, MN_ldsl_mach},
  {0xf0ff, 0x4007, MN_ldcl_sr},
  {0xf0ff, 0x4008, MN_shll2},
  {0xf0ff, 0x4009, MN_shlr2},
  {0xf0ff, 0x400a, MN_lds_mach},
  {0xf0ff, 0x400b, MN_jsr},
  {0xf0ff, 0x400e, MN_ldc_sr},
  {0xf0ff, 0x4010, MN_dt},
  {0xf0ff, 0x4011, MN_cmppz},
  {0xf0ff, 0x4012, MN_stsl_macl},
  {0xf0ff, 0x4013, MN_stcl_gbr},
  {0xf0ff, 0x4015, MN_cmppl},
  {0xf0ff, 0x4016, MN_ldsl_macl},
  {0xf0ff, 0x4017, MN_ldcl_gbr},
  {0xf0ff, 0x4018, MN_shll8},
  {0xf0ff, 0x4019, MN_shlr8},
  {0xf0ff, 0x401a, MN_lds_macl},
  {0xf0ff, 0x401b, MN_tas},
  {0xf0ff, 0x401e, MN_ldc_gbr},
  {0xf0ff, 0x4020, MN_shal},
  {0xf0ff, 0x4021, MN_shar},
  {0xf0ff, 0x4022, MN_stsl_pr},
  {0xf0ff, 0x4023, MN_stcl_vbr},
  {0xf0ff, 0x4024, MN_rotcl},
  {0xf0ff, 0x4025, MN_rotcr},
  {0xf0ff, 0x4026, MN_ldsl_pr},
  {0xf0ff, 0x4027, MN_ldcl_vbr},
  {0xf0ff, 0x4028, MN_shll16},
  {0xf0ff, 0x4029, MN_shlr16},
  {0xf0ff, 0x402a, MN_lds_pr},
  {0xf0ff, 0x402b, MN_jmp},
  {0xf0ff, 0x402e, MN_ldc_vbr},
  {0xf0ff, 0x4032, MN_stcl_sgr},
  {0xf0ff, 0x4033, MN_stcl_ssr},
  {0xf0ff, 0x4037, MN_ldcl_ssr},
  {0xf0ff, 0x403e, MN_ldc_ssr},
  {0xf0ff, 0x4043, MN_stcl_spc},
  {0xf0ff, 0x4047, MN_ldcl_spc},
  {0xf0ff, 0x404e, MN_ldc_spc},
  {0xf0ff, 0x4052, MN_stsl_fpul},
  {0xf0ff, 0x4056, MN_ldsl_fpul},
  {0xf0ff, 0x405a, MN_lds_fpul},
  {0xf0ff, 0x4062, MN_stsl_fpscr},
  {0xf0ff, 0x4066, MN_ldsl_fpscr},
  {0xf0ff, 0x406a, MN_lds_fpscr},
  {0xf0ff, 0x40f2, MN_stcl_dbr},
  {0xf0ff, 0x40f6, MN_ldcl_dbr},
  {0xf0ff, 0x40fa, MN_ldc_dbr},
  {0xf0ff, 0xf00d, MN_fsts},
  {0xf0ff, 0xf01d, MN_flds},
  {0xf0ff, 0xf02d, MN_float},
  {0xf0ff, 0xf03d, MN_ftrc},
  {0xf0ff, 0xf04d, MN_fneg},
  {0xf0ff, 0xf05d, MN_fabs},
  {0xf0ff, 0xf06d, MN_fsqrt},
  {0xf0ff, 0xf07d, MN_fsrra},
  {0xf0ff, 0xf08d, MN_fldi0},
  {0xf0ff, 0xf09d, MN_fldi1},
  {0xf0ff, 0xf0ad, MN_fcnvsd},
  {0xf0ff, 0xf0bd, MN_fcnvds},
  {0xf0ff, 0xf0ed, MN_fipr},
  {0xf08f, 0x0082, MN_stc_bank},
  {0xf08f, 0x4083, MN_stcl_bank},
  {0xf08f, 0x4087, MN_ldcl_bank},
  {0xf08f, 0x408e, MN_ldc_bank},
  {0xf00f, 0x0004, MN_movb_s0},
  {0xf00f, 0x0005, MN_movw_s0},
  {0xf00f, 0x0006, MN_movl_s0},
  {0xf00f, 0x0007, MN_mull},
  {0xf00f, 0x000c, MN_movb_l0},
  {0xf00f, 0x000d, MN_movw_l0},
  {0xf00f, 0x000e, MN_movl_l0},
  {0xf00f, 0x000f, MN_macl_},
  {0xf00f, 0x2000, MN_movb_s},
  {0xf00f, 0x2001, MN_movw_s},
  {0xf00f, 0x2002, MN_movl_s},
  {0xf00f, 0x2004, MN_movb_m},
  {0xf00f, 0x2005, MN_movw_m},
  {0xf00f, 0x2006, MN_movl_m},
  {0xf00f, 0x2007, MN_div0s},
  {0xf00f, 0x2008, MN_tst},
  {0xf00f, 0x2009, MN_and},
  {0xf00f, 0x200a, MN_xor},
  {0xf00f, 0x200b, MN_or},
  {0xf00f, 0x200c, MN_cmpstr},
  {0xf00f, 0x200d, MN_xtrct},
  {0xf00f, 0x200e, MN_muluw},
  {0xf00f, 0x200f, MN_mulsw},
  {0xf00f, 0x3000, MN_cmpeq},
  {0xf00f, 0x3002, MN_cmphs},
  {0xf00f, 0x3003, MN_cmpge},
  {0xf00f, 0x3004, MN_div1},
  {0xf00f, 0x3005, MN_dmulu},
  {0xf00f, 0x3006, MN_cmphi},
  {0xf00f, 0x3007, MN_cmpgt},
  {0xf00f, 0x3008, MN_sub},
  {0xf00f, 0x300a, MN_subc},
  {0xf00f, 0x300b, MN_subv},
  {0xf00f, 0x300c, MN_add},
  {0xf00f, 0x300d, MN_dmuls},
  {0xf00f, 0x300e, MN_addc},
  {0xf00f, 0x300f, MN_addv},
  {0xf00f, 0x400c, MN_shad},
  {0xf00f, 0x400d, MN_shld},
  {0xf00f, 0x400f, MN_macw},
  {0xf00f, 0x6000, MN_movb_l},
  {0xf00f, 0x6001, MN_movw_l},
  {0xf00f, 0x6002, MN_movl_l},
  {0xf00f, 0x6003, MN_mov},
  {0xf00f, 0x6004, MN_movb_p},
  {0xf00f, 0x6005, MN_movw_p},
  {0xf00f, 0x6006, MN_movl_p},
  {0xf00f, 0x6007, MN_not},
  {0xf00f, 0x6008, MN_swapb},
  {0xf00f, 0x6009, MN_swapw},
  {0xf00f, 0x600a, MN_negc},
  {0xf00f, 0x600b, MN_neg},
  {0xf00f, 0x600c, MN_extub},
  {0xf00f, 0x600d, MN_extuw},
  {0xf00f, 0x600e, MN_extsb},
  {0xf00f, 0x600f, MN_extsw},
  {0xff00, 0x8000, MN_movb_s0d},
  {0xff00, 0x8100, MN_movw_s0d},
  {0xff00, 0x8400, MN_movb_l0d},
  {0xff00, 0x8500, MN_movw_l0d},
  {0xff00, 0x8800, MN_cmpeqi},
  {0xff00, 0x8900, MN_bt},
  {0xff00, 0x8b00, MN_bf},
  {0xff00, 0x8d00, MN_bts},
  {0xff00, 0x8f00, MN_bfs},
  {0xff00, 0xc000, MN_movb_sg},
  {0xff00, 0xc100, MN_movw_sg},
  {0xff00, 0xc200, MN_movl_sg},
  {0xff00, 0xc300, MN_trapa},
  {0xff00, 0xc400, MN_movb_lg},
  {0xff00, 0xc500, MN_movw_lg},
  {0xff00, 0xc600, MN_movl_lg},
  {0xff00, 0xc700, MN_mova},
  {0xff00, 0xc800, MN_tsti},
  {0xff00, 0xc900, MN_andi},
  {0xff00, 0xca00, MN_xori},
  {0xff00, 0xcb00, MN_ori},
  {0xff00, 0xcc00, MN_tstb},
  {0xff00, 0xcd00, MN_andb},
  {0xff00, 0xce00, MN_xorb},
  {0xff00, 0xcf00, MN_orb},
  {0xf00f, 0xf000, MN_fadd},
  {0xf00f, 0xf001, MN_fsub},
  {0xf00f, 0xf002, MN_fmul},
  {0xf00f, 0xf003, MN_fdiv},
  {0xf00f, 0xf004, MN_fcmpeq},
  {0xf00f, 0xf005, MN_fcmpgt},
  {0xf00f, 0xf006, MN_fmov_l0},
  {0xf00f, 0xf007, MN_fmov_s0},
  {0xf00f, 0xf008, MN_fmov_l},
  {0xf00f, 0xf009, MN_fmov_p},
  {0xf00f, 0xf00a, MN_fmov_s},
  {0xf00f, 0xf00b, MN_fmov_m},
  {0xf00f, 0xf00c, MN_fmov},
  {0xf00f, 0xf00e, MN_fmac},
  {0xf000, 0x1000, MN_movl_s4},
  {0xf000, 0x5000, MN_movl_l4},
  {0xf000, 0x7000, MN_addi},
  {0xf000, 0x9000, MN_movw_pc},
  {0xf000, 0xa000, MN_bra},
  {0xf000, 0xb000, MN_bsr},
  {0xf000, 0xd000, MN_movl_pc},
  {0xf000, 0xe000, MN_movi},
};
static void interp_exec(Sh4Ctx* c, uint16_t op, uint32_t pc, int id) {
  (void)pc;
  switch (id) {
  case MN_nop: {   } break;
  case MN_clrt: {  c->t = 0; } break;
  case MN_sett: {  c->t = 1; } break;
  case MN_clrmac: {  c->mach = c->macl = 0; } break;
  case MN_clrs: {  c->s = 0; } break;
  case MN_sets: {  c->s = 1; } break;
  case MN_div0u: {  c->m = c->q = c->t = 0; } break;
  case MN_sleep: {  sh4_sleep(c); } break;
  case MN_ldtlb: {   } break;
  case MN_frchg: {  set_fpscr(c, c->fpscr ^ FPSCR_FR); } break;
  case MN_fschg: {  c->fpscr ^= FPSCR_SZ; } break;
  case MN_ftrv: { const uint32_t n = (op >> 10) & 0x3u; op_ftrv(c, n); } break;
  case MN_fsca: { const uint32_t n = (op >> 9) & 0x7u; op_fsca(c, (n) * 2); } break;
  case MN_stc_sr: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] = get_sr(c); } break;
  case MN_stc_gbr: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] = c->gbr; } break;
  case MN_stc_vbr: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] = c->vbr; } break;
  case MN_stc_ssr: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] = c->ssr; } break;
  case MN_stc_spc: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] = c->spc; } break;
  case MN_stc_sgr: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] = c->sgr; } break;
  case MN_stc_dbr: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] = c->dbr; } break;
  case MN_pref: { const uint32_t n = (op >> 8) & 0xfu; mem_pref(c->r[n]); } break;
  case MN_ocbi: {   } break;
  case MN_ocbp: {   } break;
  case MN_ocbwb: {   } break;
  case MN_movca: { const uint32_t n = (op >> 8) & 0xfu; W32(c->r[n], c->r[0]); } break;
  case MN_sts_mach: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] = c->mach; } break;
  case MN_sts_macl: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] = c->macl; } break;
  case MN_sts_pr: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] = c->pr; } break;
  case MN_sts_fpul: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] = c->fpul; } break;
  case MN_sts_fpscr: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] = c->fpscr; } break;
  case MN_movt: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] = c->t; } break;
  case MN_shll: { const uint32_t n = (op >> 8) & 0xfu; c->t = c->r[n] >> 31; c->r[n] <<= 1; } break;
  case MN_shlr: { const uint32_t n = (op >> 8) & 0xfu; c->t = c->r[n] & 1; c->r[n] >>= 1; } break;
  case MN_stsl_mach: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] -= 4; W32(c->r[n], c->mach); } break;
  case MN_stcl_sr: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] -= 4; W32(c->r[n], get_sr(c)); } break;
  case MN_rotl: { const uint32_t n = (op >> 8) & 0xfu; c->t = c->r[n] >> 31; c->r[n] = (c->r[n] << 1) | c->t; } break;
  case MN_rotr: { const uint32_t n = (op >> 8) & 0xfu; c->t = c->r[n] & 1; c->r[n] = (c->r[n] >> 1) | (c->t << 31); } break;
  case MN_ldsl_mach: { const uint32_t n = (op >> 8) & 0xfu; c->mach = R32(c->r[n]); c->r[n] += 4; } break;
  case MN_ldcl_sr: { const uint32_t n = (op >> 8) & 0xfu; { uint32_t v = R32(c->r[n]); c->r[n] += 4; set_sr(c, v); } } break;
  case MN_shll2: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] <<= 2; } break;
  case MN_shlr2: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] >>= 2; } break;
  case MN_lds_mach: { const uint32_t n = (op >> 8) & 0xfu; c->mach = c->r[n]; } break;
  case MN_ldc_sr: { const uint32_t n = (op >> 8) & 0xfu; set_sr(c, c->r[n]); } break;
  case MN_dt: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] -= 1; c->t = c->r[n] == 0; } break;
  case MN_cmppz: { const uint32_t n = (op >> 8) & 0xfu; c->t = (int32_t)c->r[n] >= 0; } break;
  case MN_stsl_macl: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] -= 4; W32(c->r[n], c->macl); } break;
  case MN_stcl_gbr: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] -= 4; W32(c->r[n], c->gbr); } break;
  case MN_cmppl: { const uint32_t n = (op >> 8) & 0xfu; c->t = (int32_t)c->r[n] > 0; } break;
  case MN_ldsl_macl: { const uint32_t n = (op >> 8) & 0xfu; c->macl = R32(c->r[n]); c->r[n] += 4; } break;
  case MN_ldcl_gbr: { const uint32_t n = (op >> 8) & 0xfu; c->gbr = R32(c->r[n]); c->r[n] += 4; } break;
  case MN_shll8: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] <<= 8; } break;
  case MN_shlr8: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] >>= 8; } break;
  case MN_lds_macl: { const uint32_t n = (op >> 8) & 0xfu; c->macl = c->r[n]; } break;
  case MN_tas: { const uint32_t n = (op >> 8) & 0xfu; { uint32_t a = c->r[n]; uint8_t v = R8(a); c->t = v == 0; W8(a, v | 0x80); } } break;
  case MN_ldc_gbr: { const uint32_t n = (op >> 8) & 0xfu; c->gbr = c->r[n]; } break;
  case MN_shal: { const uint32_t n = (op >> 8) & 0xfu; c->t = c->r[n] >> 31; c->r[n] <<= 1; } break;
  case MN_shar: { const uint32_t n = (op >> 8) & 0xfu; c->t = c->r[n] & 1; c->r[n] = (uint32_t)((int32_t)c->r[n] >> 1); } break;
  case MN_stsl_pr: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] -= 4; W32(c->r[n], c->pr); } break;
  case MN_stcl_vbr: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] -= 4; W32(c->r[n], c->vbr); } break;
  case MN_rotcl: { const uint32_t n = (op >> 8) & 0xfu; { uint32_t x = c->r[n] >> 31; c->r[n] = (c->r[n] << 1) | c->t; c->t = x; } } break;
  case MN_rotcr: { const uint32_t n = (op >> 8) & 0xfu; { uint32_t x = c->r[n] & 1; c->r[n] = (c->r[n] >> 1) | (c->t << 31); c->t = x; } } break;
  case MN_ldsl_pr: { const uint32_t n = (op >> 8) & 0xfu; c->pr = R32(c->r[n]); c->r[n] += 4; } break;
  case MN_ldcl_vbr: { const uint32_t n = (op >> 8) & 0xfu; c->vbr = R32(c->r[n]); c->r[n] += 4; } break;
  case MN_shll16: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] <<= 16; } break;
  case MN_shlr16: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] >>= 16; } break;
  case MN_lds_pr: { const uint32_t n = (op >> 8) & 0xfu; c->pr = c->r[n]; } break;
  case MN_ldc_vbr: { const uint32_t n = (op >> 8) & 0xfu; c->vbr = c->r[n]; } break;
  case MN_stcl_sgr: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] -= 4; W32(c->r[n], c->sgr); } break;
  case MN_stcl_ssr: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] -= 4; W32(c->r[n], c->ssr); } break;
  case MN_ldcl_ssr: { const uint32_t n = (op >> 8) & 0xfu; c->ssr = R32(c->r[n]); c->r[n] += 4; } break;
  case MN_ldc_ssr: { const uint32_t n = (op >> 8) & 0xfu; c->ssr = c->r[n]; } break;
  case MN_stcl_spc: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] -= 4; W32(c->r[n], c->spc); } break;
  case MN_ldcl_spc: { const uint32_t n = (op >> 8) & 0xfu; c->spc = R32(c->r[n]); c->r[n] += 4; } break;
  case MN_ldc_spc: { const uint32_t n = (op >> 8) & 0xfu; c->spc = c->r[n]; } break;
  case MN_stsl_fpul: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] -= 4; W32(c->r[n], c->fpul); } break;
  case MN_ldsl_fpul: { const uint32_t n = (op >> 8) & 0xfu; c->fpul = R32(c->r[n]); c->r[n] += 4; } break;
  case MN_lds_fpul: { const uint32_t n = (op >> 8) & 0xfu; c->fpul = c->r[n]; } break;
  case MN_stsl_fpscr: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] -= 4; W32(c->r[n], c->fpscr); } break;
  case MN_ldsl_fpscr: { const uint32_t n = (op >> 8) & 0xfu; { uint32_t v = R32(c->r[n]); c->r[n] += 4; set_fpscr(c, v); } } break;
  case MN_lds_fpscr: { const uint32_t n = (op >> 8) & 0xfu; set_fpscr(c, c->r[n]); } break;
  case MN_stcl_dbr: { const uint32_t n = (op >> 8) & 0xfu; c->r[n] -= 4; W32(c->r[n], c->dbr); } break;
  case MN_ldcl_dbr: { const uint32_t n = (op >> 8) & 0xfu; c->dbr = R32(c->r[n]); c->r[n] += 4; } break;
  case MN_ldc_dbr: { const uint32_t n = (op >> 8) & 0xfu; c->dbr = c->r[n]; } break;
  case MN_fsts: { const uint32_t n = (op >> 8) & 0xfu; c->fr.u[n] = c->fpul; } break;
  case MN_flds: { const uint32_t n = (op >> 8) & 0xfu; c->fpul = c->fr.u[n]; } break;
  case MN_float: { const uint32_t n = (op >> 8) & 0xfu; if (c->fpscr & FPSCR_PR) set_dr(c, (n) & 14, (double)(int32_t)c->fpul); else c->fr.f[n] = (float)(int32_t)c->fpul; } break;
  case MN_ftrc: { const uint32_t n = (op >> 8) & 0xfu; if (c->fpscr & FPSCR_PR) c->fpul = op_ftrc_d(get_dr(c, (n) & 14)); else c->fpul = op_ftrc(c->fr.f[n]); } break;
  case MN_fneg: { const uint32_t n = (op >> 8) & 0xfu; if (c->fpscr & FPSCR_PR) c->fr.u[(n) & 14] ^= 0x80000000u; else c->fr.u[n] ^= 0x80000000u; } break;
  case MN_fabs: { const uint32_t n = (op >> 8) & 0xfu; if (c->fpscr & FPSCR_PR) c->fr.u[(n) & 14] &= 0x7FFFFFFFu; else c->fr.u[n] &= 0x7FFFFFFFu; } break;
  case MN_fsqrt: { const uint32_t n = (op >> 8) & 0xfu; if (c->fpscr & FPSCR_PR) set_dr(c, (n) & 14, std::sqrt(get_dr(c, (n) & 14))); else c->fr.f[n] = std::sqrt(c->fr.f[n]); } break;
  case MN_fsrra: { const uint32_t n = (op >> 8) & 0xfu; c->fr.f[n] = 1.0f / std::sqrt(c->fr.f[n]); } break;
  case MN_fldi0: { const uint32_t n = (op >> 8) & 0xfu; c->fr.u[n] = 0; } break;
  case MN_fldi1: { const uint32_t n = (op >> 8) & 0xfu; c->fr.u[n] = 0x3F800000u; } break;
  case MN_fcnvsd: { const uint32_t n = (op >> 8) & 0xfu; { float x; std::memcpy(&x, &c->fpul, 4); set_dr(c, (n) & 14, (double)x); } } break;
  case MN_fcnvds: { const uint32_t n = (op >> 8) & 0xfu; { float x = (float)get_dr(c, (n) & 14); std::memcpy(&c->fpul, &x, 4); } } break;
  case MN_fipr: { const uint32_t n = (op >> 10) & 3u, m = (op >> 8) & 3u; op_fipr(c, n, m); } break;
  case MN_stc_bank: { const uint32_t m = (op >> 4) & 0x7u; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = c->rbank[m]; } break;
  case MN_stcl_bank: { const uint32_t m = (op >> 4) & 0x7u; const uint32_t n = (op >> 8) & 0xfu; c->r[n] -= 4; W32(c->r[n], c->rbank[m]); } break;
  case MN_ldcl_bank: { const uint32_t m = (op >> 4) & 0x7u; const uint32_t n = (op >> 8) & 0xfu; c->rbank[m] = R32(c->r[n]); c->r[n] += 4; } break;
  case MN_ldc_bank: { const uint32_t m = (op >> 4) & 0x7u; const uint32_t n = (op >> 8) & 0xfu; c->rbank[m] = c->r[n]; } break;
  case MN_movb_s0: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; W8(c->r[n] + c->r[0], (uint8_t)c->r[m]); } break;
  case MN_movw_s0: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; W16(c->r[n] + c->r[0], (uint16_t)c->r[m]); } break;
  case MN_movl_s0: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; W32(c->r[n] + c->r[0], c->r[m]); } break;
  case MN_mull: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->macl = c->r[n] * c->r[m]; } break;
  case MN_movb_l0: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = SX8(R8(c->r[m] + c->r[0])); } break;
  case MN_movw_l0: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = SX16(R16(c->r[m] + c->r[0])); } break;
  case MN_movl_l0: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = R32(c->r[m] + c->r[0]); } break;
  case MN_macl_: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; op_macl(c, c->r[n], c->r[m]); } break;
  case MN_movb_s: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; W8(c->r[n], (uint8_t)c->r[m]); } break;
  case MN_movw_s: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; W16(c->r[n], (uint16_t)c->r[m]); } break;
  case MN_movl_s: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; W32(c->r[n], c->r[m]); } break;
  case MN_movb_m: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; { uint32_t a = c->r[n] - 1; W8(a, (uint8_t)c->r[m]); c->r[n] = a; } } break;
  case MN_movw_m: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; { uint32_t a = c->r[n] - 2; W16(a, (uint16_t)c->r[m]); c->r[n] = a; } } break;
  case MN_movl_m: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; { uint32_t a = c->r[n] - 4; W32(a, c->r[m]); c->r[n] = a; } } break;
  case MN_div0s: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->q = c->r[n] >> 31; c->m = c->r[m] >> 31; c->t = c->q ^ c->m; } break;
  case MN_tst: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->t = (c->r[n] & c->r[m]) == 0; } break;
  case MN_and: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] &= c->r[m]; } break;
  case MN_xor: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] ^= c->r[m]; } break;
  case MN_or: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] |= c->r[m]; } break;
  case MN_cmpstr: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->t = op_cmpstr(c->r[n], c->r[m]); } break;
  case MN_xtrct: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = (c->r[n] >> 16) | (c->r[m] << 16); } break;
  case MN_muluw: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->macl = (uint32_t)(uint16_t)c->r[n] * (uint32_t)(uint16_t)c->r[m]; } break;
  case MN_mulsw: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->macl = (uint32_t)((int32_t)(int16_t)c->r[n] * (int32_t)(int16_t)c->r[m]); } break;
  case MN_cmpeq: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->t = c->r[n] == c->r[m]; } break;
  case MN_cmphs: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->t = c->r[n] >= c->r[m]; } break;
  case MN_cmpge: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->t = (int32_t)c->r[n] >= (int32_t)c->r[m]; } break;
  case MN_div1: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; op_div1(c, c->r[n], c->r[m]); } break;
  case MN_dmulu: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; { uint64_t p = (uint64_t)c->r[n] * (uint64_t)c->r[m]; c->mach = (uint32_t)(p >> 32); c->macl = (uint32_t)p; } } break;
  case MN_cmphi: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->t = c->r[n] > c->r[m]; } break;
  case MN_cmpgt: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->t = (int32_t)c->r[n] > (int32_t)c->r[m]; } break;
  case MN_sub: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] -= c->r[m]; } break;
  case MN_subc: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; { uint32_t t1 = c->r[n] - c->r[m], t0 = c->r[n]; c->r[n] = t1 - c->t; c->t = (t0 < t1) | (t1 < c->r[n]); } } break;
  case MN_subv: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; { int64_t r = (int64_t)(int32_t)c->r[n] - (int32_t)c->r[m]; c->r[n] = (uint32_t)r; c->t = r != (int32_t)r; } } break;
  case MN_add: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] += c->r[m]; } break;
  case MN_dmuls: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; { int64_t p = (int64_t)(int32_t)c->r[n] * (int64_t)(int32_t)c->r[m]; c->mach = (uint32_t)((uint64_t)p >> 32); c->macl = (uint32_t)p; } } break;
  case MN_addc: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; { uint32_t t1 = c->r[n] + c->r[m], t0 = c->r[n]; c->r[n] = t1 + c->t; c->t = (t0 > t1) | (t1 > c->r[n]); } } break;
  case MN_addv: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; { int64_t r = (int64_t)(int32_t)c->r[n] + (int32_t)c->r[m]; c->r[n] = (uint32_t)r; c->t = r != (int32_t)r; } } break;
  case MN_shad: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = op_shad(c->r[n], c->r[m]); } break;
  case MN_shld: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = op_shld(c->r[n], c->r[m]); } break;
  case MN_macw: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; op_macw(c, c->r[n], c->r[m]); } break;
  case MN_movb_l: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = SX8(R8(c->r[m])); } break;
  case MN_movw_l: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = SX16(R16(c->r[m])); } break;
  case MN_movl_l: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = R32(c->r[m]); } break;
  case MN_mov: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = c->r[m]; } break;
  case MN_movb_p: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; { uint32_t v = SX8(R8(c->r[m])); c->r[m] += 1; c->r[n] = v; } } break;
  case MN_movw_p: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; { uint32_t v = SX16(R16(c->r[m])); c->r[m] += 2; c->r[n] = v; } } break;
  case MN_movl_p: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; { uint32_t v = R32(c->r[m]); c->r[m] += 4; c->r[n] = v; } } break;
  case MN_not: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = ~c->r[m]; } break;
  case MN_swapb: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = (c->r[m] & 0xFFFF0000u) | ((c->r[m] & 0xFFu) << 8) | ((c->r[m] >> 8) & 0xFFu); } break;
  case MN_swapw: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = (c->r[m] >> 16) | (c->r[m] << 16); } break;
  case MN_negc: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; { uint32_t t1 = 0u - c->r[m]; c->r[n] = t1 - c->t; c->t = (0u < t1) | (t1 < c->r[n]); } } break;
  case MN_neg: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = 0u - c->r[m]; } break;
  case MN_extub: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = (uint8_t)c->r[m]; } break;
  case MN_extuw: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = (uint16_t)c->r[m]; } break;
  case MN_extsb: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = SX8(c->r[m]); } break;
  case MN_extsw: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = SX16(c->r[m]); } break;
  case MN_movb_s0d: { const uint32_t d = (op >> 0) & 0xfu; const uint32_t n = (op >> 4) & 0xfu; W8(c->r[n] + (d), (uint8_t)c->r[0]); } break;
  case MN_movw_s0d: { const uint32_t d = (op >> 0) & 0xfu; const uint32_t n = (op >> 4) & 0xfu; W16(c->r[n] + (d) * 2, (uint16_t)c->r[0]); } break;
  case MN_movb_l0d: { const uint32_t d = (op >> 0) & 0xfu; const uint32_t m = (op >> 4) & 0xfu; c->r[0] = SX8(R8(c->r[m] + (d))); } break;
  case MN_movw_l0d: { const uint32_t d = (op >> 0) & 0xfu; const uint32_t m = (op >> 4) & 0xfu; c->r[0] = SX16(R16(c->r[m] + (d) * 2)); } break;
  case MN_cmpeqi: { const uint32_t i = (op >> 0) & 0xffu; c->t = c->r[0] == (uint32_t)SX8(i); } break;
  case MN_movb_sg: { const uint32_t d = (op >> 0) & 0xffu; W8(c->gbr + (d), (uint8_t)c->r[0]); } break;
  case MN_movw_sg: { const uint32_t d = (op >> 0) & 0xffu; W16(c->gbr + (d) * 2, (uint16_t)c->r[0]); } break;
  case MN_movl_sg: { const uint32_t d = (op >> 0) & 0xffu; W32(c->gbr + (d) * 4, c->r[0]); } break;
  case MN_trapa: { const uint32_t i = (op >> 0) & 0xffu; sh4_trapa(c, i, pc); } break;
  case MN_movb_lg: { const uint32_t d = (op >> 0) & 0xffu; c->r[0] = SX8(R8(c->gbr + (d))); } break;
  case MN_movw_lg: { const uint32_t d = (op >> 0) & 0xffu; c->r[0] = SX16(R16(c->gbr + (d) * 2)); } break;
  case MN_movl_lg: { const uint32_t d = (op >> 0) & 0xffu; c->r[0] = R32(c->gbr + (d) * 4); } break;
  case MN_mova: { const uint32_t d = (op >> 0) & 0xffu; c->r[0] = (((pc) & ~3u) + 4 + (d) * 4); } break;
  case MN_tsti: { const uint32_t i = (op >> 0) & 0xffu; c->t = (c->r[0] & (i)) == 0; } break;
  case MN_andi: { const uint32_t i = (op >> 0) & 0xffu; c->r[0] &= (i); } break;
  case MN_xori: { const uint32_t i = (op >> 0) & 0xffu; c->r[0] ^= (i); } break;
  case MN_ori: { const uint32_t i = (op >> 0) & 0xffu; c->r[0] |= (i); } break;
  case MN_tstb: { const uint32_t i = (op >> 0) & 0xffu; c->t = (R8(c->gbr + c->r[0]) & (i)) == 0; } break;
  case MN_andb: { const uint32_t i = (op >> 0) & 0xffu; { uint32_t a = c->gbr + c->r[0]; W8(a, R8(a) & (i)); } } break;
  case MN_xorb: { const uint32_t i = (op >> 0) & 0xffu; { uint32_t a = c->gbr + c->r[0]; W8(a, R8(a) ^ (i)); } } break;
  case MN_orb: { const uint32_t i = (op >> 0) & 0xffu; { uint32_t a = c->gbr + c->r[0]; W8(a, R8(a) | (i)); } } break;
  case MN_fadd: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; if (c->fpscr & FPSCR_PR) set_dr(c, (n) & 14, get_dr(c, (n) & 14) + get_dr(c, (m) & 14)); else c->fr.f[n] += c->fr.f[m]; } break;
  case MN_fsub: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; if (c->fpscr & FPSCR_PR) set_dr(c, (n) & 14, get_dr(c, (n) & 14) - get_dr(c, (m) & 14)); else c->fr.f[n] -= c->fr.f[m]; } break;
  case MN_fmul: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; if (c->fpscr & FPSCR_PR) set_dr(c, (n) & 14, get_dr(c, (n) & 14) * get_dr(c, (m) & 14)); else c->fr.f[n] *= c->fr.f[m]; } break;
  case MN_fdiv: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; if (c->fpscr & FPSCR_PR) set_dr(c, (n) & 14, get_dr(c, (n) & 14) / get_dr(c, (m) & 14)); else c->fr.f[n] /= c->fr.f[m]; } break;
  case MN_fcmpeq: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; if (c->fpscr & FPSCR_PR) c->t = get_dr(c, (n) & 14) == get_dr(c, (m) & 14); else c->t = c->fr.f[n] == c->fr.f[m]; } break;
  case MN_fcmpgt: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; if (c->fpscr & FPSCR_PR) c->t = get_dr(c, (n) & 14) > get_dr(c, (m) & 14); else c->t = c->fr.f[n] > c->fr.f[m]; } break;
  case MN_fmov_l0: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; if (c->fpscr & FPSCR_SZ) { uint32_t a = c->r[m] + c->r[0]; uint32_t* p = dpair(c, n); p[0] = R32(a); p[1] = R32(a + 4); } else c->fr.u[n] = R32(c->r[m] + c->r[0]); } break;
  case MN_fmov_s0: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; if (c->fpscr & FPSCR_SZ) { uint32_t a = c->r[n] + c->r[0]; uint32_t* p = dpair(c, m); W32(a, p[0]); W32(a + 4, p[1]); } else W32(c->r[n] + c->r[0], c->fr.u[m]); } break;
  case MN_fmov_l: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; if (c->fpscr & FPSCR_SZ) { uint32_t a = c->r[m]; uint32_t* p = dpair(c, n); p[0] = R32(a); p[1] = R32(a + 4); } else c->fr.u[n] = R32(c->r[m]); } break;
  case MN_fmov_p: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; if (c->fpscr & FPSCR_SZ) { uint32_t a = c->r[m]; uint32_t* p = dpair(c, n); p[0] = R32(a); p[1] = R32(a + 4); c->r[m] += 8; } else { c->fr.u[n] = R32(c->r[m]); c->r[m] += 4; } } break;
  case MN_fmov_s: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; if (c->fpscr & FPSCR_SZ) { uint32_t a = c->r[n]; uint32_t* p = dpair(c, m); W32(a, p[0]); W32(a + 4, p[1]); } else W32(c->r[n], c->fr.u[m]); } break;
  case MN_fmov_m: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; if (c->fpscr & FPSCR_SZ) { uint32_t a = c->r[n] - 8; uint32_t* p = dpair(c, m); W32(a, p[0]); W32(a + 4, p[1]); c->r[n] = a; } else { uint32_t a = c->r[n] - 4; W32(a, c->fr.u[m]); c->r[n] = a; } } break;
  case MN_fmov: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; if (c->fpscr & FPSCR_SZ) { uint32_t* s = dpair(c, m); uint32_t* t = dpair(c, n); uint32_t a = s[0], b = s[1]; t[0] = a; t[1] = b; } else c->fr.u[n] = c->fr.u[m]; } break;
  case MN_fmac: { const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->fr.f[n] = c->fr.f[0] * c->fr.f[m] + c->fr.f[n]; } break;
  case MN_movl_s4: { const uint32_t d = (op >> 0) & 0xfu; const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; W32(c->r[n] + (d) * 4, c->r[m]); } break;
  case MN_movl_l4: { const uint32_t d = (op >> 0) & 0xfu; const uint32_t m = (op >> 4) & 0xfu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = R32(c->r[m] + (d) * 4); } break;
  case MN_addi: { const uint32_t i = (op >> 0) & 0xffu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] += SX8(i); } break;
  case MN_movw_pc: { const uint32_t d = (op >> 0) & 0xffu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = SX16(R16(((pc) + 4 + (d) * 2))); } break;
  case MN_movl_pc: { const uint32_t d = (op >> 0) & 0xffu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = R32((((pc) & ~3u) + 4 + (d) * 4)); } break;
  case MN_movi: { const uint32_t i = (op >> 0) & 0xffu; const uint32_t n = (op >> 8) & 0xfu; c->r[n] = SX8(i); } break;
  default: sh4_fatal("unknown opcode", pc);
  }
}
