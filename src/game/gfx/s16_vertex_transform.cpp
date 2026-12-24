// The s16 transform run of the model drawer (0C048840, entry of the second command table at 0C045BB4 / 0C045C34)
// and its three private subroutines. Hand-written SH-4 code with a private register protocol:
//   r4  = the command (packed s16 records; returned advanced in r4), r13 = the transformed vertices (16 bytes each:
//   x, y, the clip word, 1/w), r10 = the near-plane word, r12 = the store-queue write pointer (stored back through
//   r3_bank), fr3 = the scale of the s16 coordinates (kept in FPUL, then fr15 of the other bank), XMTRX = the model
//   matrix, the back bank's fr8..fr10 / fr0..fr2 / fr4..fr6 / fr12..fr14 = rows of the matrix-stack top and the
//   first light record's direction.
// The run culls each triangle of a strip (clip bits from the near-plane word, then the screen-space winding), and
// hands visible runs to 0C048A00 (the first two vertices), 0C048A40 (each further vertex, with its normal packed
// into the colour word) and 0C048F5C (a vertex crossing the near plane: interpolated onto it); clipped runs go
// through the mode dispatch at 0C048C68.
//
// The original flips FPSCR.SZ (fschg) and swaps the float banks (frchg) in the middle of its loops and its
// subroutines, so it is rewritten at register level: the same register moves in the same order, every float move
// written as the instruction is (with FPSCR.SZ = 1 an even register number moves the pair frN/frN+1 and an odd one
// the back-bank pair XD, as in the emulated instruction), the same float operations in the same order.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kMatrixStack = 0x0C1AD308;   // gfx_matrix_stack (literal at 0C0489E4); the top pointer at +8
constexpr uint32_t kLightRecords = 0x0C1AC6B4;  // literal at 0C0489E8: the first light's direction at +64
constexpr uint32_t kNormalTable = 0x0C048C58;   // mova: s16 per octant of the normal's two largest components
constexpr uint32_t kNormalConstants = 0x0C048C48; // mova: three floats (128.0f first), then a byte table pointer
constexpr uint32_t kOneBits = 0x3F800000;       // fldi1
constexpr uint32_t kSignBit = 0x80000000u;      // fneg
constexpr uint32_t kAbsMask = 0x7FFFFFFFu;      // fabs
constexpr uint32_t kGbrClipColour = 28;         // gbr word: FPUL -> fr0 for the near-plane interpolation
constexpr uint32_t kGbrVertexWord = 96;         // gbr word stored at +4 of each emitted vertex

constexpr uint32_t kModeDispatch = 0x0C048C68;  // engine_dispatch_mode_bits
constexpr uint32_t kFirstVertices = 0x0C048A00; // engine_load_s16_vec3_to_fr
constexpr uint32_t kScaledVertex = 0x0C048A40;  // engine_load_s16_vec3_scaled
constexpr uint32_t kVectorsFromR5 = 0x0C048B5C; // engine_load_s16_vec3_from_r5
constexpr uint32_t kNearPlaneVertex = 0x0C048F5C; // engine_transform_pair_fr8_src_r8

bool pair_moves(const Sh4Ctx& cpu) { return (cpu.fpscr & FPSCR_SZ) != 0; }
void fschg(Sh4Ctx& cpu) { cpu.fpscr ^= FPSCR_SZ; }
void frchg(Sh4Ctx& cpu) { set_fpscr(&cpu, cpu.fpscr ^ FPSCR_FR); }

uint32_t load_s16(uint32_t address) {
    return static_cast<uint32_t>(static_cast<int32_t>(bus::load<int16_t>(address)));
}
// mov.w @rN+,rM
uint32_t load_s16_post(uint32_t& pointer) {
    const uint32_t value = load_s16(pointer);
    pointer += 2;
    return value;
}

void push(Sh4Ctx& cpu, uint32_t value) {
    cpu.r[15] -= 4;
    bus::store<uint32_t>(cpu.r[15], value);
}
uint32_t pop(Sh4Ctx& cpu) {
    const uint32_t value = bus::load<uint32_t>(cpu.r[15]);
    cpu.r[15] += 4;
    return value;
}
// mov.l rN,@-rM (the value is taken before the decrement, as `mov.l r12,@-r12` does)
void push_word(uint32_t value, uint32_t& pointer) {
    pointer -= 4;
    bus::store<uint32_t>(pointer, value);
}

