// The near-plane clippers of the model emitters' vertex pipelines (eight copies of one hand-written routine, one per
// vertex format: base 0C041160, lit 0C041554, fog 0C041868, pair 0C041B94, span 0C041ED0, run 0C04220C, strip
// 0C042568, quad 0C042880). The emitter hands over one triangle whose vertices cross the near plane; the clipper
// sends the triangle's part in front of it to the TA through the store queue at r12 as 32-byte vertices:
//
//   block   (0C041554 ...)  saves every register, keeps the three vertices' index records (r8 at the call, the
//                           record of vertex 2 and 3 follow `stride` bytes apart) and positions (fr4..fr6, fr8..fr10,
//                           fr12..fr14, saved in the block's frame) and, by the three side bits in r4, runs the
//                           steps of one of six cases; restores everything but r12 (the queue pointer, advanced)
//   vertex  (0C0413DC ...)  loads one vertex of the frame (r0 = slot of its index record, r1 = slot of its
//                           position) and sends it
//   edge    (0C0413F4 ...)  loads two (r0/r1 and r2/r3), interpolates the point where the edge meets the near plane
//                           (0C04143C, and the colour 0C041488 in the formats that have one) and sends it
//   send    (0C041380 ...)  writes the vertex record from the registers to the store queue and flushes it (pref);
//                           r4 = PCW (r12 in a vertex that continues the strip, the bank-1 r4 = end-of-strip PCW in a
//                           strip's last one)
//
// Register protocol (hand-written, so every rewrite here is register-level and changes exactly the registers the
// original changes): r14 = the block's frame (pr, fr0..fr15, r0..r14 pushed; offsets 20 / 36 / 52 hold fr4 / fr8 /
// fr12 = the three positions, 100 / 104 / 108 the index records' pointers), r12 = store-queue pointer, r15 = the
// frame's stack, r4 = PCW, fr3 = the near limit (the float at 0C20E19C in the edges), fr15 = the scale of 16-bit
// u/v. The routines run with FPSCR.SZ = 0 (single moves); with SZ = 1 they stop (require_single_moves), as the other
// libshinobi stage rewrites do.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sdk/shinobi_fpu.h"

namespace vs2::game::gfx {
namespace {

using namespace sdk::shinobi;

constexpr uint32_t kColourMode = 0x0C045CC0;        // when non-zero the vertex colour's alpha is scaled
constexpr uint32_t kAlphaBase = 0x0C20F224;         // the alpha (float) the scale multiplies
constexpr uint32_t kAlphaScale = 0x0C045CC4;        // float
constexpr uint32_t kStripFade = 0x0C045CC8;         // strip format: a 16-bit factor for the colour's top byte
constexpr uint32_t kRecordTable = 0x0C20E1B8;       // pointer to the table of 16-byte-per-vertex words (index * 8)
constexpr uint32_t kNearReciprocal = 0x0C20E19C;    // float given to 0C04143C in fr3
constexpr uint32_t kWriterSelect = 0x0C045CEC;      // lit / pair / run: non-zero selects the second writer
constexpr uint32_t kStoreWord = 0x0C047166;         // gfx_model_specular_term: fr0 in, the specular term out
constexpr uint32_t kColourScaleConstants = 0x0C04153C;   // 1/255 (0x3B808080), 255.0 (0x437F0000)

constexpr uint32_t kInterpolate = 0x0C04143C;       // gfx_vclip_interpolate_edge
constexpr uint32_t kBlendColour = 0x0C041488;       // gfx_vclip_blend_colour

uint32_t sx16(uint32_t address) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(R16(address)))); }

// fmov.s fr_n,@-r12 and mov.l rN,@-r12 on the store-queue pointer.
void qword(uint32_t& queue, uint32_t value) { push_word(value, queue); }

// `mov.w @(offset,r8),r0; lds r0,fpul; float FPUL,frN; fmul frS,frN`: a 16-bit value scaled to a float.
void short_to_float(Sh4Ctx& cpu, uint32_t address, int n, int scale) {
    cpu.r[0] = sx16(address);
    cpu.fpul = cpu.r[0];
    cpu.fr.f[n] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    cpu.fr.f[n] *= cpu.fr.f[scale];
}

// `mov.l @(r0,r14),r8; mov.w @r8,r3; mov.l @pool,r2; shll2 r3; mov.l @r2,r0; shll r3; mov.l @(r0,r3),r5`: the record
// word of the vertex whose index record is in frame slot r0.
void load_record_word(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[8] = R32(r[14] + r[0]);
    r[3] = sx16(r[8]);
    r[2] = kRecordTable;
    r[3] <<= 2;
    r[0] = R32(r[2]);
    r[3] <<= 1;
    r[5] = R32(r[0] + r[3]);
}

// `add r14,r1; fmov.s @r1+,fr4; fmov.s @r1+,fr5; fmov.s @r1+,fr6`
void load_position(Sh4Ctx& cpu, uint32_t& pointer, int first) {
    pointer += cpu.r[14];
    pop_single(cpu, first, pointer);
    pop_single(cpu, first + 1, pointer);
    pop_single(cpu, first + 2, pointer);
}

// The alpha scaling the senders share: `r1 = (alpha * scale) as an integer << 24, r5 |= r1`.
void scale_alpha(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[1] = kAlphaBase;
    cpu.fr.u[0] = R32(r[1]);
    r[1] = kAlphaScale;
    cpu.fr.u[2] = R32(r[1]);
    cpu.fr.f[0] *= cpu.fr.f[2];
    cpu.fpul = op_ftrc(cpu.fr.f[0]);
    r[1] = cpu.fpul;
    r[1] <<= 16;
    r[1] <<= 8;
    r[5] |= r[1];
}

// The sender's end: `pref @r12; rts; add #32,r12`.
void flush_record(Sh4Ctx& cpu) {
    mem_pref(cpu.r[12]);
    cpu.r[12] += 32;
}

// ---------------------------------------------------------------------------------------------------------------
// The shared helpers.

// 0C04143C: the point where an edge meets the near plane. In: fr4..fr6 and fr8..fr10 = the two ends' positions
// (x, y, w), fr3 = the near limit, fr0, fr1 / fr11, fr12 = the ends' u v. Out: fr4, fr5 = x, y of the point over its
// w, fr8, fr9 = its u v, fr13 / fr7 = the two ends' weights.
void interpolate_edge(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vclip_interpolate_edge: FPSCR.SZ = 1");
    float* const f = cpu.fr.f;
    uint32_t* const u = cpu.fr.u;
    u[2] = kOneBits;
    f[2] /= f[6];
    u[7] = u[2];
    f[4] *= f[2];
    f[5] *= f[2];
    u[2] = kOneBits;
    f[2] /= f[10];
    u[13] = u[2];
    f[8] *= f[2];
    f[9] *= f[2];
    f[7] -= f[3];
    f[13] -= f[3];
    u[7] &= 0x7FFFFFFFu;
    u[13] &= 0x7FFFFFFFu;
    u[2] = u[7];
    f[2] += f[13];
    f[7] /= f[2];
    f[13] /= f[2];
    f[4] *= f[13];
    f[5] *= f[13];
    f[8] *= f[7];
    f[9] *= f[7];
    f[4] += f[8];
    f[5] += f[9];
    u[6] = kOneBits;
    f[6] /= f[3];
    f[4] *= f[6];
    f[5] *= f[6];
    f[0] *= f[13];
    f[1] *= f[13];
    f[11] *= f[7];
    f[12] *= f[7];
    f[11] += f[0];
    f[12] += f[1];
    u[8] = u[11];
    u[9] = u[12];
}

