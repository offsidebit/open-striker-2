// Vertex leaves of the strip emitters of the model mesh drawer's second command table (model_strip_emit_faded.cpp
// and gfx_model_emit_block_plain): each writes one 32-byte TA vertex record through the store queue at r12 from the
// mesh's halfword stream at r8, with the colours the emitter keeps in fr4..fr15 and the control word in r6. An
// emitter's MACH points at two tables of three leaves (first triangle vertex, second, then every further vertex),
// chosen by the word at 0C045CC0; the second table's leaves fold the fade level (0C20F224 x 0C045CC4) into the top
// byte of the record's colour word, the first table's take the fog word at 0C20F220.
//
// Register protocol (r8 stream, r12 output, MACL the per-vertex word list) and every register they leave behind
// matter to the emitters, so these are register-level rewrites that leave every register as the originals do.
// FPSCR.SZ = 0 on entry (checked). The leaf of each table's first slot writes at r12 and leaves r12 there; the
// others prefetch r12, write at r12 + 32 and leave r12 there.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kFogWord = 0x0C20F220;     // word ORed into the colour word (first leaf tables)
constexpr uint32_t kFadeLevel = 0x0C20F224;   // float, times the fade scale ...
constexpr uint32_t kFadeScale = 0x0C045CC4;   // ... float: the top byte of the colour word (second leaf tables)
constexpr uint32_t kQuadScale = 0x0C045CC8;   // word: the quad leaves' scale of the colour halfword's high byte

void enter(const char* what) { vector_unit::require_single_moves(what); }

// mov.w @r8+,rN
uint32_t next_s16(Sh4Ctx& cpu) {
    const uint32_t value = static_cast<uint32_t>(static_cast<int32_t>(bus::load<int16_t>(cpu.r[8])));
    cpu.r[8] += 2;
    return value;
}

// mov.w @(offset,r8),r0
uint32_t s16_at(Sh4Ctx& cpu, uint32_t offset) {
    return static_cast<uint32_t>(static_cast<int32_t>(bus::load<int16_t>(cpu.r[8] + offset)));
}

// `shll2 r2; shll r2`: the normal index times 8 (T = the bit shll shifts out).
void scale_index(Sh4Ctx& cpu) {
    cpu.r[2] <<= 2;
    cpu.t = cpu.r[2] >> 31;
    cpu.r[2] <<= 1;
}

// `sts macl,r0; mov.l @(r0,r2),r0`: the word for the normal.
void load_vertex_word(Sh4Ctx& cpu) {
    cpu.r[0] = cpu.macl;
    cpu.r[0] = bus::load<uint32_t>(cpu.r[0] + cpu.r[2]);
}

// The first leaf tables: r0 |= the fog word (left in r1).
void or_fog_word(Sh4Ctx& cpu) {
    cpu.r[1] = bus::load<uint32_t>(kFogWord);
    cpu.r[0] |= cpu.r[1];
}

// The second leaf tables: fr0 = fade level x scale (fr2 = the scale), truncated into FPUL and into r0's top byte
// (left in r1).
void or_fade_byte(Sh4Ctx& cpu) {
    float* const f = cpu.fr.f;
    f[0] = bus::load<float>(kFadeLevel);
    f[2] = bus::load<float>(kFadeScale);
    f[0] *= f[2];
    cpu.fpul = op_ftrc(f[0]);
    cpu.r[1] = cpu.fpul;
    cpu.r[1] <<= 16;
    cpu.r[1] <<= 8;
    cpu.r[0] |= cpu.r[1];
}

// float FPUL,frN with FPUL = value.
void int_to_float(Sh4Ctx& cpu, int index, uint32_t value) {
    cpu.fpul = value;
    cpu.fr.f[index] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
}

// fmov.s frN,@-r12 / mov.l rN,@-r12
void push_word(Sh4Ctx& cpu, uint32_t value) {
    cpu.r[12] -= 4;
    bus::store<uint32_t>(cpu.r[12], value);
}