// fmov.s @address,FRn (or DRn / XDn with SZ = 1)
void load_float(Sh4Ctx& cpu, int n, uint32_t address) {
    if (pair_moves(cpu)) {
        uint32_t* const p = dpair(&cpu, n);
        p[0] = bus::load<uint32_t>(address);
        p[1] = bus::load<uint32_t>(address + 4);
    } else {
        cpu.fr.u[n] = bus::load<uint32_t>(address);
    }
}
// fmov.s @rM+,FRn
void load_float_post(Sh4Ctx& cpu, int n, uint32_t& pointer) {
    load_float(cpu, n, pointer);
    pointer += pair_moves(cpu) ? 8 : 4;
}
// fmov.s FRn,@address
void store_float(Sh4Ctx& cpu, int n, uint32_t address) {
    if (pair_moves(cpu)) {
        const uint32_t* const p = dpair(&cpu, n);
        bus::store<uint32_t>(address, p[0]);
        bus::store<uint32_t>(address + 4, p[1]);
    } else {
        bus::store<uint32_t>(address, cpu.fr.u[n]);
    }
}
// fmov.s FRn,@-rM
void push_float(Sh4Ctx& cpu, int n, uint32_t& pointer) {
    pointer -= pair_moves(cpu) ? 8 : 4;
    store_float(cpu, n, pointer);
}
// fmov FRm,FRn
void move_float(Sh4Ctx& cpu, int from, int to) {
    if (pair_moves(cpu)) {
        const uint32_t* const s = dpair(&cpu, from);
        const uint32_t a = s[0], b = s[1];
        uint32_t* const t = dpair(&cpu, to);
        t[0] = a;
        t[1] = b;
    } else {
        cpu.fr.u[to] = cpu.fr.u[from];
    }
}
// float FPUL,FRn
float fpul_to_float(const Sh4Ctx& cpu) { return static_cast<float>(static_cast<int32_t>(cpu.fpul)); }
// fsrra
float reciprocal_sqrt(float value) { return 1.0f / std::sqrt(value); }

// addc rN,rN: rN = rN * 2 + T, T = the bit shifted out.
void add_with_carry_self(Sh4Ctx& cpu, uint32_t& value) {
    const uint32_t carry = value >> 31;
    value = (value << 1) + cpu.t;
    cpu.t = carry;
}
// dt rN
void decrement_and_test(Sh4Ctx& cpu, uint32_t& value) {
    value -= 1;
    cpu.t = value == 0;
}
// shar rN
uint32_t shift_arithmetic_right(Sh4Ctx& cpu, uint32_t value) {
    cpu.t = value & 1;
    return static_cast<uint32_t>(static_cast<int32_t>(value) >> 1);
}

// The vertex's clip word against the near-plane word, two bits into r4: `cmp/hi r10,rW ; addc r4,r4 ; cmp/pl rW ;
// addc r4,r4`.
void shift_in_clip_bits(Sh4Ctx& cpu, uint32_t clipWord) {
    cpu.t = clipWord > cpu.r[10];
    add_with_carry_self(cpu, cpu.r[4]);
    cpu.t = static_cast<int32_t>(clipWord) > 0;
    add_with_carry_self(cpu, cpu.r[4]);
}

// `mov rN,r0 ; shar r0 ; mov.l r0,@r12 ; pref @r12 ; add #32,r12` (r0 / r1 keep the shifted address): the store-
// queue block that closes a run.
void close_run(Sh4Ctx& cpu, int reg) {
    uint32_t* const r = cpu.r;
    r[reg] = shift_arithmetic_right(cpu, r[12]);
    bus::store<uint32_t>(r[12], r[reg]);
    mem_pref(r[12]);
    r[12] += 32;
}