// 0C041488: the colour at the point: r6 / r7 = the two ends' colours (ARGB bytes, r6 first), fr13 / fr7 = their
// weights; the result is the blended colour in r5.
void blend_colour(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vclip_blend_colour: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    const auto to_float = [&](int n, uint32_t value) {
        cpu.fpul = value;
        f[n] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    };
    r[0] = kColourScaleConstants;
    cpu.fr.u[14] = pop_word(r[0]);
    r[1] = 1;
    r[1] <<= 8;
    r[1] += static_cast<uint32_t>(-1);
    r[3] = r[6];
    r[3] &= r[1];
    to_float(0, r[3]);
    f[0] *= f[14];
    r[3] = r[6];
    r[3] >>= 8;
    r[3] &= r[1];
    to_float(1, r[3]);
    f[1] *= f[14];
    r[3] = r[6];
    r[3] >>= 16;
    r[3] &= r[1];
    to_float(2, r[3]);
    f[2] *= f[14];
    r[6] >>= 16;
    r[6] >>= 8;
    r[6] &= r[1];
    to_float(3, r[6]);
    f[3] *= f[14];
    r[3] = r[7];
    r[3] &= r[1];
    to_float(10, r[3]);
    f[10] *= f[14];
    r[3] = r[7];
    r[3] >>= 8;
    r[3] &= r[1];
    to_float(11, r[3]);
    f[11] *= f[14];
    r[3] = r[7];
    r[3] >>= 16;
    r[3] &= r[1];
    to_float(12, r[3]);
    f[12] *= f[14];
    f[0] *= f[13];
    f[1] *= f[13];
    f[2] *= f[13];
    f[3] *= f[13];
    r[7] >>= 16;
    r[7] >>= 8;
    r[7] &= r[1];
    to_float(13, r[7]);
    f[14] *= f[13];
    f[10] *= f[7];
    f[11] *= f[7];
    f[12] *= f[7];
    f[14] *= f[7];
    f[0] += f[10];
    f[1] += f[11];
    f[2] += f[12];
    f[3] += f[14];
    cpu.fr.u[10] = pop_word(r[0]);
    f[0] *= f[10];
    cpu.fpul = op_ftrc(f[0]);
    r[3] = cpu.fpul;
    f[1] *= f[10];
    r[3] &= r[1];
    cpu.fpul = op_ftrc(f[1]);
    r[5] = cpu.fpul;
    f[2] *= f[10];
    r[5] &= r[1];
    cpu.fpul = op_ftrc(f[2]);
    r[6] = cpu.fpul;
    f[3] *= f[10];
    r[6] &= r[1];
    cpu.fpul = op_ftrc(f[3]);
    r[7] = cpu.fpul;
    r[7] &= r[1];
    r[7] <<= 16;
    r[7] <<= 8;
    r[6] <<= 16;
    r[5] <<= 8;
    r[5] |= r[7];
    r[5] |= r[6];
    r[5] |= r[3];
}

// ---------------------------------------------------------------------------------------------------------------
// The senders. Words of a vertex, in memory order: PCW, x, y, z, u, v, base colour, offset colour; a skipped word
// (`add #-4,r12`) keeps what the queue held.

// 0C041380 (base): x y z, u = 0, v skipped, colour r5 (alpha scaled when the mode word is non-zero), offset 0.
void send_base(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_write_record: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    r[0] = R32(kColourMode);
    cpu.t = r[0] == 0;
    if (!cpu.t) scale_alpha(cpu);
    r[12] += 28;
    r[0] = 0;
    W32(r[12], r[0]);
    qword(r[12], r[5]);
    r[12] += static_cast<uint32_t>(-4);
    qword(r[12], r[0]);
    push_single(cpu, 6, r[12]);
    push_single(cpu, 5, r[12]);
    push_single(cpu, 4, r[12]);
    qword(r[12], r[4]);
    flush_record(cpu);
}

// 0C041A88 (fog): x y z, u v = fr8 fr9, colour r5, offset 0.
void send_fog(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_index_check: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    r[0] = R32(kColourMode);
    cpu.t = r[0] == 0;
    if (!cpu.t) scale_alpha(cpu);
    r[12] += 28;
    r[0] = 0;
    W32(r[12], r[0]);
    qword(r[12], r[5]);
    push_single(cpu, 9, r[12]);
    push_single(cpu, 8, r[12]);
    push_single(cpu, 6, r[12]);
    push_single(cpu, 5, r[12]);
    push_single(cpu, 4, r[12]);
    qword(r[12], r[4]);
    flush_record(cpu);
}

// The packed u, v of the span and run formats: fr8 / fr9 hold a 16-bit pair each in their bit patterns; r1 = the high
// halves (fr8's) over the low ones (fr9's), as `flds / sts fpul / shlr16 / xtrct`.
void pack_uv(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    cpu.fpul = cpu.fr.u[8];
    r[0] = cpu.fpul;
    cpu.fpul = cpu.fr.u[9];
    r[1] = cpu.fpul;
    r[0] >>= 16;
    r[1] = (r[1] >> 16) | (r[0] << 16);
}

// 0C0420F0 (span): x y z, packed u v (r1), colour r5, offset 0.
void send_span(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_span_check: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    r[0] = R32(kColourMode);
    cpu.t = r[0] == 0;
    if (!cpu.t) scale_alpha(cpu);
    r[12] += 28;
    pack_uv(cpu);
    r[0] = 0;
    W32(r[12], r[0]);
    qword(r[12], r[5]);
    r[12] += static_cast<uint32_t>(-4);
    qword(r[12], r[1]);
    push_single(cpu, 6, r[12]);
    push_single(cpu, 5, r[12]);
    push_single(cpu, 4, r[12]);
    qword(r[12], r[4]);
    flush_record(cpu);
}

// 0C042788 (strip): x y z, u v = fr8 fr9, colour r5 (its top byte scaled by the 16-bit fade at 0C045CC8 when the
// mode word is non-zero).
void send_strip(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_strip_store: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    r[0] = R32(kColourMode);
    cpu.t = r[0] == 0;
    if (!cpu.t) {
        r[1] = R32(kStripFade);
        r[2] = r[5];
        r[2] >>= 16;
        r[2] >>= 8;
        cpu.macl = static_cast<uint32_t>(static_cast<uint16_t>(r[2])) * static_cast<uint32_t>(static_cast<uint16_t>(r[1]));
        r[2] = cpu.macl;
        r[2] >>= 8;
        r[2] <<= 8;
        r[2] <<= 16;
        r[5] <<= 8;
        r[5] >>= 8;
        r[5] |= r[2];
    }
    r[12] += 28;
    qword(r[12], r[5]);
    push_single(cpu, 9, r[12]);
    push_single(cpu, 8, r[12]);
    push_single(cpu, 6, r[12]);
    push_single(cpu, 5, r[12]);
    push_single(cpu, 4, r[12]);
    qword(r[12], r[4]);
    flush_record(cpu);
}