// `swap.w rM,rN`
uint32_t swap_halves(uint32_t value) { return (value << 16) | (value >> 16); }
// `xtrct rM,rN`: the middle 32 bits of rM:rN.
uint32_t extract_middle(uint32_t m, uint32_t n) { return (m << 16) | (n >> 16); }

// Leaves with texture coordinates (fog emitter): the normal index, u and v halfwords at r8 + skip; the record is
// { r6, colour[0..2], u * fr3, v * fr3, word, 0 }. The first-slot leaf (skip 0) writes at r12 + 0 and leaves
// r0 = 20 and FPUL = v; the others leave r0 = 16 and FPUL = u.
template <bool Fade>
void uv_leaf(Sh4Ctx& cpu, uint32_t skip, int colour) {
    enter("model strip leaf entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    const uint32_t* const u = cpu.fr.u;
    const bool first = skip == 0;
    if (!first) {
        mem_pref(r[12]);
        r[8] += skip;
    }
    r[2] = next_s16(cpu);
    r[3] = next_s16(cpu);
    const uint32_t v = next_s16(cpu);
    r[1] = v;
    scale_index(cpu);
    r[12] += first ? 12 : 44;
    r[8] -= skip + 6;
    if (Fade || !first) int_to_float(cpu, 1, v);
    load_vertex_word(cpu);
    if constexpr (Fade) or_fade_byte(cpu);
    else or_fog_word(cpu);
    int_to_float(cpu, 0, r[3]);
    if (!Fade && first) int_to_float(cpu, 1, v);
    bus::store<uint32_t>(r[12], u[colour + 2]);
    f[0] *= f[3];
    f[1] *= f[3];
    bus::store<uint32_t>(r[12] + 12, r[0]);
    bus::store<uint32_t>(r[12] + 16, 0);
    push_word(cpu, u[colour + 1]);
    push_word(cpu, u[colour]);
    push_word(cpu, r[6]);
    bus::store<uint32_t>(r[12] + 16, u[0]);
    bus::store<uint32_t>(r[12] + 20, u[1]);
    r[0] = first ? 20 : 16;
}

// Leaves without texture coordinates (span emitter, and the plain emitter's last fade leaf): the normal index at
// r8 + skip; the record is { r6, colour[0..3], -, word, 0 } (+20 not written). r0 = 0 after.
template <bool Fade>
void colour_leaf(Sh4Ctx& cpu, uint32_t skip, int colour) {
    enter("model strip leaf entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    const uint32_t* const u = cpu.fr.u;
    const bool first = skip == 0;
    if (!first) {
        mem_pref(r[12]);
        r[8] += skip;
    }
    r[2] = next_s16(cpu);
    scale_index(cpu);
    r[12] += first ? 20 : 52;
    r[8] -= skip + 2;
    load_vertex_word(cpu);
    if constexpr (Fade) or_fade_byte(cpu);
    else or_fog_word(cpu);
    push_word(cpu, u[colour + 3]);
    push_word(cpu, u[colour + 2]);
    bus::store<uint32_t>(r[12] + 12, r[0]);
    r[0] = 0;
    bus::store<uint32_t>(r[12] + 16, r[0]);
    push_word(cpu, u[colour + 1]);
    push_word(cpu, u[colour]);
    push_word(cpu, r[6]);
}

// The quad emitter's first table, slot 0: the colour word from the halfwords at r8 + 4 (high) and r8 + 2 (low);
// the record { r6, fr4, fr5, fr6, 0, -, word, 0 }; fr1 *= fr3 on the way (unused).
void quad_first(Sh4Ctx& cpu) {
    enter("model strip leaf entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    const uint32_t* const u = cpu.fr.u;
    r[0] = s16_at(cpu, 2);
    r[2] = swap_halves(r[0]);
    r[12] += 12;
    r[0] = s16_at(cpu, 4);
    r[2] = extract_middle(r[0], r[2]);
    bus::store<uint32_t>(r[12], u[6]);
    r[0] = 0;
    bus::store<uint32_t>(r[12] + 16, r[0]);
    bus::store<uint32_t>(r[12] + 12, r[2]);
    cpu.fr.f[1] *= cpu.fr.f[3];
    push_word(cpu, u[5]);
    r[0] = 0;
    push_word(cpu, u[4]);
    push_word(cpu, r[6]);
    bus::store<uint32_t>(r[12] + 16, r[0]);
}

// The quad emitter's first table, slots 1 and 2: the colour word from the halfwords at r8 + skip + 2 (high) and
// r8 + skip (low), the record at r12 + 32 { r6, colour[0..2], 0, -, word, last }.
void quad_next(Sh4Ctx& cpu, uint32_t skip, int colour, uint32_t last) {
    enter("model strip leaf entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    const uint32_t* const u = cpu.fr.u;
    mem_pref(r[12]);
    r[8] += skip;
    r[0] = next_s16(cpu);
    r[12] += 44;
    r[0] <<= 16;
    r[2] = next_s16(cpu);
    r[0] = extract_middle(r[2], r[0]);
    bus::store<uint32_t>(r[12], u[colour + 2]);
    r[1] = last;
    bus::store<uint32_t>(r[12] + 16, r[1]);
    bus::store<uint32_t>(r[12] + 12, r[0]);
    push_word(cpu, u[colour + 1]);
    r[8] -= skip + 4;
    r[0] = 0;
    push_word(cpu, u[colour]);
    push_word(cpu, r[6]);
    bus::store<uint32_t>(r[12] + 16, r[0]);
}

// The quad leaves' colour halfword (r0, sign-extended): its high byte times the word at 0C045CC8, the product's
// bits 8..15 replacing it (mulu.w: MACL = the product; r1 = the scale, r3 = the scaled byte).
void scale_quad_colour(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[1] = bus::load<uint32_t>(kQuadScale);
    r[3] = r[0] & 0xFFFF;
    r[3] >>= 8;
    r[3] = multiply_u16(r[1], r[3]);
    r[3] >>= 8;
    r[3] <<= 8;
    r[0] &= 0xFF;
    r[0] |= r[3];
}

// The quad emitter's second table, slot 0: as quad_first with the colour halfword scaled (fr1 left alone).
void quad_scaled_first(Sh4Ctx& cpu) {
    enter("model strip leaf entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    const uint32_t* const u = cpu.fr.u;
    r[0] = s16_at(cpu, 2);
    r[2] = swap_halves(r[0]);
    r[12] += 12;
    r[0] = s16_at(cpu, 4);
    scale_quad_colour(cpu);
    r[2] = extract_middle(r[0], r[2]);
    bus::store<uint32_t>(r[12], u[6]);
    bus::store<uint32_t>(r[12] + 12, r[2]);
    r[0] = 0;
    bus::store<uint32_t>(r[12] + 16, r[0]);
    push_word(cpu, u[5]);
    r[0] = 0;
    push_word(cpu, u[4]);
    push_word(cpu, r[6]);
    bus::store<uint32_t>(r[12] + 16, r[0]);
}

// The quad emitter's second table, slots 1 and 2: the record at r12 + 32 { r6, colour[0..2], 0, -, word, - }
// (+28 not written), the colour halfword scaled.
void quad_scaled_next(Sh4Ctx& cpu, uint32_t skip, int colour) {
    enter("model strip leaf entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    const uint32_t* const u = cpu.fr.u;
    mem_pref(r[12]);
    r[8] += skip;
    r[12] += 44;
    r[2] = next_s16(cpu);
    r[2] = swap_halves(r[2]);
    r[0] = next_s16(cpu);
    scale_quad_colour(cpu);
    r[2] = extract_middle(r[0], r[2]);
    bus::store<uint32_t>(r[12], u[colour + 2]);
    bus::store<uint32_t>(r[12] + 12, r[2]);
    push_word(cpu, u[colour + 1]);
    r[8] -= skip + 4;
    r[0] = 0;
    push_word(cpu, u[colour]);
    push_word(cpu, r[6]);
    bus::store<uint32_t>(r[12] + 16, r[0]);
}

}  // namespace

// gfx_model_leaf_28_stride4 (gfx_model_emit_block_plain's second table, slot 2): colour fr12..fr14, fade byte; the
// normal index at r8 + 4; record at r12 + 32 { r6, fr12, fr13, fr14, 0, -, word, 0 } (+20 not written).
void model_plain_fade_leaf_2(Sh4Ctx& cpu) {
    enter("model strip leaf entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    const uint32_t* const u = cpu.fr.u;
    mem_pref(r[12]);
    r[8] += 4;
    r[2] = next_s16(cpu);
    scale_index(cpu);
    r[12] += 44;
    load_vertex_word(cpu);
    or_fade_byte(cpu);
    bus::store<uint32_t>(r[12], u[14]);
    bus::store<uint32_t>(r[12] + 12, r[0]);
    r[0] = 0;
    bus::store<uint32_t>(r[12] + 16, r[0]);
    push_word(cpu, u[13]);
    r[8] -= 6;
    push_word(cpu, u[12]);
    push_word(cpu, r[6]);
    r[0] = 0;
    bus::store<uint32_t>(r[12] + 16, r[0]);
}

// Fog emitter (gfx_model_emit_block_fog), first table 0C047B58 and second table 0C047B64.
void model_fog_leaf_0(Sh4Ctx& cpu) { uv_leaf<false>(cpu, 0, 4); }
void model_fog_leaf_1(Sh4Ctx& cpu) { uv_leaf<false>(cpu, 6, 8); }
void model_fog_leaf_2(Sh4Ctx& cpu) { uv_leaf<false>(cpu, 12, 12); }
void model_fog_fade_leaf_0(Sh4Ctx& cpu) { uv_leaf<true>(cpu, 0, 4); }
void model_fog_fade_leaf_1(Sh4Ctx& cpu) { uv_leaf<true>(cpu, 6, 8); }
void model_fog_fade_leaf_2(Sh4Ctx& cpu) { uv_leaf<true>(cpu, 12, 12); }

// Span emitter (gfx_model_emit_block_span), first table 0C047F3C and second table 0C047F48.
void model_span_leaf_0(Sh4Ctx& cpu) { colour_leaf<false>(cpu, 0, 4); }
void model_span_leaf_1(Sh4Ctx& cpu) { colour_leaf<false>(cpu, 2, 8); }
void model_span_leaf_2(Sh4Ctx& cpu) { colour_leaf<false>(cpu, 4, 12); }
void model_span_fade_leaf_0(Sh4Ctx& cpu) { colour_leaf<true>(cpu, 0, 4); }
void model_span_fade_leaf_1(Sh4Ctx& cpu) { colour_leaf<true>(cpu, 2, 8); }
void model_span_fade_leaf_2(Sh4Ctx& cpu) { colour_leaf<true>(cpu, 4, 12); }

// Quad emitter (gfx_model_emit_block_quad), first table 0C048334 and second table 0C048340.
void model_quad_leaf_0(Sh4Ctx& cpu) { quad_first(cpu); }
void model_quad_leaf_1(Sh4Ctx& cpu) { quad_next(cpu, 8, 8, 1); }
void model_quad_leaf_2(Sh4Ctx& cpu) { quad_next(cpu, 14, 12, 0); }
void model_quad_scaled_leaf_0(Sh4Ctx& cpu) { quad_scaled_first(cpu); }
void model_quad_scaled_leaf_1(Sh4Ctx& cpu) { quad_scaled_next(cpu, 8, 8); }
void model_quad_scaled_leaf_2(Sh4Ctx& cpu) { quad_scaled_next(cpu, 14, 12); }

// Strip emitter (gfx_model_emit_block_strip), first table 0C048674, slot 0: u, v at r8 + 2 / + 4, the colour word
// from the halfwords at r8 + 8 (high) and r8 + 6 (low); record at r12 { r6, fr4, fr5, fr6, u * fr3, v * fr3, word,
// - } (+28 not written). r0 = 20, FPUL = v after.
void model_strip_leaf_0(Sh4Ctx& cpu) {
    enter("model strip leaf entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    const uint32_t* const u = cpu.fr.u;
    r[0] = s16_at(cpu, 6);
    r[8] += 2;
    r[3] = next_s16(cpu);
    r[2] = swap_halves(r[0]);
    r[1] = next_s16(cpu);
    r[12] += 12;
    r[0] = s16_at(cpu, 2);
    r[8] -= 6;
    int_to_float(cpu, 0, r[3]);
    cpu.fpul = r[1];
    r[2] = extract_middle(r[0], r[2]);
    f[1] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    bus::store<uint32_t>(r[12], u[6]);
    f[0] *= f[3];
    bus::store<uint32_t>(r[12] + 12, r[2]);
    f[1] *= f[3];
    push_word(cpu, u[5]);
    push_word(cpu, u[4]);
    push_word(cpu, r[6]);
    bus::store<uint32_t>(r[12] + 16, u[0]);
    r[0] = 20;
    bus::store<uint32_t>(r[12] + 20, u[1]);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C047920, gfx_model_plain_fade_leaf_2, game::gfx::model_plain_fade_leaf_2)
VS2_GAME_FUNCTION(0x0C047B80, gfx_model_fog_leaf_0, game::gfx::model_fog_leaf_0)
VS2_GAME_FUNCTION(0x0C047BC0, gfx_model_fog_leaf_1, game::gfx::model_fog_leaf_1)
VS2_GAME_FUNCTION(0x0C047C00, gfx_model_fog_leaf_2, game::gfx::model_fog_leaf_2)
VS2_GAME_FUNCTION(0x0C047C40, gfx_model_fog_fade_leaf_0, game::gfx::model_fog_fade_leaf_0)
VS2_GAME_FUNCTION(0x0C047CA0, gfx_model_fog_fade_leaf_1, game::gfx::model_fog_fade_leaf_1)
VS2_GAME_FUNCTION(0x0C047D00, gfx_model_fog_fade_leaf_2, game::gfx::model_fog_fade_leaf_2)
VS2_GAME_FUNCTION(0x0C047F60, gfx_model_span_leaf_0, game::gfx::model_span_leaf_0)
VS2_GAME_FUNCTION(0x0C047FA0, gfx_model_span_leaf_1, game::gfx::model_span_leaf_1)
VS2_GAME_FUNCTION(0x0C047FE0, gfx_model_span_leaf_2, game::gfx::model_span_leaf_2)
VS2_GAME_FUNCTION(0x0C048020, gfx_model_span_fade_leaf_0, game::gfx::model_span_fade_leaf_0)
VS2_GAME_FUNCTION(0x0C048060, gfx_model_span_fade_leaf_1, game::gfx::model_span_fade_leaf_1)
VS2_GAME_FUNCTION(0x0C0480A0, gfx_model_span_fade_leaf_2, game::gfx::model_span_fade_leaf_2)
VS2_GAME_FUNCTION(0x0C048360, gfx_model_quad_leaf_0, game::gfx::model_quad_leaf_0)
VS2_GAME_FUNCTION(0x0C048380, gfx_model_quad_leaf_1, game::gfx::model_quad_leaf_1)
VS2_GAME_FUNCTION(0x0C0483A4, gfx_model_quad_leaf_2, game::gfx::model_quad_leaf_2)
VS2_GAME_FUNCTION(0x0C0483E0, gfx_model_quad_scaled_leaf_0, game::gfx::model_quad_scaled_leaf_0)
VS2_GAME_FUNCTION(0x0C048418, gfx_model_quad_scaled_leaf_1, game::gfx::model_quad_scaled_leaf_1)
VS2_GAME_FUNCTION(0x0C048450, gfx_model_quad_scaled_leaf_2, game::gfx::model_quad_scaled_leaf_2)
VS2_GAME_FUNCTION(0x0C0486A0, gfx_model_strip_leaf_0, game::gfx::model_strip_leaf_0)
