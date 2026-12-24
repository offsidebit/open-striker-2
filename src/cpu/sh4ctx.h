// SH-4 CPU context + instruction helpers shared by the debug interpreter and
// the statically recompiled game code. Everything here is plain C-compatible
// C++ so the generated translation units compile fast.
#pragma once
#include <cstdint>
#include <cstring>
#include <cmath>

namespace vs2 {

struct Sh4Ctx {
    uint32_t r[16];
    uint32_t rbank[8];          // the *inactive* r0-r7 bank
    uint32_t t, s, q, m;        // SR flag bits kept unpacked
    uint32_t sr_rest;           // SR without T/S/Q/M
    uint32_t gbr, vbr, ssr, spc, sgr, dbr, mach, macl, pr, fpscr, fpul;
    union {
        float f[16];
        uint32_t u[16];
    } fr, xf;
    uint32_t pc;                // interpreter only (and resume bookkeeping)
    uint64_t cycles;            // retired-instruction count (approximate time)
    uint32_t pendingIrq;        // nonzero when an interrupt may be deliverable
};

extern Sh4Ctx g_cpu;

extern bool g_irqWindow;        // see rc_runtime.h: interrupts are taken only inside a window
// The program changed something that decides whether an interrupt can be
// taken (SR, an interrupt mask or priority): re-evaluate at the next safe
// point. This is a point in program order, so it also opens the interrupt
// window of the synchronous timing model.
inline void irq_recheck() {
    g_cpu.pendingIrq = 1;
    g_irqWindow = true;
}

constexpr uint32_t SR_T = 1u, SR_S = 2u, SR_Q = 1u << 8, SR_M = 1u << 9;
constexpr uint32_t SR_FD = 1u << 15, SR_BL = 1u << 28, SR_RB = 1u << 29, SR_MD = 1u << 30;
constexpr uint32_t FPSCR_FR = 1u << 21, FPSCR_SZ = 1u << 20, FPSCR_PR = 1u << 19;

inline uint32_t get_sr(const Sh4Ctx* c) { return c->sr_rest | c->t | (c->s << 1) | (c->q << 8) | (c->m << 9); }
inline void set_sr(Sh4Ctx* c, uint32_t v) {
    v &= 0x700083F3;
    const uint32_t oldBank = (c->sr_rest & SR_MD) && (c->sr_rest & SR_RB);
    const uint32_t newBank = (v & SR_MD) && (v & SR_RB);
    if (oldBank != newBank)
        for (int i = 0; i < 8; ++i) {
            uint32_t x = c->r[i];
            c->r[i] = c->rbank[i];
            c->rbank[i] = x;
        }
    c->t = v & 1;
    c->s = (v >> 1) & 1;
    c->q = (v >> 8) & 1;
    c->m = (v >> 9) & 1;
    c->sr_rest = v & ~(SR_T | SR_S | SR_Q | SR_M);
    if (c == &g_cpu)
        irq_recheck();
    else
        c->pendingIrq = 1;  // IMASK/BL may have changed
}
[[noreturn]] void rc_fpu_pr_unsupported(Sh4Ctx* c, uint32_t v);
inline void set_fpscr(Sh4Ctx* c, uint32_t v) {
    v &= 0x003FFFFF;
    // The recompiled code is single precision only (FPSCR.PR = 0); the game
    // never enables double precision. Enforce that invariant here, the only
    // place PR can change.
    if (__builtin_expect(v & FPSCR_PR, 0)) rc_fpu_pr_unsupported(c, v);
    if ((v ^ c->fpscr) & FPSCR_FR) {
        for (int i = 0; i < 16; ++i) {
            uint32_t x = c->fr.u[i];
            c->fr.u[i] = c->xf.u[i];
            c->xf.u[i] = x;
        }
    }
    c->fpscr = v;
}

// ---- memory (implemented in mem.cpp) ----
constexpr uint32_t kRamSize = 16u << 20;
constexpr uint32_t kMemoryMargin = 64;   // so that a wide access at the very end stays inside the array
extern uint8_t g_ram[kRamSize + kMemoryMargin];   // main RAM
uint8_t mem_rd8_slow(uint32_t a);
uint16_t mem_rd16_slow(uint32_t a);
uint32_t mem_rd32_slow(uint32_t a);
void mem_wr8_slow(uint32_t a, uint8_t v);
void mem_wr16_slow(uint32_t a, uint16_t v);
void mem_wr32_slow(uint32_t a, uint32_t v);
// Called with every stretch of main RAM the disc drive filled; null when nobody wants to know.
extern void (*g_discDataArrived)(uint32_t address, uint32_t bytes);
// SH-4 store queues (0xE0000000-0xE3FFFFFF): two 32-byte write buffers, sent
// to their destination (normally the TA FIFO) by `pref`.
extern uint32_t g_sq[2][8];
extern uint32_t g_qacr[2];   // QACR0 and QACR1 (0xFF000038, 0xFF00003C): where each one is sent
void mem_sq_flush(uint32_t a);
inline void mem_pref(uint32_t a) {
    if ((a & 0xFC000000u) == 0xE0000000u) mem_sq_flush(a);
}   // else: cache hint, no-op

inline bool is_ram(uint32_t a) { return (a & 0x1C000000) == 0x0C000000 && a < 0xE0000000; }
inline uint8_t R8(uint32_t a) { return is_ram(a) ? g_ram[a & 0xFFFFFF] : mem_rd8_slow(a); }
inline uint16_t R16(uint32_t a) {
    if (is_ram(a)) {
        uint16_t v;
        std::memcpy(&v, g_ram + (a & 0xFFFFFF), 2);
        return v;
    }
    return mem_rd16_slow(a);
}
inline uint32_t R32(uint32_t a) {
    if (is_ram(a)) {
        uint32_t v;
        std::memcpy(&v, g_ram + (a & 0xFFFFFF), 4);
        return v;
    }
    return mem_rd32_slow(a);
}
inline void W8(uint32_t a, uint8_t v) {
    if (is_ram(a))
        g_ram[a & 0xFFFFFF] = v;
    else
        mem_wr8_slow(a, v);
}
inline void W16(uint32_t a, uint16_t v) {
    if (is_ram(a))
        std::memcpy(g_ram + (a & 0xFFFFFF), &v, 2);
    else
        mem_wr16_slow(a, v);
}
inline void W32(uint32_t a, uint32_t v) {
    if (is_ram(a))
        std::memcpy(g_ram + (a & 0xFFFFFF), &v, 4);
    else if ((a & 0xFC000000u) == 0xE0000000u)
        g_sq[(a >> 5) & 1][(a >> 2) & 7] = v;   // store queue
    else if ((a & ~4u) == 0xFF000038u)
        g_qacr[(a >> 2) & 1] = v;
    else
        mem_wr32_slow(a, v);
}

// ---- integer helpers ----
inline uint32_t SX8(uint32_t v) { return (uint32_t)(int32_t)(int8_t)v; }
inline uint32_t SX16(uint32_t v) { return (uint32_t)(int32_t)(int16_t)v; }

// DIV1 Rm,Rn: one step of non-restoring division (Q, M and T carry the state between steps); an exact
// transcription of the SH-4 manual.
inline void op_div1(Sh4Ctx* c, uint32_t& Rn, uint32_t Rm) {
    uint32_t old_q = c->q, tmp0, tmp1, tmp2 = Rm;
    c->q = (Rn & 0x80000000u) != 0;
    Rn = (Rn << 1) | c->t;
    if (old_q == 0) {
        if (c->m == 0) {
            tmp0 = Rn;
            Rn -= tmp2;
            tmp1 = Rn > tmp0;
            c->q = c->q == 0 ? tmp1 : (tmp1 == 0);
        } else {
            tmp0 = Rn;
            Rn += tmp2;
            tmp1 = Rn < tmp0;
            c->q = c->q == 0 ? (tmp1 == 0) : tmp1;
        }
    } else {
        if (c->m == 0) {
            tmp0 = Rn;
            Rn += tmp2;
            tmp1 = Rn < tmp0;
            c->q = c->q == 0 ? tmp1 : (tmp1 == 0);
        } else {
            tmp0 = Rn;
            Rn -= tmp2;
            tmp1 = Rn > tmp0;
            c->q = c->q == 0 ? (tmp1 == 0) : tmp1;
        }
    }
    c->t = (c->q == c->m);
}
// MAC.L @Rm+,@Rn+: MACH:MACL += (int32) * (int32), saturated to 48 bits when S is set.
inline void op_macl(Sh4Ctx* c, uint32_t& rn, uint32_t& rm) {
    int32_t a = (int32_t)R32(rn);
    rn += 4;
    int32_t b = (int32_t)R32(rm);
    rm += 4;
    int64_t mul = (int64_t)a * b;
    int64_t acc = (int64_t)(((uint64_t)c->mach << 32) | c->macl);
    acc += mul;
    if (c->s) {
        const int64_t mx = 0x00007FFFFFFFFFFFLL, mn = -0x0000800000000000LL;
        if (acc > mx)
            acc = mx;
        else if (acc < mn)
            acc = mn;
    }
    c->mach = (uint32_t)((uint64_t)acc >> 32);
    c->macl = (uint32_t)acc;
}
// MAC.W @Rm+,@Rn+: MACH:MACL += (int16) * (int16); with S set, MACL saturates to 32 bits and MACH bit 0 flags it.
inline void op_macw(Sh4Ctx* c, uint32_t& rn, uint32_t& rm) {
    int32_t a = (int16_t)R16(rn);
    rn += 2;
    int32_t b = (int16_t)R16(rm);
    rm += 2;
    int32_t mul = a * b;
    if (c->s) {
        int64_t acc = (int64_t)(int32_t)c->macl + mul;
        if (acc > 0x7FFFFFFF) {
            acc = 0x7FFFFFFF;
            c->mach |= 1;
        } else if (acc < -0x7FFFFFFFLL - 1) {
            acc = -0x7FFFFFFFLL - 1;
            c->mach |= 1;
        }
        c->macl = (uint32_t)acc;
    } else {
        int64_t acc = (int64_t)(((uint64_t)c->mach << 32) | c->macl) + mul;
        c->mach = (uint32_t)((uint64_t)acc >> 32);
        c->macl = (uint32_t)acc;
    }
}
// SHAD Rm,Rn: arithmetic shift by a signed count (left when positive, right when negative; -32 gives the sign).
inline uint32_t op_shad(uint32_t rn, uint32_t rm) {
    int32_t s = (int32_t)rm;
    if (s >= 0) return rn << (s & 31);
    if ((s & 31) == 0) return ((int32_t)rn < 0) ? 0xFFFFFFFFu : 0;
    return (uint32_t)((int32_t)rn >> ((~s & 31) + 1));
}
// SHLD Rm,Rn: logical shift by a signed count (left when positive, right when negative; -32 gives 0).
inline uint32_t op_shld(uint32_t rn, uint32_t rm) {
    int32_t s = (int32_t)rm;
    if (s >= 0) return rn << (s & 31);
    if ((s & 31) == 0) return 0;
    return rn >> ((~s & 31) + 1);
}
// CMP/STR Rm,Rn: T = 1 when any of the four bytes of the two registers are equal.
inline uint32_t op_cmpstr(uint32_t a, uint32_t b) {
    uint32_t x = a ^ b;
    return ((x & 0xFF000000u) == 0) || ((x & 0xFF0000u) == 0) || ((x & 0xFF00u) == 0) || ((x & 0xFFu) == 0);
}

// ---- FPU helpers ----
inline double get_dr(const Sh4Ctx* c, int n) {          // n even
    uint64_t v = ((uint64_t)c->fr.u[n] << 32) | c->fr.u[n + 1];
    double d;
    std::memcpy(&d, &v, 8);
    return d;
}
inline void set_dr(Sh4Ctx* c, int n, double d) {
    uint64_t v;
    std::memcpy(&v, &d, 8);
    c->fr.u[n] = (uint32_t)(v >> 32);
    c->fr.u[n + 1] = (uint32_t)v;
}
// 64-bit register pair access for SZ=1 moves: index odd -> XD bank.
inline uint32_t* dpair(Sh4Ctx* c, int idx) { return (idx & 1) ? &c->xf.u[idx & 14] : &c->fr.u[idx & 14]; }
// FIPR FVm,FVn: inner product of two 4-vectors into the last element of FVn.
inline void op_fipr(Sh4Ctx* c, int n, int m) {   // n,m = vector index 0..3
    const float* a = &c->fr.f[m * 4];
    float* b = &c->fr.f[n * 4];
    b[3] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
}
// FTRV XMTRX,FVn: FVn = XMTRX * FVn (the matrix is the back bank, column-major).
inline void op_ftrv(Sh4Ctx* c, int n) {
    float* v = &c->fr.f[n * 4];
    const float* x = c->xf.f;
    float r0 = x[0] * v[0] + x[4] * v[1] + x[8] * v[2] + x[12] * v[3];
    float r1 = x[1] * v[0] + x[5] * v[1] + x[9] * v[2] + x[13] * v[3];
    float r2 = x[2] * v[0] + x[6] * v[1] + x[10] * v[2] + x[14] * v[3];
    float r3 = x[3] * v[0] + x[7] * v[1] + x[11] * v[2] + x[15] * v[3];
    v[0] = r0;
    v[1] = r1;
    v[2] = r2;
    v[3] = r3;
}
// The sine and cosine FSCA gives for a 16-bit angle (65536 units per turn). The hardware reads a table whose
// entries at the half turn (sine) and the quarter turns (cosine) are exact zeros; double-precision sin/cos give
// about +-1.2e-16 there instead, and the game relies on the zeros: it divides by fsca results behind "== 0"
// guards (a CPU pass straight down the pitch then got a reach of -4e17 m and the ball teleported). The signs
// follow the table's odd symmetry, sin(a + half turn) = -sin(a), as Flycast's hardware table has them. Other
// angles keep the double-precision value, which can differ from the hardware table in the last bit.
//
// Computed from the nearest quarter turn, which gives those zeros and signs by itself, with fdlibm's polynomials for
// up to an eighth of a turn: the same floats as std::sin and std::cos for each of the 65536 angles
// (tools/fsca_check.cpp).
struct FscaResult {
    float sine, cosine;
};
inline FscaResult fsca(uint32_t angle) {
    const uint32_t quarters = ((angle & 0xFFFF) + 0x2000) >> 14;
    const double x = static_cast<int32_t>((angle & 0xFFFF) - (quarters << 14)) * (3.14159265358979323846 / 32768.0);
    const double z = x * x;
    const double s = x + x * z * (-1.66666666666666324348e-01 + z * (8.33333333332248946124e-03 +
                     z * (-1.98412698298579493134e-04 + z * (2.75573137070700676789e-06 +
                     z * -2.50507602534068634195e-08))));
    const double c = 1.0 - 0.5 * z + z * z * (4.16666666666666019037e-02 + z * (-1.38888888888741095749e-03 +
                     z * (2.48015872894767294178e-05 + z * (-2.75573143513906633035e-07 +
                     z * 2.08757232129817482790e-09))));
    const float sine = static_cast<float>(s), cosine = static_cast<float>(c);
    switch (quarters & 3) {
        case 0: return {sine, cosine};
        case 1: return {cosine, -sine};
        case 2: return {-sine, -cosine};
        default: return {-cosine, sine};
    }
}
inline float fsca_sine(uint32_t angle) { return fsca(angle).sine; }
inline float fsca_cosine(uint32_t angle) { return fsca(angle).cosine; }
// FSCA FPUL,DRn: sine and cosine of the 16-bit angle in FPUL.
inline void op_fsca(Sh4Ctx* c, int n) {          // n even
    const FscaResult result = fsca(c->fpul);
    c->fr.f[n] = result.sine;
    c->fr.f[n + 1] = result.cosine;
}
// FTRC FRm,FPUL: float to int32, truncating; out-of-range values and NaN saturate as on the SH-4.
inline uint32_t op_ftrc(float f) {
    if (std::isnan(f)) return 0x80000000u;
    if (f >= 2147483647.0f) return 0x7FFFFFFFu;
    if (f <= -2147483648.0f) return 0x80000000u;
    return (uint32_t)(int32_t)f;
}
// FTRC DRm,FPUL: the double-precision form.
inline uint32_t op_ftrc_d(double f) {
    if (std::isnan(f)) return 0x80000000u;
    if (f >= 2147483647.0) return 0x7FFFFFFFu;
    if (f <= -2147483648.0) return 0x80000000u;
    return (uint32_t)(int32_t)f;
}

// ---- exceptional control (runtime.cpp) ----
[[noreturn]] void sh4_fatal(const char* why, uint32_t pc);

// A call the checker makes on its own (src/game/rewrite_fuzz.cpp), with arguments the function may not survive: where
// the game would stop, wait or switch tasks it is abandoned instead.
extern bool g_trialCall;
struct TrialAbandoned {
    const char* why;
};
inline void trial_must_not(const char* why) {
    if (__builtin_expect(g_trialCall, 0)) throw TrialAbandoned{why};
}
void sh4_trapa(Sh4Ctx* c, uint32_t imm, uint32_t pc);
void sh4_sleep(Sh4Ctx* c);
void sh4_check_irq(Sh4Ctx* c);    // deliver a pending interrupt if allowed

}  // namespace vs2