// 0C041794 (lit, plain): x y z, u = fr11 (the lit colour), v skipped, colour 0, offset 0.
void send_lit_plain(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_store12: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    r[12] += 32;
    r[0] = 0;
    qword(r[12], r[0]);
    push_single(cpu, 11, r[12]);
    r[12] += static_cast<uint32_t>(-4);
    qword(r[12], r[0]);
    push_single(cpu, 6, r[12]);
    push_single(cpu, 5, r[12]);
    push_single(cpu, 4, r[12]);
    qword(r[12], r[4]);
    flush_record(cpu);
}

// The senders that first ask the specular term (0C047166) of fr12 (lit 0C0417B0, pair 0C041DF0, run 0C042470).
// `returnAddress` = the address after the jsr.
void call_specular(Sh4Ctx& cpu, uint32_t returnAddress) {
    push_word(cpu.pr, cpu.r[15]);
    cpu.r[0] = kStoreWord;
    cpu.fr.u[0] = cpu.fr.u[12];
    jump_to_subroutine(kStoreWord, returnAddress);
}

// 0C0417B0 (lit, with the specular term): words from the top: fr0 (the term of fr12), fr11, one skipped, 0, fr6, fr5,
// fr4, r4.
void send_lit_specular(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_store_sub: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    call_specular(cpu, 0x0C0417B8);
    r[12] += 32;
    push_single(cpu, 0, r[12]);
    r[0] = 0;
    push_single(cpu, 11, r[12]);
    r[12] += static_cast<uint32_t>(-4);
    qword(r[12], r[0]);
    push_single(cpu, 6, r[12]);
    push_single(cpu, 5, r[12]);
    push_single(cpu, 4, r[12]);
    qword(r[12], r[4]);
    mem_pref(r[12]);
    cpu.pr = pop_word(r[15]);
    r[12] += 32;
}

// 0C041DD4 (pair, plain): x y z, u v = fr8 fr9, colour fr11, offset 0.
void send_pair_plain(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_store8: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    r[12] += 32;
    r[0] = 0;
    qword(r[12], r[0]);
    push_single(cpu, 11, r[12]);
    push_single(cpu, 9, r[12]);
    push_single(cpu, 8, r[12]);
    push_single(cpu, 6, r[12]);
    push_single(cpu, 5, r[12]);
    push_single(cpu, 4, r[12]);
    qword(r[12], r[4]);
    flush_record(cpu);
}

// 0C041DF0 (pair, specular): as the plain one with the term in the offset colour's place.
void send_pair_specular(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_store_tail: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    call_specular(cpu, 0x0C041DF8);
    r[12] += 32;
    push_single(cpu, 0, r[12]);
    push_single(cpu, 11, r[12]);
    push_single(cpu, 9, r[12]);
    push_single(cpu, 8, r[12]);
    push_single(cpu, 6, r[12]);
    push_single(cpu, 5, r[12]);
    push_single(cpu, 4, r[12]);
    qword(r[12], r[4]);
    mem_pref(r[12]);
    cpu.pr = pop_word(r[15]);
    r[12] += 32;
}

// 0C04244C (run, plain): x y z, packed u v, colour fr11, offset fr12.
void send_run_plain(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_run_store: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    pack_uv(cpu);
    r[12] += 32;
    push_single(cpu, 12, r[12]);
    push_single(cpu, 11, r[12]);
    r[12] += static_cast<uint32_t>(-4);
    qword(r[12], r[1]);
    push_single(cpu, 6, r[12]);
    push_single(cpu, 5, r[12]);
    push_single(cpu, 4, r[12]);
    qword(r[12], r[4]);
    flush_record(cpu);
}

// 0C042470 (run, specular): the offset colour is the term in fr0.
void send_run_specular(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_run_check: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    call_specular(cpu, 0x0C042478);
    pack_uv(cpu);
    r[12] += 32;
    push_single(cpu, 0, r[12]);
    push_single(cpu, 11, r[12]);
    r[12] += static_cast<uint32_t>(-4);
    qword(r[12], r[1]);
    push_single(cpu, 6, r[12]);
    push_single(cpu, 5, r[12]);
    push_single(cpu, 4, r[12]);
    qword(r[12], r[4]);
    mem_pref(r[12]);
    cpu.pr = pop_word(r[15]);
    r[12] += 32;
}

// ---------------------------------------------------------------------------------------------------------------
// Vertices and edges. r0 / r1 = the slots of a vertex's index record and position in the block's frame (an edge
// takes a second pair in r2 / r3).

// 0C0413DC (base): the vertex's record word (r5) and position, then the sender.
void vertex_base(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_record_colour: FPSCR.SZ = 1");
    load_record_word(cpu);
    load_position(cpu, cpu.r[1], 4);
    send_base(cpu);
}

// 0C041AE4 (fog): as the base one, with the vertex's u v (two 16-bit values after the index, scaled by fr15).
void vertex_fog(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_record_gather: FPSCR.SZ = 1");
    load_record_word(cpu);
    short_to_float(cpu, cpu.r[8] + 2, 8, 15);
    short_to_float(cpu, cpu.r[8] + 4, 9, 15);
    load_position(cpu, cpu.r[1], 4);
    send_fog(cpu);
}

// 0C042164 (span): u v are one 32-bit word's two halves.
void vertex_span(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_span_pack: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    load_record_word(cpu);
    load_position(cpu, r[1], 4);
    r[8] = pop_word(r[1]);
    r[9] = r[8];
    r[9] <<= 16;
    cpu.fpul = r[8];
    cpu.fr.u[8] = cpu.fpul;
    cpu.fpul = r[9];
    cpu.fr.u[9] = cpu.fpul;
    send_span(cpu);
}

// The vertex of the lit and pair formats: position and fr11, the vertex's table word in fr12 and its u v scaled
// (fr8, fr9), then a jump to the sender in r10 (the caller's rts returns).
ExitsThroughPc vertex_lit_pair(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    load_position(cpu, r[1], 4);
    pop_single(cpu, 11, r[1]);
    r[8] = R32(r[14] + r[0]);
    r[3] = sx16(r[8]);
    r[3] <<= 2;
    r[2] = cpu.macl;
    r[3] <<= 1;
    r[2] += r[3];
    cpu.fr.u[12] = R32(r[2]);
    short_to_float(cpu, r[8] + 2, 8, 15);
    short_to_float(cpu, r[8] + 4, 9, 15);
    jump_game(r[10]);
    return {};
}

ExitsThroughPc vertex_lit(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_check_ok: FPSCR.SZ = 1");
    return vertex_lit_pair(cpu);
}

ExitsThroughPc vertex_pair(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_check_index: FPSCR.SZ = 1");
    return vertex_lit_pair(cpu);
}

// 0C0424A4 (run): the position and fr11, the table word in fr12 (cleared) and a 32-bit u v word read before it.
void vertex_run(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_run_step: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    r[8] = R32(r[14] + r[0]);
    load_position(cpu, r[1], 4);
    pop_single(cpu, 11, r[1]);
    r[3] = sx16(r[8]);
    r[3] <<= 2;
    r[2] = cpu.macl;
    r[3] <<= 1;
    r[2] += r[3];
    cpu.fr.u[12] = R32(r[2]);
    r[0] = static_cast<uint32_t>(-4);
    r[0] = R32(r[0] + r[2]);
    r[1] = r[0];
    r[1] <<= 16;
    cpu.fpul = r[0];
    cpu.fr.u[8] = cpu.fpul;
    cpu.fpul = r[1];
    cpu.fr.u[9] = cpu.fpul;
    cpu.fr.u[12] = kZeroBits;
    send_run_plain(cpu);
}