// 0C048A42 / 0C048B5E..0C048BB0: three vectors of three s16 values at `source` (each shifted into a float's high
// half, bit for bit, the fourth component 0) transformed by XMTRX into fv0, fv1, fv2.
void transform_three_s16_vectors(Sh4Ctx& cpu, uint32_t& source) {
    uint32_t* const r = cpu.r;
    uint32_t* const fu = cpu.fr.u;
    for (int v = 0; v < 3; ++v) {
        const int base = v * 4;
        r[0] = load_s16_post(source);
        r[1] = load_s16_post(source);
        r[2] = load_s16_post(source);
        fu[base + 3] = 0;           // fldi0
        r[0] <<= 16;
        cpu.fpul = r[0];
        r[1] <<= 16;
        fu[base] = cpu.fpul;        // fsts FPUL,frN
        r[2] <<= 16;
        cpu.fpul = r[1];
        fu[base + 1] = cpu.fpul;
        cpu.fpul = r[2];
        fu[base + 2] = cpu.fpul;
        op_ftrv(&cpu, v);
    }
}

// 0C048A9A..0C048ACA / 0C048BB2..0C048BDC: the 3x3 block of fv0..fv2 transposed through FPUL, fv3 = (row, 0)
// transformed in the other bank, and the result moved back - with FPSCR.SZ flipped four times (net once) and the
// banks swapped twice. The integer loads 0C048A40 interleaves here are done by its caller before.
void transpose_and_transform_fourth(Sh4Ctx& cpu) {
    uint32_t* const fu = cpu.fr.u;
    move_float(cpu, 13, 12);
    move_float(cpu, 15, 14);
    fschg(cpu);
    cpu.fpul = fu[1];
    move_float(cpu, 4, 1);
    fu[4] = cpu.fpul;
    cpu.fpul = fu[2];
    move_float(cpu, 8, 2);
    fu[8] = cpu.fpul;
    cpu.fpul = fu[6];
    move_float(cpu, 9, 6);
    fu[9] = cpu.fpul;
    frchg(cpu);
    fu[15] = 0;
    op_ftrv(&cpu, 3);
    fschg(cpu);
    frchg(cpu);
    move_float(cpu, 13, 4);
    move_float(cpu, 15, 6);
    move_float(cpu, 12, 13);
    move_float(cpu, 14, 15);
    fschg(cpu);
}

// 0C048ACC..0C048B34 / 0C048BDE..0C048C3A: the normal in fr4..fr6 packed into a word: r2 = the octant's halfword
// from 0C048C58 (with fr5's angle in its high half when fr5 >= 0), adjusted by the byte table entry of the two other
// components' ratio, negated when r2's low bit is set; FPUL = the elevation term (ftrc of fr3). r0 / r1 / r5 / fr0 /
// fr3..fr6 are left as the original leaves them.
void pack_normal(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t* const fu = cpu.fr.u;
    fu[3] = 0;
    cpu.t = f[3] > f[4];
    fu[4] &= kAbsMask;
    r[5] = cpu.t;
    cpu.t = f[3] > f[6];
    fu[6] &= kAbsMask;
    add_with_carry_self(cpu, r[5]);
    cpu.t = f[6] > f[4];
    r[0] = kNormalTable;
    cpu.fpul = fu[6];
    if (cpu.t) {   // bf 0C048AEE not taken: fr4 / fr6 swapped
        move_float(cpu, 4, 6);
        fu[4] = cpu.fpul;
    }
    add_with_carry_self(cpu, r[5]);
    f[6] /= f[4];
    r[5] += r[5];
    r[2] = load_s16(r[5] + r[0]);
    r[0] = kNormalConstants;
    load_float_post(cpu, 0, r[0]);
    load_float_post(cpu, 4, r[0]);
    cpu.t = f[3] > f[5];
    load_float_post(cpu, 3, r[0]);
    r[1] = bus::load<uint32_t>(r[0]);
    r[0] -= 4;
    if (!cpu.t) {   // bt 0C048B16 not taken: fr5 >= 0
        f[3] *= f[5];
        r[2] <<= 16;
        cpu.fpul = op_ftrc(f[3]);
        r[5] = cpu.fpul;
        r[5] += r[5];
        r[2] = r[2] >> 16 | r[5] << 16;   // xtrct r5,r2
    }
    f[4] = f[0] * f[6] + f[4];
    load_float(cpu, 6, r[0]);
    f[5] *= f[5];
    cpu.t = r[2] & 1;   // shlr r2
    r[2] >>= 1;
    cpu.fpul = op_ftrc(f[4]);
    fu[3] = kOneBits;
    f[3] -= f[5];
    r[0] = cpu.fpul;
    f[3] = std::sqrt(f[3]);
    r[0] &= 0xFF;   // extu.b
    r[1] = static_cast<uint32_t>(static_cast<int32_t>(bus::load<int8_t>(r[1] + r[0])));
    f[3] *= f[6];
    if (cpu.t) r[1] = 0u - r[1];
    r[2] += r[1];
    cpu.fpul = op_ftrc(f[3]);
}