// 0C0413F4 (base): both ends' record words (r6, r7) and positions, the near point (0C04143C), its colour
// (0C041488) and the sender.
void edge_base(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_setup: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    push_word(cpu.pr, r[15]);
    r[5] = kRecordTable;
    r[8] = R32(r[14] + r[0]);
    r[0] = sx16(r[8]);
    r[0] <<= 2;
    r[5] = R32(r[5]);
    r[0] <<= 1;
    r[6] = R32(r[0] + r[5]);
    r[0] = r[2];
    r[8] = R32(r[14] + r[0]);
    r[0] = sx16(r[8]);
    r[0] <<= 2;
    r[0] <<= 1;
    r[7] = R32(r[0] + r[5]);
    load_position(cpu, r[1], 4);
    load_position(cpu, r[3], 8);
    r[0] = kNearReciprocal;
    cpu.fr.u[3] = R32(r[0]);
    jump_to_subroutine(kInterpolate, 0x0C041428);
    jump_to_subroutine(kBlendColour, 0x0C04142C);
    jump_to_subroutine(0x0C041380, 0x0C041430);
    cpu.pr = pop_word(r[15]);
}

// 0C041B0E (fog): the ends' u v come with them (scaled 16-bit pairs, fr0 fr1 / fr11 fr12).
void edge_fog(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_record_setup: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    push_word(cpu.pr, r[15]);
    r[8] = R32(r[14] + r[0]);
    r[6] = sx16(r[8]);
    r[0] = kRecordTable;
    r[6] <<= 2;
    r[0] = R32(r[0]);
    r[6] <<= 1;
    r[6] = R32(r[0] + r[6]);
    short_to_float(cpu, r[8] + 2, 0, 15);
    short_to_float(cpu, r[8] + 4, 1, 15);
    load_position(cpu, r[1], 4);
    r[0] = r[2];
    r[8] = R32(r[14] + r[0]);
    r[7] = sx16(r[8]);
    r[0] = kRecordTable;
    r[7] <<= 2;
    r[0] = R32(r[0]);
    r[7] <<= 1;
    r[7] = R32(r[0] + r[7]);
    short_to_float(cpu, r[8] + 2, 11, 15);
    short_to_float(cpu, r[8] + 4, 12, 15);
    load_position(cpu, r[3], 8);
    r[0] = kNearReciprocal;
    r[1] = kInterpolate;
    cpu.fr.u[3] = R32(r[0]);
    jump_to_subroutine(r[1], 0x0C041B68);
    r[0] = kBlendColour;
    jump_to_subroutine(r[0], 0x0C041B6E);
    jump_to_subroutine(0x0C041A88, 0x0C041B72);
    cpu.pr = pop_word(r[15]);
}

// 0C04218C (span): the ends' u v words follow their positions.
void edge_span(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_span_setup: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    push_word(cpu.pr, r[15]);
    r[5] = kRecordTable;
    r[8] = R32(r[14] + r[0]);
    r[0] = sx16(r[8]);
    r[0] <<= 2;
    r[5] = R32(r[5]);
    r[0] <<= 1;
    r[6] = R32(r[0] + r[5]);
    r[0] = r[2];
    r[8] = R32(r[14] + r[0]);
    r[0] = sx16(r[8]);
    r[0] <<= 2;
    r[0] <<= 1;
    r[7] = R32(r[0] + r[5]);
    load_position(cpu, r[1], 4);
    r[0] = pop_word(r[1]);
    r[1] = r[0];
    r[1] <<= 16;
    cpu.fpul = r[0];
    cpu.fr.u[0] = cpu.fpul;
    cpu.fpul = r[1];
    cpu.fr.u[1] = cpu.fpul;
    load_position(cpu, r[3], 8);
    r[0] = pop_word(r[3]);
    r[1] = r[0];
    r[1] <<= 16;
    cpu.fpul = r[0];
    cpu.fr.u[11] = cpu.fpul;
    cpu.fpul = r[1];
    cpu.fr.u[12] = cpu.fpul;
    r[0] = kNearReciprocal;
    r[1] = kInterpolate;
    cpu.fr.u[3] = R32(r[0]);
    jump_to_subroutine(r[1], 0x0C0421DE);
    r[0] = kBlendColour;
    jump_to_subroutine(r[0], 0x0C0421E4);
    jump_to_subroutine(0x0C0420F0, 0x0C0421E8);
    cpu.pr = pop_word(r[15]);
}

// 0C041804 (lit): the near point with the ends' table words (fr14 / fr12 from their records) blended by the
// weights, and the sender in r10 called.
void edge_lit(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_store_step: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    push_word(cpu.pr, r[15]);
    load_position(cpu, r[1], 4);
    r[8] = r[1];
    load_position(cpu, r[3], 8);
    r[9] = r[3];
    r[6] = R32(r[14] + r[0]);
    r[0] = r[2];
    r[7] = R32(r[14] + r[0]);
    r[1] = kInterpolate;
    r[0] = kNearReciprocal;
    cpu.fr.u[3] = R32(r[0]);
    jump_to_subroutine(r[1], 0x0C041828);
    r[0] = sx16(r[6]);
    r[0] <<= 2;
    r[1] = cpu.macl;
    r[0] <<= 1;
    cpu.fr.u[14] = R32(r[0] + r[1]);
    r[0] = sx16(r[7]);
    r[0] <<= 2;
    r[0] <<= 1;
    cpu.fr.u[12] = R32(r[0] + r[1]);
    cpu.fr.u[0] = R32(r[8]);
    cpu.fr.u[11] = R32(r[9]);
    cpu.fr.f[0] *= cpu.fr.f[13];
    cpu.fr.f[11] *= cpu.fr.f[7];
    cpu.fr.f[11] += cpu.fr.f[0];
    cpu.fr.f[14] *= cpu.fr.f[13];
    cpu.fr.f[12] *= cpu.fr.f[7];
    cpu.fr.f[12] += cpu.fr.f[14];
    jump_to_subroutine(r[10], 0x0C04184E);
    cpu.pr = pop_word(r[15]);
}

// 0C041E44 (pair): as the lit one, the ends' u v (scaled 16-bit pairs) interpolated by the near-point routine.
void edge_pair(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_store_block: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    push_word(cpu.pr, r[15]);
    load_position(cpu, r[1], 4);
    r[8] = r[1];
    load_position(cpu, r[3], 8);
    r[9] = r[3];
    r[6] = R32(r[14] + r[0]);
    short_to_float(cpu, r[6] + 2, 0, 15);
    short_to_float(cpu, r[6] + 4, 1, 15);
    r[0] = r[2];
    r[7] = R32(r[14] + r[0]);
    short_to_float(cpu, r[7] + 2, 11, 15);
    short_to_float(cpu, r[7] + 4, 12, 15);
    r[1] = kInterpolate;
    r[0] = kNearReciprocal;
    cpu.fr.u[3] = R32(r[0]);
    jump_to_subroutine(r[1], 0x0C041E88);
    r[0] = sx16(r[6]);
    r[0] <<= 2;
    r[1] = cpu.macl;
    r[0] <<= 1;
    cpu.fr.u[14] = R32(r[0] + r[1]);
    r[0] = sx16(r[7]);
    r[0] <<= 2;
    r[0] <<= 1;
    cpu.fr.u[12] = R32(r[0] + r[1]);
    cpu.fr.u[0] = R32(r[8]);
    cpu.fr.u[11] = R32(r[9]);
    cpu.fr.f[0] *= cpu.fr.f[13];
    cpu.fr.f[11] *= cpu.fr.f[7];
    cpu.fr.f[11] += cpu.fr.f[0];
    cpu.fr.f[14] *= cpu.fr.f[13];
    cpu.fr.f[12] *= cpu.fr.f[7];
    cpu.fr.f[12] += cpu.fr.f[14];
    jump_to_subroutine(r[10], 0x0C041EAE);
    cpu.pr = pop_word(r[15]);
}

// 0C0424D2 (run): the ends' 32-bit u v words (offset -4 from their table words), fr14 / fr15 = the table words;
// the offset colour (fr12) of the near point is cleared before the sender.
void edge_run(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_run_setup: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    push_word(cpu.pr, r[15]);
    load_position(cpu, r[1], 4);
    r[8] = r[1];
    load_position(cpu, r[3], 8);
    r[9] = r[3];
    r[1] = R32(r[14] + r[0]);
    r[0] = sx16(r[1]);
    r[0] <<= 2;
    r[7] = cpu.macl;
    r[0] <<= 1;
    r[7] += r[0];
    cpu.fr.u[14] = R32(r[7]);
    r[0] = static_cast<uint32_t>(-4);
    r[0] = R32(r[0] + r[7]);
    r[1] = r[0];
    r[1] <<= 16;
    cpu.fpul = r[0];
    cpu.fr.u[0] = cpu.fpul;
    cpu.fpul = r[1];
    cpu.fr.u[1] = cpu.fpul;
    r[0] = r[2];
    r[1] = R32(r[14] + r[0]);
    r[0] = sx16(r[1]);
    r[0] <<= 2;
    r[7] = cpu.macl;
    r[0] <<= 1;
    r[7] += r[0];
    cpu.fr.u[15] = R32(r[7]);
    r[0] = static_cast<uint32_t>(-4);
    r[0] = R32(r[0] + r[7]);
    r[1] = r[0];
    r[1] <<= 16;
    cpu.fpul = r[0];
    cpu.fr.u[11] = cpu.fpul;
    cpu.fpul = r[1];
    cpu.fr.u[12] = cpu.fpul;
    r[1] = kInterpolate;
    r[0] = kNearReciprocal;
    cpu.fr.u[3] = R32(r[0]);
    jump_to_subroutine(r[1], 0x0C04252E);
    cpu.fr.u[0] = R32(r[8]);
    cpu.fr.u[11] = R32(r[9]);
    cpu.fr.f[0] *= cpu.fr.f[13];
    cpu.fr.f[11] *= cpu.fr.f[7];
    cpu.fr.f[11] += cpu.fr.f[0];
    cpu.fr.u[12] = cpu.fr.u[15];
    cpu.fr.f[14] *= cpu.fr.f[13];
    cpu.fr.f[12] *= cpu.fr.f[7];
    cpu.fr.f[12] += cpu.fr.f[14];
    cpu.fr.u[12] = kZeroBits;
    jump_to_subroutine(0x0C04244C, 0x0C042546);
    cpu.pr = pop_word(r[15]);
}

// The u v and colour words of a strip vertex: u v scaled 16-bit pairs (fr_u, fr_v) and the colour = two 16-bit
// halves swapped / joined (`swap.w r0,rN; xtrct r0,rN`) from the next two shorts.
void strip_uv_colour(Sh4Ctx& cpu, uint32_t record, int u, int v, uint32_t& colour) {
    short_to_float(cpu, record + 2, u, 15);
    short_to_float(cpu, record + 4, v, 15);
    cpu.r[0] = sx16(record + 6);
    colour = (cpu.r[0] >> 16) | (cpu.r[0] << 16);
    cpu.r[0] = sx16(record + 8);
    colour = (colour >> 16) | (cpu.r[0] << 16);
}

// 0C0427E0 (strip)
void vertex_strip(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_strip_pack: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    r[8] = R32(r[14] + r[0]);
    strip_uv_colour(cpu, r[8], 8, 9, r[5]);
    load_position(cpu, r[1], 4);
    send_strip(cpu);
}

// 0C042806 (strip)
void edge_strip(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_vertex_emit_strip_setup: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    push_word(cpu.pr, r[15]);
    r[8] = R32(r[14] + r[0]);
    strip_uv_colour(cpu, r[8], 0, 1, r[6]);
    load_position(cpu, r[1], 4);
    r[0] = r[2];
    r[8] = R32(r[14] + r[0]);
    strip_uv_colour(cpu, r[8], 11, 12, r[7]);
    load_position(cpu, r[3], 8);
    r[0] = kNearReciprocal;
    cpu.fr.u[3] = R32(r[0]);
    r[1] = kInterpolate;
    jump_to_subroutine(r[1], 0x0C042858);
    r[0] = kBlendColour;
    jump_to_subroutine(r[0], 0x0C04285E);
    jump_to_subroutine(0x0C042788, 0x0C042862);
    cpu.pr = pop_word(r[15]);
}

// ---------------------------------------------------------------------------------------------------------------
// The blocks. The emitter passes the three vertices' behind-the-near-plane bits in r4; the block reverses them
// (r4 = bit 0 << 2 | bit 1 | bit 2 >> 2) and picks one of six cases by testing r4's bits 0, 1, 2 in that order:
// bit 0 clear and bit 1 clear = case 0; bit 0 clear, bit 1 set = case 1 (bit 2 clear) or case 2; bit 0 set, bit 1 clear
// = case 3 (bit 2 clear) or case 4; bits 0 and 1 set = case 5. A case is a list of steps: V sends a vertex, I an edge
// point (a trailing B = with the end-of-strip PCW from the privileged bank's r4 instead of r12), {a, b[, c, d]} = the
// frame slots of the index record and position of the end(s), and the address the call returns to.
enum Kind : uint8_t { V, VB, I, IB };
struct Step {
    Kind kind;
    uint8_t a, b, c, d;
    uint32_t returnAddress;
};
struct Leaf {
    uint8_t count;
    Step steps[4];
};

struct Format {
    uint32_t stride;           // the bytes between the three index records
    uint32_t writerSelect;     // 0, or the word whose zero / non-zero picks the sender in r10
    uint32_t writerClear, writerSet;
    uint32_t vertex, edge;     // the routines the steps call
    const Leaf* cases;
};