// How a visible run (0C0488FC..0C04896C) ends.
enum class RunEnd {
    StripDone,   // the strip's vertices are used up (r7 reached 0): 0C0489BC
    NearPlane,   // the next vertex crosses the near plane: 0C04899A (engine_transform_pair_fr8_src_r8)
    Culled,      // the next triangle faces away: 0C04899E
};

// A visible run: the triangle's first two vertices through 0C048A00, then each further vertex through 0C048A40
// while its triangle stays visible and in front of the near plane.
RunEnd emit_visible_run(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t* const fu = cpu.fr.u;
    r[2] = r[14];
    r[2] += static_cast<uint32_t>(-48);
    r[5] = r[8];
    jump_to_subroutine(kFirstVertices, 0x0C048904);
    mem_pref(r[12]);
    r[12] += 32;
    r[2] = r[14];
    r[2] += static_cast<uint32_t>(-24);
    r[5] = r[9];
    jump_to_subroutine(kFirstVertices, 0x0C048910);
    r[8] = r[9];
    r[9] = r[6];
    jump_to_subroutine(kScaledVertex, 0x0C048916);
    decrement_and_test(cpu, r[7]);
    r[0] = load_s16(r[14]);
    if (cpu.t) return RunEnd::StripDone;
    for (;;) {   // 0C04891C
        r[14] += 2;
        r[0] <<= 2;
        r[0] <<= 2;
        r[6] = r[0];
        load_float(cpu, 8, r[13] + r[0]);
        r[6] += r[13];
        r[2] = bus::load<uint32_t>(r[6] + 8);
        load_float(cpu, 4, r[9]);
        load_float(cpu, 0, r[8]);
        cpu.t = r[2] > r[10];
        add_with_carry_self(cpu, r[4]);
        move_float(cpu, 4, 6);
        f[6] -= f[8];
        cpu.t = static_cast<int32_t>(r[2]) > 0;
        add_with_carry_self(cpu, r[4]);
        r[3] ^= r[4];
        r[0] = r[4];
        f[1] -= f[9];
        cpu.t = (r[0] & 16) == 0;
        f[7] -= f[9];
        r[2] = cpu.t;
        f[0] -= f[8];
        fu[6] ^= kSignBit;
        f[6] *= f[1];
        r[1] = 1;
        f[6] = f[0] * f[7] + f[6];
        cpu.t = (r[3] & r[1]) == 0;
        fu[0] = 0;
        if (!cpu.t) fu[6] ^= kSignBit;
        cpu.t = f[6] > f[0];
        r[3] ^= r[2];
        const bool facesAway = cpu.t;   // bt/s 0C04899E ...
        cpu.t = (r[0] & 2) == 0;        // ... tst #2,r0 in its delay slot
        if (facesAway) return RunEnd::Culled;
        if (!cpu.t) return RunEnd::NearPlane;
        r[8] = r[9];
        r[9] = r[6];
        jump_to_subroutine(kScaledVertex, 0x0C048968);
        decrement_and_test(cpu, r[7]);
        r[0] = load_s16(r[14]);
        if (cpu.t) return RunEnd::StripDone;
        loop_back_edge(0x0C04891C);
    }
}

}  // namespace