// The base block (0C041160): the lit block without the writer selection (one sender, 0C041380).
constexpr Leaf kBaseLeaves[6] = {
    {4, {{V, 100, 20, 0, 0, 0x0C0411F6}, {V, 104, 36, 0, 0, 0x0C041200}, {I, 100, 20, 108, 52, 0x0C04120E}, {IB, 104, 36, 108, 52, 0x0C04121C}}},   // code 0
    {4, {{V, 100, 20, 0, 0, 0x0C041238}, {I, 100, 20, 104, 36, 0x0C041246}, {V, 108, 52, 0, 0, 0x0C041250}, {IB, 108, 52, 104, 36, 0x0C04125E}}},   // code 2
    {3, {{V, 100, 20, 0, 0, 0x0C041272}, {I, 100, 20, 104, 36, 0x0C041280}, {IB, 100, 20, 108, 52, 0x0C04128E}}},   // code 6
    {4, {{I, 104, 36, 100, 20, 0x0C0412B4}, {V, 104, 36, 0, 0, 0x0C0412BE}, {I, 108, 52, 100, 20, 0x0C0412CC}, {VB, 108, 52, 0, 0, 0x0C0412D6}}},   // code 1
    {3, {{I, 104, 36, 100, 20, 0x0C0412F2}, {V, 104, 36, 0, 0, 0x0C0412FC}, {IB, 104, 36, 108, 52, 0x0C04130A}}},   // code 5
    {3, {{I, 108, 52, 100, 20, 0x0C04131C}, {I, 108, 52, 104, 36, 0x0C04132A}, {VB, 108, 52, 0, 0, 0x0C041334}}},   // code 3
};

constexpr Leaf kLitLeaves[6] = {
    {4, {{V, 100, 20, 0, 0, 0x0C041604}, {V, 104, 36, 0, 0, 0x0C04160E}, {I, 100, 20, 108, 52, 0x0C04161C}, {IB, 104, 36, 108, 52, 0x0C04162A}}},   // code 0
    {4, {{V, 100, 20, 0, 0, 0x0C04164C}, {I, 100, 20, 104, 36, 0x0C04165A}, {V, 108, 52, 0, 0, 0x0C041664}, {IB, 108, 52, 104, 36, 0x0C041672}}},   // code 2
    {3, {{V, 100, 20, 0, 0, 0x0C041686}, {I, 100, 20, 104, 36, 0x0C041694}, {IB, 100, 20, 108, 52, 0x0C0416A2}}},   // code 6
    {4, {{I, 104, 36, 100, 20, 0x0C0416C8}, {V, 104, 36, 0, 0, 0x0C0416D2}, {I, 108, 52, 100, 20, 0x0C0416E0}, {VB, 108, 52, 0, 0, 0x0C0416EA}}},   // code 1
    {3, {{I, 104, 36, 100, 20, 0x0C041706}, {V, 104, 36, 0, 0, 0x0C041710}, {IB, 104, 36, 108, 52, 0x0C04171E}}},   // code 5
    {3, {{I, 108, 52, 100, 20, 0x0C041730}, {I, 108, 52, 104, 36, 0x0C04173E}, {VB, 108, 52, 0, 0, 0x0C041748}}},   // code 3
};
constexpr Leaf kFogLeaves[6] = {
    {4, {{V, 100, 20, 0, 0, 0x0C0418FE}, {V, 104, 36, 0, 0, 0x0C041908}, {I, 100, 20, 108, 52, 0x0C041916}, {IB, 104, 36, 108, 52, 0x0C041924}}},   // code 0
    {4, {{V, 100, 20, 0, 0, 0x0C041940}, {I, 100, 20, 104, 36, 0x0C04194E}, {V, 108, 52, 0, 0, 0x0C041958}, {IB, 108, 52, 104, 36, 0x0C041966}}},   // code 2
    {3, {{V, 100, 20, 0, 0, 0x0C04197A}, {I, 100, 20, 104, 36, 0x0C041988}, {IB, 100, 20, 108, 52, 0x0C041996}}},   // code 6
    {4, {{I, 104, 36, 100, 20, 0x0C0419BC}, {V, 104, 36, 0, 0, 0x0C0419C6}, {I, 108, 52, 100, 20, 0x0C0419D4}, {VB, 108, 52, 0, 0, 0x0C0419DE}}},   // code 1
    {3, {{I, 104, 36, 100, 20, 0x0C0419FA}, {V, 104, 36, 0, 0, 0x0C041A04}, {IB, 104, 36, 108, 52, 0x0C041A12}}},   // code 5
    {3, {{I, 108, 52, 100, 20, 0x0C041A24}, {I, 108, 52, 104, 36, 0x0C041A32}, {VB, 108, 52, 0, 0, 0x0C041A3C}}},   // code 3
};
constexpr Leaf kPairLeaves[6] = {
    {4, {{V, 100, 20, 0, 0, 0x0C041C44}, {V, 104, 36, 0, 0, 0x0C041C4E}, {I, 100, 20, 108, 52, 0x0C041C5C}, {IB, 104, 36, 108, 52, 0x0C041C6A}}},   // code 0
    {4, {{V, 100, 20, 0, 0, 0x0C041C8C}, {I, 100, 20, 104, 36, 0x0C041C9A}, {V, 108, 52, 0, 0, 0x0C041CA4}, {IB, 108, 52, 104, 36, 0x0C041CB2}}},   // code 2
    {3, {{V, 100, 20, 0, 0, 0x0C041CC6}, {I, 100, 20, 104, 36, 0x0C041CD4}, {IB, 100, 20, 108, 52, 0x0C041CE2}}},   // code 6
    {4, {{I, 104, 36, 100, 20, 0x0C041D08}, {V, 104, 36, 0, 0, 0x0C041D12}, {I, 108, 52, 100, 20, 0x0C041D20}, {VB, 108, 52, 0, 0, 0x0C041D2A}}},   // code 1
    {3, {{I, 104, 36, 100, 20, 0x0C041D46}, {V, 104, 36, 0, 0, 0x0C041D50}, {IB, 104, 36, 108, 52, 0x0C041D5E}}},   // code 5
    {3, {{I, 108, 52, 100, 20, 0x0C041D70}, {I, 108, 52, 104, 36, 0x0C041D7E}, {VB, 108, 52, 0, 0, 0x0C041D88}}},   // code 3
};
constexpr Leaf kSpanLeaves[6] = {
    {4, {{V, 100, 20, 0, 0, 0x0C041F66}, {V, 104, 36, 0, 0, 0x0C041F70}, {I, 100, 20, 108, 52, 0x0C041F7E}, {IB, 104, 36, 108, 52, 0x0C041F8C}}},   // code 0
    {4, {{V, 100, 20, 0, 0, 0x0C041FA8}, {I, 100, 20, 104, 36, 0x0C041FB6}, {V, 108, 52, 0, 0, 0x0C041FC0}, {IB, 108, 52, 104, 36, 0x0C041FCE}}},   // code 2
    {3, {{V, 100, 20, 0, 0, 0x0C041FE2}, {I, 100, 20, 104, 36, 0x0C041FF0}, {IB, 100, 20, 108, 52, 0x0C041FFE}}},   // code 6
    {4, {{I, 104, 36, 100, 20, 0x0C042024}, {V, 104, 36, 0, 0, 0x0C04202E}, {I, 108, 52, 100, 20, 0x0C04203C}, {VB, 108, 52, 0, 0, 0x0C042046}}},   // code 1
    {3, {{I, 104, 36, 100, 20, 0x0C042062}, {V, 104, 36, 0, 0, 0x0C04206C}, {IB, 104, 36, 108, 52, 0x0C04207A}}},   // code 5
    {3, {{I, 108, 52, 100, 20, 0x0C04208C}, {I, 108, 52, 104, 36, 0x0C04209A}, {VB, 108, 52, 0, 0, 0x0C0420A4}}},   // code 3
};
constexpr Leaf kRunLeaves[6] = {
    {4, {{V, 100, 20, 0, 0, 0x0C0422BC}, {V, 104, 36, 0, 0, 0x0C0422C6}, {I, 100, 20, 108, 52, 0x0C0422D4}, {IB, 104, 36, 108, 52, 0x0C0422E2}}},   // code 0
    {4, {{V, 100, 20, 0, 0, 0x0C042304}, {I, 100, 20, 104, 36, 0x0C042312}, {V, 108, 52, 0, 0, 0x0C04231C}, {IB, 108, 52, 104, 36, 0x0C04232A}}},   // code 2
    {3, {{V, 100, 20, 0, 0, 0x0C04233E}, {I, 100, 20, 104, 36, 0x0C04234C}, {IB, 100, 20, 108, 52, 0x0C04235A}}},   // code 6
    {4, {{I, 104, 36, 100, 20, 0x0C042380}, {V, 104, 36, 0, 0, 0x0C04238A}, {I, 108, 52, 100, 20, 0x0C042398}, {VB, 108, 52, 0, 0, 0x0C0423A2}}},   // code 1
    {3, {{I, 104, 36, 100, 20, 0x0C0423BE}, {V, 104, 36, 0, 0, 0x0C0423C8}, {IB, 104, 36, 108, 52, 0x0C0423D6}}},   // code 5
    {3, {{I, 108, 52, 100, 20, 0x0C0423E8}, {I, 108, 52, 104, 36, 0x0C0423F6}, {VB, 108, 52, 0, 0, 0x0C042400}}},   // code 3
};
constexpr Leaf kStripLeaves[6] = {
    {4, {{V, 100, 20, 0, 0, 0x0C0425FE}, {V, 104, 36, 0, 0, 0x0C042608}, {I, 100, 20, 108, 52, 0x0C042616}, {IB, 104, 36, 108, 52, 0x0C042624}}},   // code 0
    {4, {{V, 100, 20, 0, 0, 0x0C042640}, {I, 100, 20, 104, 36, 0x0C04264E}, {V, 108, 52, 0, 0, 0x0C042658}, {IB, 108, 52, 104, 36, 0x0C042666}}},   // code 2
    {3, {{V, 100, 20, 0, 0, 0x0C04267A}, {I, 100, 20, 104, 36, 0x0C042688}, {IB, 100, 20, 108, 52, 0x0C042696}}},   // code 6
    {4, {{I, 104, 36, 100, 20, 0x0C0426BC}, {V, 104, 36, 0, 0, 0x0C0426C6}, {I, 108, 52, 100, 20, 0x0C0426D4}, {VB, 108, 52, 0, 0, 0x0C0426DE}}},   // code 1
    {3, {{I, 104, 36, 100, 20, 0x0C0426FA}, {V, 104, 36, 0, 0, 0x0C042704}, {IB, 104, 36, 108, 52, 0x0C042712}}},   // code 5
    {3, {{I, 108, 52, 100, 20, 0x0C042724}, {I, 108, 52, 104, 36, 0x0C042732}, {VB, 108, 52, 0, 0, 0x0C04273C}}},   // code 3
};
constexpr Leaf kQuadLeaves[6] = {
    {4, {{V, 100, 20, 0, 0, 0x0C042916}, {V, 104, 36, 0, 0, 0x0C042920}, {I, 100, 20, 108, 52, 0x0C04292E}, {IB, 104, 36, 108, 52, 0x0C04293C}}},   // code 0
    {4, {{V, 100, 20, 0, 0, 0x0C042958}, {I, 100, 20, 104, 36, 0x0C042966}, {V, 108, 52, 0, 0, 0x0C042970}, {IB, 108, 52, 104, 36, 0x0C04297E}}},   // code 2
    {3, {{V, 100, 20, 0, 0, 0x0C042992}, {I, 100, 20, 104, 36, 0x0C0429A0}, {IB, 100, 20, 108, 52, 0x0C0429AE}}},   // code 6
    {4, {{I, 104, 36, 100, 20, 0x0C0429D4}, {V, 104, 36, 0, 0, 0x0C0429DE}, {I, 108, 52, 100, 20, 0x0C0429EC}, {VB, 108, 52, 0, 0, 0x0C0429F6}}},   // code 1
    {3, {{I, 104, 36, 100, 20, 0x0C042A12}, {V, 104, 36, 0, 0, 0x0C042A1C}, {IB, 104, 36, 108, 52, 0x0C042A2A}}},   // code 5
    {3, {{I, 108, 52, 100, 20, 0x0C042A3C}, {I, 108, 52, 104, 36, 0x0C042A4A}, {VB, 108, 52, 0, 0, 0x0C042A54}}},   // code 3
};

constexpr Format kBase{2, 0, 0, 0, 0x0C0413DC, 0x0C0413F4, kBaseLeaves};
constexpr Format kLit{2, kWriterSelect, 0x0C041794, 0x0C0417B0, 0x0C0417D8, 0x0C041804, kLitLeaves};
constexpr Format kFog{6, 0, 0, 0, 0x0C041AE4, 0x0C041B0E, kFogLeaves};
constexpr Format kPair{6, kWriterSelect, 0x0C041DD4, 0x0C041DF0, 0x0C041E18, 0x0C041E44, kPairLeaves};
constexpr Format kSpan{2, 0, 0, 0, 0x0C042164, 0x0C04218C, kSpanLeaves};
constexpr Format kRun{2, kWriterSelect, 0x0C04244C, 0x0C042470, 0x0C0424A4, 0x0C0424D2, kRunLeaves};
constexpr Format kStrip{10, 0, 0, 0, 0x0C0427E0, 0x0C042806, kStripLeaves};
constexpr Format kQuad{6, 0, 0, 0, 0x0C042B00, 0x0C042B16, kQuadLeaves};

void run_block(Sh4Ctx& cpu, const Format& format) {
    require_single_moves(cpu, "gfx_vertex_emit_block: FPSCR.SZ = 1");
    uint32_t* const r = cpu.r;
    uint32_t& sp = r[15];
    push_word(r[10], sp);
    push_word(r[9], sp);
    push_word(r[14], sp);
    push_word(r[13], sp);
    push_word(r[11], sp);
    push_word(r[10], sp);
    push_word(r[9], sp);
    push_word(r[8], sp);
    push_word(r[7], sp);
    push_word(r[6], sp);
    push_word(r[5], sp);
    push_word(r[4], sp);
    push_word(r[3], sp);
    push_word(r[2], sp);
    push_word(r[1], sp);
    push_word(r[0], sp);
    for (int n = 15; n >= 0; --n) push_single(cpu, n, sp);
    push_word(cpu.pr, sp);
    r[14] = sp;
    r[0] = static_cast<uint32_t>(-1);
    r[0] <<= 8;
    sp += r[0];
    r[0] = 100;
    r[8] = R32(r[14] + r[0]);
    r[8] += format.stride;
    r[0] = 104;
    W32(r[14] + r[0], r[8]);
    r[0] = 108;
    r[8] += format.stride;
    W32(r[14] + r[0], r[8]);
    cpu.fr.u[15] = cpu.fr.u[3];
    r[5] = r[4];
    r[0] = 1;
    r[5] &= r[0];
    r[5] <<= 2;
    r[6] = r[4];
    r[0] = 2;
    r[6] &= r[0];
    r[5] |= r[6];
    r[7] = r[4];
    r[0] = 4;
    r[7] &= r[0];
    r[7] >>= 2;
    r[7] |= r[5];
    r[4] = r[7];
    if (format.writerSelect) {
        r[0] = R32(format.writerSelect);
        cpu.t = r[0] == 0;
        r[10] = cpu.t ? format.writerClear : format.writerSet;
    }

    // The case from r4's three bits (each test: r0 = mask & r4, T = r0 > 0).
    const auto test = [&](uint32_t mask) {
        r[0] = mask;
        r[0] &= r[4];
        cpu.t = r[0] > 0;
        return cpu.t != 0;
    };
    const Leaf* leaf;
    if (test(1)) {
        if (test(2)) leaf = &format.cases[5];
        else if (test(4)) leaf = &format.cases[4];
        else leaf = &format.cases[3];
    } else if (test(2)) {
        leaf = test(4) ? &format.cases[2] : &format.cases[1];
    } else {
        leaf = &format.cases[0];
    }
    for (uint8_t i = 0; i < leaf->count; ++i) {
        const Step& step = leaf->steps[i];
        const bool end = step.kind == VB || step.kind == IB;
        r[4] = end ? cpu.rbank[4] : r[12];
        r[0] = step.a;
        r[1] = step.b;
        if (step.kind == I || step.kind == IB) {
            r[2] = step.c;
            r[3] = step.d;
            jump_to_subroutine(format.edge, step.returnAddress);
        } else {
            jump_to_subroutine(format.vertex, step.returnAddress);
        }
    }

    r[1] = 1;
    r[1] <<= 8;
    sp += r[1];
    cpu.pr = pop_word(sp);
    for (int n = 0; n < 16; ++n) pop_single(cpu, n, sp);
    for (int n = 0; n <= 8; ++n) r[n] = pop_word(sp);
    r[9] = pop_word(sp);
    r[10] = pop_word(sp);
    r[11] = pop_word(sp);
    r[13] = pop_word(sp);
    r[14] = pop_word(sp);
    r[9] = pop_word(sp);
    r[10] = pop_word(sp);
}