// engine_transform_s16_vertex_run @0C048840: r4 = the command - at +4 a strip count (r11), then per strip a signed
// vertex count (r7; its sign selects the winding) and the strip's packed records (vertex indices into r13 every 24
// bytes); emits the visible triangles' TA vertices through the store queue at r12 (stored back through r3_bank) and
// returns r4 past the command.
void transform_s16_vertex_run(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t* const fu = cpu.fr.u;
    r[2] = kMatrixStack;
    r[1] = kLightRecords;
    push(cpu, r[14]);
    r[14] = r[4];
    push(cpu, cpu.pr);
    cpu.fpul = fu[3];   // flds fr3,FPUL: the coordinate scale, fr15 of the other bank below
    r[14] += 4;
    r[2] = bus::load<uint32_t>(r[2] + 8);
    r[11] = load_s16_post(r[14]);
    frchg(cpu);
    r[2] += static_cast<uint32_t>(-32);
    load_float_post(cpu, 8, r[2]);
    load_float_post(cpu, 9, r[2]);
    load_float(cpu, 10, r[2]);
    r[2] += static_cast<uint32_t>(-40);
    load_float_post(cpu, 0, r[2]);
    load_float_post(cpu, 1, r[2]);
    load_float(cpu, 2, r[2]);
    r[2] += 8;
    load_float_post(cpu, 4, r[2]);
    load_float_post(cpu, 5, r[2]);
    r[1] += 64;
    load_float(cpu, 6, r[2]);
    load_float_post(cpu, 12, r[1]);
    load_float_post(cpu, 13, r[1]);
    load_float(cpu, 14, r[1]);
    fschg(cpu);
    fu[15] = cpu.fpul;
    frchg(cpu);
    r[7] = load_s16_post(r[14]);
    for (;;) {   // 0C04887C: a strip
        r[8] = load_s16(r[14]);
        r[1] = 4;
        r[0] = load_s16(r[14] + 24);
        r[5] = 0;
        cpu.t = static_cast<int32_t>(r[7]) >= 0;
        r[8] = op_shld(r[8], r[1]);
        if (!cpu.t) r[7] = 0u - r[7];
        r[3] = cpu.t;
        r[0] = op_shld(r[0], r[1]);
        r[8] += r[13];
        r[9] = r[0];
        load_float(cpu, 0, r[8]);
        r[9] += r[13];
        r[2] = bus::load<uint32_t>(r[8] + 8);
        load_float(cpu, 4, r[9]);
        r[14] += 48;
        r[1] = bus::load<uint32_t>(r[9] + 8);
        cpu.t = r[2] > r[10];
        r[7] += static_cast<uint32_t>(-2);
        r[4] = cpu.t;
        cpu.t = static_cast<int32_t>(r[2]) > 0;
        add_with_carry_self(cpu, r[4]);
        r[3] ^= r[4];
        cpu.t = r[1] > r[10];
        r[6] = load_s16_post(r[14]);
        add_with_carry_self(cpu, r[4]);
        cpu.t = static_cast<int32_t>(r[1]) > 0;
        add_with_carry_self(cpu, r[4]);
        r[3] ^= r[4];

        bool closeOpenRun = false;   // leave through 0C0489BC (close a run left open) rather than 0C0489CA
        for (;;) {   // 0C0488B8: a vertex
            r[6] <<= 2;
            r[6] <<= 2;
            r[6] += r[13];
            r[2] = bus::load<uint32_t>(r[6] + 8);
            load_float(cpu, 8, r[6]);
            shift_in_clip_bits(cpu, r[2]);
            r[3] ^= r[4];
            r[0] = r[4];
            cpu.t = (r[0] & 16) == 0;
            r[2] = cpu.t;
            r[0] &= 42;
            cpu.t = r[0] == 42;
            move_float(cpu, 4, 6);
            bool skip = cpu.t;   // bt/s 0C048984: all three behind the near plane ...
            f[6] -= f[8];        // ... fsub fr8,fr6 in its delay slot
            if (!skip) {
                f[1] -= f[9];
                f[7] -= f[9];
                f[0] -= f[8];
                fu[6] ^= kSignBit;
                f[6] *= f[1];
                r[1] = 1;
                f[6] = f[0] * f[7] + f[6];
                cpu.t = (r[3] & r[1]) == 0;
                fu[0] = 0;
                if (!cpu.t) fu[6] ^= kSignBit;
                cpu.t = f[6] > f[0];
                skip = cpu.t;                  // bt/s 0C048984: facing away ...
                cpu.t = (r[0] & 42) == 0;      // ... tst #0x2a,r0 in its delay slot
                if (!skip) {
                    r[3] ^= r[2];
                    if (cpu.t) {   // bf 0C048972 not taken: wholly in front of the near plane
                        const RunEnd end = emit_visible_run(cpu);
                        if (end == RunEnd::StripDone) {
                            closeOpenRun = true;
                            break;
                        }
                        if (end == RunEnd::NearPlane) jump_to_subroutine(kNearPlaneVertex, 0x0C04899E);
                        // 0C04899E: close the run and step to the next vertex.
                        close_run(cpu, 1);   // 0C04899E/A0/A8/AC/B2, moved before the float moves (no shared state)
                        move_float(cpu, 4, 0);
                        r[8] = r[9];
                        move_float(cpu, 8, 4);
                        r[14] += 22;
                        decrement_and_test(cpu, r[7]);
                        r[9] = r[6];
                        const bool last = cpu.t;      // bf/s 0C0488B8 ...
                        r[6] = load_s16_post(r[14]);  // ... mov.w @r14+,r6 in its delay slot
                        if (!last) {
                            loop_back_edge(0x0C0488B8);
                            continue;
                        }
                        r[14] += static_cast<uint32_t>(-2);
                        closeOpenRun = false;
                        break;
                    }
                    // Crossing the near plane: the mode dispatch emits the clipped triangle.
                    jump_to_subroutine(kModeDispatch, 0x0C048976);
                    r[0] = shift_arithmetic_right(cpu, r[12]);
                    r[2] = 0;
                    bus::store<uint32_t>(r[12], r[0]);
                    r[5] = 0;
                    mem_pref(r[12]);
                    r[12] += 32;
                }
            }
            // 0C048984: the next vertex, nothing emitted for this triangle.
            r[3] ^= r[2];
            move_float(cpu, 4, 0);
            r[8] = r[9];
            move_float(cpu, 8, 4);
            decrement_and_test(cpu, r[7]);
            r[14] += 22;
            r[9] = r[6];
            r[6] = load_s16_post(r[14]);
            if (!cpu.t) {
                loop_back_edge(0x0C0488B8);
                continue;
            }
            r[14] += static_cast<uint32_t>(-2);
            closeOpenRun = true;
            break;
        }
        if (closeOpenRun) {   // 0C0489BC
            cpu.t = r[5] == 0;
            if (!cpu.t) close_run(cpu, 0);
        }
        // 0C0489CA: the next strip.
        decrement_and_test(cpu, r[11]);
        if (cpu.t) break;
        r[7] = load_s16_post(r[14]);
        loop_back_edge(0x0C04887C);
    }
    r[1] = cpu.rbank[3];
    bus::store<uint32_t>(r[1], r[12]);
    move_float(cpu, 15, 2);
    fschg(cpu);
    r[4] = r[14];
    cpu.pr = pop(cpu);
    r[14] = pop(cpu);
}