void block_base(Sh4Ctx& cpu) { run_block(cpu, kBase); }
void block_lit(Sh4Ctx& cpu) { run_block(cpu, kLit); }
void block_fog(Sh4Ctx& cpu) { run_block(cpu, kFog); }
void block_pair(Sh4Ctx& cpu) { run_block(cpu, kPair); }
void block_span(Sh4Ctx& cpu) { run_block(cpu, kSpan); }
void block_run(Sh4Ctx& cpu) { run_block(cpu, kRun); }
void block_strip(Sh4Ctx& cpu) { run_block(cpu, kStrip); }
void block_quad(Sh4Ctx& cpu) { run_block(cpu, kQuad); }

}  // namespace
}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C041380, gfx_vclip_base_send, game::gfx::send_base)
VS2_GAME_FUNCTION(0x0C0413DC, gfx_vclip_base_vertex, game::gfx::vertex_base)
VS2_GAME_FUNCTION(0x0C0413F4, gfx_vclip_base_edge, game::gfx::edge_base)
VS2_GAME_FUNCTION(0x0C04143C, gfx_vclip_interpolate_edge, game::gfx::interpolate_edge)
VS2_GAME_FUNCTION(0x0C041488, gfx_vclip_blend_colour, game::gfx::blend_colour)
VS2_GAME_FUNCTION(0x0C041160, gfx_vertex_emit_block, game::gfx::block_base)
VS2_GAME_FUNCTION(0x0C041554, gfx_vclip_lit_block, game::gfx::block_lit)
VS2_GAME_FUNCTION(0x0C041794, gfx_vclip_lit_send_plain, game::gfx::send_lit_plain)
VS2_GAME_FUNCTION(0x0C0417B0, gfx_vclip_lit_send_specular, game::gfx::send_lit_specular)
VS2_GAME_FUNCTION(0x0C0417D8, gfx_vclip_lit_vertex, game::gfx::vertex_lit)
VS2_GAME_FUNCTION(0x0C041804, gfx_vclip_lit_edge, game::gfx::edge_lit)
VS2_GAME_FUNCTION(0x0C041868, gfx_vclip_fog_block, game::gfx::block_fog)
VS2_GAME_FUNCTION(0x0C041A88, gfx_vclip_fog_send, game::gfx::send_fog)
VS2_GAME_FUNCTION(0x0C041AE4, gfx_vclip_fog_vertex, game::gfx::vertex_fog)
VS2_GAME_FUNCTION(0x0C041B0E, gfx_vclip_fog_edge, game::gfx::edge_fog)
VS2_GAME_FUNCTION(0x0C041B94, gfx_vclip_pair_block, game::gfx::block_pair)
VS2_GAME_FUNCTION(0x0C041DD4, gfx_vclip_pair_send_plain, game::gfx::send_pair_plain)
VS2_GAME_FUNCTION(0x0C041DF0, gfx_vclip_pair_send_specular, game::gfx::send_pair_specular)
VS2_GAME_FUNCTION(0x0C041E18, gfx_vclip_pair_vertex, game::gfx::vertex_pair)
VS2_GAME_FUNCTION(0x0C041E44, gfx_vclip_pair_edge, game::gfx::edge_pair)
VS2_GAME_FUNCTION(0x0C041ED0, gfx_vclip_span_block, game::gfx::block_span)
VS2_GAME_FUNCTION(0x0C0420F0, gfx_vclip_span_send, game::gfx::send_span)
VS2_GAME_FUNCTION(0x0C042164, gfx_vclip_span_vertex, game::gfx::vertex_span)
VS2_GAME_FUNCTION(0x0C04218C, gfx_vclip_span_edge, game::gfx::edge_span)
VS2_GAME_FUNCTION(0x0C04220C, gfx_vclip_run_block, game::gfx::block_run)
VS2_GAME_FUNCTION(0x0C04244C, gfx_vclip_run_send_plain, game::gfx::send_run_plain)
VS2_GAME_FUNCTION(0x0C042470, gfx_vclip_run_send_specular, game::gfx::send_run_specular)
VS2_GAME_FUNCTION(0x0C0424A4, gfx_vclip_run_vertex, game::gfx::vertex_run)
VS2_GAME_FUNCTION(0x0C0424D2, gfx_vclip_run_edge, game::gfx::edge_run)
VS2_GAME_FUNCTION(0x0C042568, gfx_vclip_strip_block, game::gfx::block_strip)
VS2_GAME_FUNCTION(0x0C042788, gfx_vclip_strip_send, game::gfx::send_strip)
VS2_GAME_FUNCTION(0x0C0427E0, gfx_vclip_strip_vertex, game::gfx::vertex_strip)
VS2_GAME_FUNCTION(0x0C042806, gfx_vclip_strip_edge, game::gfx::edge_strip)
VS2_GAME_FUNCTION(0x0C042880, gfx_vclip_quad_block, game::gfx::block_quad)