// engine_load_s16_vec3_scaled @0C048A40 (r14 = the packed vertex: a word, then position, normal and a third s16
// vector; r6 = the transformed position; fr15 = the coordinate scale): transforms the three vectors, packs the
// normal, and writes a TA vertex backwards from r12 + 60 - the position (fr0..fr2 from r6), the scaled s16
// coordinates from the vertex's first two halfwords (fr8, fr9), the gbr word at +96 and the packed normal; leaves
// r12 at the address it stored as the parameter word and r14 22 bytes on (its pushed copy is popped into r2).
void load_s16_vec3_scaled(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    push(cpu, r[14]);
    r[14] += 4;
    transform_three_s16_vectors(cpu, r[14]);
    mem_pref(r[12]);
    // Hoisted out of the FPU shuffle (no shared state): mov.l @r15+,r2 (0C048AA0), mov.w @r2+,r1 (0C048ABA),
    // mov.w @r2,r2 (0C048ABE).
    r[2] = pop(cpu);
    r[1] = load_s16_post(r[2]);
    r[2] = load_s16(r[2]);
    transpose_and_transform_fourth(cpu);
    // 0C048AD2 / 0C048ADC: the two coordinates (FPUL is reloaded by pack_normal before it is read).
    cpu.fpul = r[2];
    f[9] = fpul_to_float(cpu);
    cpu.fpul = r[1];
    f[8] = fpul_to_float(cpu);
    pack_normal(cpu);
    // 0C048AF4 / 0C048AF8 (fr15 and fr8 / fr9 are not touched by pack_normal).
    f[9] *= f[15];
    f[8] *= f[15];
    r[5] = r[6];
    r[0] = cpu.fpul;
    r[0] <<= 8;
    r[2] |= r[0];
    r[0] = bus::load<uint32_t>(cpu.gbr + kGbrVertexWord);
    load_float_post(cpu, 0, r[5]);
    load_float_post(cpu, 1, r[5]);
    r[12] += 60;
    load_float(cpu, 2, r[5]);
    bus::store<uint32_t>(r[12], r[2]);
    push_word(r[0], r[12]);
    push_float(cpu, 9, r[12]);
    push_float(cpu, 8, r[12]);
    push_float(cpu, 2, r[12]);
    push_float(cpu, 1, r[12]);
    push_float(cpu, 0, r[12]);
    fschg(cpu);
    push_word(r[12], r[12]);
}

// engine_load_s16_vec3_from_r5 @0C048B5C (r5 = the packed vertex): transforms its three s16 vectors and returns
// the packed normal in r0 (the high byte from FPUL << 8, the low bits from r2).
void load_s16_vec3_from_r5(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[5] += 4;
    transform_three_s16_vectors(cpu, r[5]);
    transpose_and_transform_fourth(cpu);
    pack_normal(cpu);
    fschg(cpu);
    r[0] = cpu.fpul;
    r[0] <<= 8;
    r[0] |= r[2];
}

// engine_transform_pair_fr8_src_r8 @0C048F5C (r14 = the packed vertex, r8 / r9 / r6 = the transformed vertices of
// the edge's ends and the next one, fr15 = the coordinate scale): the vertex where the edge crosses the near plane
// (the interpolation factor from the clip words, 1/w and the coordinates interpolated), written as two TA vertices
// at r12 (r12 left 4 bytes before the second); reloads fr4 / fr8 for the run from r9 / r6.
void transform_pair_fr8_src_r8(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t* const fu = cpu.fr.u;
    push(cpu, cpu.pr);
    r[5] = r[14];
    jump_to_subroutine(kVectorsFromR5, 0x0C048F62);
    push(cpu, r[0]);
    r[0] = 8;
    load_float(cpu, 8, r[8]);
    r[2] = r[14];
    load_float(cpu, 0, r[8] + r[0]);
    r[2] += static_cast<uint32_t>(-48);
    fu[10] = kOneBits;
    r[1] = load_s16_post(r[2]);
    f[10] /= f[0];
    r[2] = load_s16(r[2]);
    load_float(cpu, 2, r[6] + r[0]);
    load_float(cpu, 6, r[6]);
    cpu.fpul = r[1];
    f[12] = fpul_to_float(cpu);
    mem_pref(r[12]);
    fu[0] = 0;
    cpu.t = f[0] > f[2];
    cpu.fpul = r[2];
    f[2] *= f[2];
    r[2] = r[14];
    f[13] = fpul_to_float(cpu);
    r[1] = load_s16_post(r[2]);
    f[2] = reciprocal_sqrt(f[2]);
    r[2] = load_s16(r[2]);
    f[12] *= f[15];
    load_float(cpu, 4, r[9]);
    f[13] *= f[15];
    fschg(cpu);
    cpu.fpul = r[1];
    load_float(cpu, 3, r[9] + r[0]);
    r[0] = bus::load<uint32_t>(cpu.gbr + kGbrClipColour);
    f[11] = fpul_to_float(cpu);
    cpu.fpul = r[2];
    f[14] = fpul_to_float(cpu);
    cpu.fpul = r[0];
    if (cpu.t) fu[2] ^= kSignBit;   // bf 0C048FAC not taken
    fu[0] = cpu.fpul;
    f[0] -= f[2];
    r[2] = r[14];
    f[8] *= f[10];
    r[2] += static_cast<uint32_t>(-24);
    f[9] *= f[10];
    r[1] = load_s16_post(r[2]);
    f[10] -= f[2];
    cpu.fpul = fu[0];
    f[11] *= f[15];
    r[2] = load_s16(r[2]);
    f[14] *= f[15];
    f[0] /= f[10];
    r[12] += 60;
    f[7] *= f[2];
    r[5] = pop(cpu);
    f[6] *= f[2];
    r[0] = bus::load<uint32_t>(cpu.gbr + kGbrVertexWord);
    fu[1] = 0;
    cpu.t = f[1] > f[3];
    f[3] *= f[3];
    f[13] -= f[14];
    bus::store<uint32_t>(r[12], r[5]);
    f[12] -= f[11];
    f[9] -= f[7];
    f[8] -= f[6];
    push_word(r[0], r[12]);
    f[3] = reciprocal_sqrt(f[3]);
    move_float(cpu, 7, 1);
    f[1] = f[0] * f[9] + f[1];
    move_float(cpu, 6, 9);
    f[9] = f[0] * f[8] + f[9];
    move_float(cpu, 14, 8);
    f[8] = f[0] * f[13] + f[8];
    move_float(cpu, 11, 13);
    f[13] = f[0] * f[12] + f[13];
    fu[0] = cpu.fpul;
    cpu.fpul = r[10];
    fu[12] = cpu.fpul;
    f[1] *= f[12];
    push_float(cpu, 8, r[12]);
    f[9] *= f[12];
    push_float(cpu, 13, r[12]);
    if (cpu.t) fu[3] ^= kSignBit;   // bf 0C049006 not taken
    f[5] *= f[3];
    cpu.fpul = r[2];
    f[4] *= f[3];
    push_word(r[10], r[12]);
    f[3] -= f[2];
    push_float(cpu, 1, r[12]);
    f[8] = fpul_to_float(cpu);
    cpu.fpul = r[1];
    f[1] = fpul_to_float(cpu);
    push_float(cpu, 9, r[12]);
    f[0] /= f[3];
    push_word(r[12], r[12]);
    f[8] *= f[15];
    mem_pref(r[12]);
    f[1] *= f[15];
    f[5] -= f[7];
    r[12] += 44;
    f[4] -= f[6];
    cpu.pr = pop(cpu);
    f[8] -= f[14];
    bus::store<uint32_t>(r[12] + 12, r[0]);
    f[1] -= f[11];
    bus::store<uint32_t>(r[12], r[10]);
    f[7] = f[0] * f[5] + f[7];
    bus::store<uint32_t>(r[12] + 16, r[5]);
    f[6] = f[0] * f[4] + f[6];
    f[14] = f[0] * f[8] + f[14];
    r[12] += 8;
    f[11] = f[0] * f[1] + f[11];
    f[7] *= f[12];
    r[0] = static_cast<uint32_t>(-4);
    f[6] *= f[12];
    store_float(cpu, 14, r[12]);
    store_float(cpu, 11, r[12] + r[0]);
    r[12] += static_cast<uint32_t>(-12);
    store_float(cpu, 7, r[12]);
    push_float(cpu, 6, r[12]);
    fschg(cpu);
    r[12] += static_cast<uint32_t>(-4);
    load_float(cpu, 4, r[9]);
    load_float(cpu, 8, r[6]);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C048840, engine_transform_s16_vertex_run, game::gfx::transform_s16_vertex_run)
VS2_GAME_FUNCTION(0x0C048A40, engine_load_s16_vec3_scaled, game::gfx::load_s16_vec3_scaled)
VS2_GAME_FUNCTION(0x0C048B5C, engine_load_s16_vec3_from_r5, game::gfx::load_s16_vec3_from_r5)
VS2_GAME_FUNCTION(0x0C048F5C, engine_transform_pair_fr8_src_r8, game::gfx::transform_pair_fr8_src_r8)
