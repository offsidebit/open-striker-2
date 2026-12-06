// Vertex leaves of the model strip emitters (model_strip_emit.cpp): each writes one 32-byte TA vertex record at r12
// from the mesh's halfword stream at r8, called through the three-entry leaf tables the emitter puts in MACH (entry 0
// writes the first vertex with fr4..fr7, entries 1 and 2 the next records with fr8..fr11 / fr12..fr15, r8 then pointing
// one / two indices back). Register protocol of their own (r8 stream, r12 output, r6 the vertex control word, MACL
// a per-normal table, fr3 the texture scale, fr4..fr15 the positions the emitter keeps in registers), so they are
// register-level rewrites that leave every register as the originals do. FPSCR.SZ = 0 on entry (checked).
//
// The leaf tables themselves (0C046BF4, 0C046C00, 0C046F78, 0C046F84, 0C0473B4, 0C0473C0, 0C0477B4, 0C0477C0) are
// data: three code addresses each.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kSpecularTerm = 0x0C047166;   // gfx_model_specular_term (listed as gfx_model_emit_store_word)
constexpr uint32_t kAlphaWord = 0x0C20F220;      // the material's alpha byte in bits 24..31
constexpr uint32_t kAlphaFloat = 0x0C20F224;     // the same byte as a float
constexpr uint32_t kFadeLevel = 0x0C045CC4;      // float: the fade factor

// Which registers a leaf reads its position from and where it writes.
struct LeafSlot {
    bool prefetch;            // `pref @r12` first (entries 1 and 2)
    uint32_t skip;            // bytes the index is past r8
    uint32_t recordAdvance;   // r12 += this before the downward stores (16 for entry 0, 48 for the others)
    int position;             // first of the four position registers (4, 8, 12)
};
constexpr LeafSlot kSlot0{false, 0, 16, 4};
constexpr LeafSlot kSlot1{true, 2, 48, 8};
constexpr LeafSlot kSlot2{true, 4, 48, 12};

int32_t next_halfword(Sh4Ctx& cpu) {
    const int32_t value = load<int16_t>(cpu.r[8]);
    cpu.r[8] += 2;
    return value;
}

// `mov.w @r8+,rN; shll2 rN; shll rN`: the s16 normal index times 8, T = bit 29 of the index.
uint32_t normal_offset(Sh4Ctx& cpu) {
    uint32_t value = static_cast<uint32_t>(next_halfword(cpu));
    value <<= 2;
    cpu.t = value >> 31;
    value <<= 1;
    return value;
}

// `fmov.s frC+2,@-r12; frC+1; frC; mov.l r6,@-r12`.
void push_position(Sh4Ctx& cpu, int position) {
    uint32_t* const r = cpu.r;
    const uint32_t* const u = cpu.fr.u;
    r[12] -= 4;
    store<uint32_t>(r[12], u[position + 2]);
    r[12] -= 4;
    store<uint32_t>(r[12], u[position + 1]);
    r[12] -= 4;
    store<uint32_t>(r[12], u[position]);
    r[12] -= 4;
    store<uint32_t>(r[12], r[6]);
}

// The word-store leaves of gfx_model_emit_block_lit (tables 0C046BF4 / 0C046C00): the cosine for the vertex's
// normal (fr0 = MACL[index * 8]) through gfx_model_specular_term, then { r6, position, 0, -, w, 0 or specular }.
// `specularAt28`: the second table's form stores the specular term at +28 instead of 0.
void word_store_leaf(Sh4Ctx& cpu, const LeafSlot& slot, bool specularAt28, uint32_t returnAddress) {
    vector_unit::require_single_moves("model emitter leaf entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    const uint32_t* const u = cpu.fr.u;
    const uint32_t callerReturn = cpu.pr;
    {
        GuestFrame frame(4);   // sts.l pr,@-r15
        store<uint32_t>(frame[0], callerReturn);
        if (slot.prefetch) mem_pref(r[12]);
        r[8] += slot.skip;
        r[0] = normal_offset(cpu);
        r[1] = cpu.macl;
        cpu.fr.u[0] = load<uint32_t>(r[0] + r[1]);
        r[3] = kSpecularTerm;
        jump_to_subroutine(kSpecularTerm, returnAddress);
    }
    r[12] += slot.recordAdvance;
    r[8] -= slot.skip + 2;
    push_position(cpu, slot.position);
    r[0] = 0;
    store<uint32_t>(r[12] + 16, r[0]);
    if (!specularAt28) store<uint32_t>(r[12] + 28, r[0]);
    r[0] = 24;
    store<uint32_t>(r[12] + r[0], u[slot.position + 3]);
    if (specularAt28) {
        r[0] = 28;
        store<uint32_t>(r[12] + r[0], u[0]);
    }
    cpu.pr = callerReturn;
}

// The textured leaves of gfx_model_emit_dispatch's first table (0C046F78): the s16 texture coordinates u, v at
// r8 + `skip` (past the vertex's earlier records) scaled by fr3: { r6, position, u, v, w, 0 }. `uFirst`: entry 0
// converts u first (FPUL ends with v), the others v first.
void textured_leaf(Sh4Ctx& cpu, const LeafSlot& slot, uint32_t skip, bool uFirst) {
    vector_unit::require_single_moves("model emitter leaf entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    const uint32_t* const u = cpu.fr.u;
    if (slot.prefetch) mem_pref(r[12]);
    r[8] += skip;
    r[3] = static_cast<uint32_t>(next_halfword(cpu));
    r[0] = static_cast<uint32_t>(next_halfword(cpu));
    r[12] += slot.recordAdvance;
    if (uFirst) {
        cpu.fpul = r[3];
        f[2] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
        cpu.fpul = r[0];
        f[1] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    } else {
        cpu.fpul = r[0];
        f[1] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
        cpu.fpul = r[3];
        f[2] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    }
    f[2] *= f[3];
    f[1] *= f[3];
    r[8] -= skip + 4;
    push_position(cpu, slot.position);
    r[0] = 20;
    store<uint32_t>(r[12] + r[0], u[1]);
    r[0] = 16;
    store<uint32_t>(r[12] + r[0], u[2]);
    r[0] = 24;
    store<uint32_t>(r[12] + r[0], u[slot.position + 3]);
    r[0] = 0;
    store<uint32_t>(r[12] + 28, r[0]);
}

// The leaves of gfx_model_emit_block_run's first table (0C0473B4): the float before the normal's cosine
// (fr2 = MACL[index * 8 - 4], fr0 = the cosine, unused) into { r6, position, fr2, -, w, 0 }. pr is pushed and
// popped although nothing is called.
void run_leaf(Sh4Ctx& cpu, const LeafSlot& slot) {
    vector_unit::require_single_moves("model emitter leaf entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    const uint32_t* const u = cpu.fr.u;
    GuestFrame frame(4);   // sts.l pr,@-r15 ... lds.l @r15+,pr
    store<uint32_t>(frame[0], cpu.pr);
    if (slot.prefetch) mem_pref(r[12]);
    r[8] += slot.skip;
    r[0] = normal_offset(cpu);
    r[1] = cpu.macl;
    cpu.fr.u[0] = load<uint32_t>(r[0] + r[1]);
    r[1] -= 4;
    cpu.fr.u[2] = load<uint32_t>(r[0] + r[1]);
    r[12] += slot.recordAdvance;
    r[8] -= slot.skip + 2;
    push_position(cpu, slot.position);
    r[0] = 16;
    store<uint32_t>(r[12] + r[0], u[2]);
    r[0] = 24;
    store<uint32_t>(r[12] + r[0], u[slot.position + 3]);
    r[0] = 0;
    store<uint32_t>(r[12] + 28, r[0]);
    cpu.pr = load<uint32_t>(frame[0]);
}

// The leaves of gfx_model_emit_block_plain (tables 0C0477B4 / 0C0477C0): the colour word for the vertex's normal
// (MACL[index * 8]) with the material's alpha in its top byte - the alpha word at 0C20F220, or (`faded`) the alpha
// float at 0C20F224 times the fade level 0C045CC4, truncated - into { r6, position, 0, -, colour, 0 }. r12 is
// first moved to the record's +12 (the position's third float), then stepped back.
void colour_leaf(Sh4Ctx& cpu, const LeafSlot& slot, bool faded) {
    vector_unit::require_single_moves("model emitter leaf entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    const uint32_t* const u = cpu.fr.u;
    if (slot.prefetch) mem_pref(r[12]);
    r[8] += slot.skip;
    r[2] = normal_offset(cpu);
    r[0] = cpu.macl;
    r[12] += slot.recordAdvance - 4;
    r[0] = load<uint32_t>(r[0] + r[2]);
    if (faded) {
        r[1] = kAlphaFloat;
        f[0] = load<float>(r[1]);
        r[1] = kFadeLevel;
        f[2] = load<float>(r[1]);
        f[0] *= f[2];
        cpu.fpul = op_ftrc(f[0]);
        r[1] = cpu.fpul;
        r[1] <<= 24;
    } else {
        r[1] = kAlphaWord;
        r[1] = load<uint32_t>(r[1]);
    }
    r[0] |= r[1];
    r[8] -= slot.skip + 2;
    store<uint32_t>(r[12], u[slot.position + 2]);
    store<uint32_t>(r[12] + 12, r[0]);
    r[0] = 0;
    store<uint32_t>(r[12] + 16, r[0]);
    r[12] -= 4;
    store<uint32_t>(r[12], u[slot.position + 1]);
    r[12] -= 4;
    store<uint32_t>(r[12], u[slot.position]);
    r[12] -= 4;
    store<uint32_t>(r[12], r[6]);
    r[0] = 0;
    store<uint32_t>(r[12] + 16, r[0]);
}

}  // namespace

void model_lit_leaf_0(Sh4Ctx& cpu) { word_store_leaf(cpu, kSlot0, false, 0x0C046C32); }
void model_lit_leaf_1(Sh4Ctx& cpu) { word_store_leaf(cpu, kSlot1, false, 0x0C046C76); }
void model_lit_leaf_2(Sh4Ctx& cpu) { word_store_leaf(cpu, kSlot2, false, 0x0C046CB6); }
void model_lit_specular_leaf_0(Sh4Ctx& cpu) { word_store_leaf(cpu, kSlot0, true, 0x0C046CF2); }
void model_lit_specular_leaf_1(Sh4Ctx& cpu) { word_store_leaf(cpu, kSlot1, true, 0x0C046D36); }
void model_lit_specular_leaf_2(Sh4Ctx& cpu) { word_store_leaf(cpu, kSlot2, true, 0x0C046D76); }

void model_textured_leaf_0(Sh4Ctx& cpu) { textured_leaf(cpu, kSlot0, 2, true); }
void model_textured_leaf_1(Sh4Ctx& cpu) { textured_leaf(cpu, kSlot1, 8, false); }
void model_textured_leaf_2(Sh4Ctx& cpu) { textured_leaf(cpu, kSlot2, 14, false); }

void model_run_leaf_0(Sh4Ctx& cpu) { run_leaf(cpu, kSlot0); }
void model_run_leaf_1(Sh4Ctx& cpu) { run_leaf(cpu, kSlot1); }
void model_run_leaf_2(Sh4Ctx& cpu) { run_leaf(cpu, kSlot2); }

void model_colour_leaf_0(Sh4Ctx& cpu) { colour_leaf(cpu, kSlot0, false); }
void model_colour_leaf_1(Sh4Ctx& cpu) { colour_leaf(cpu, kSlot1, false); }
void model_colour_leaf_2(Sh4Ctx& cpu) { colour_leaf(cpu, kSlot2, false); }
void model_faded_colour_leaf_0(Sh4Ctx& cpu) { colour_leaf(cpu, kSlot0, true); }
void model_faded_colour_leaf_1(Sh4Ctx& cpu) { colour_leaf(cpu, kSlot1, true); }

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C046C20, gfx_model_emit_word_store_16_28, game::gfx::model_lit_leaf_0)
VS2_GAME_FUNCTION(0x0C046C60, gfx_model_emit_word_store_16_28_dup, game::gfx::model_lit_leaf_1)
VS2_GAME_FUNCTION(0x0C046CA0, gfx_model_emit_word_store_16_28_repeat, game::gfx::model_lit_leaf_2)
VS2_GAME_FUNCTION(0x0C046CE0, gfx_model_emit_word_store_16, game::gfx::model_lit_specular_leaf_0)
VS2_GAME_FUNCTION(0x0C046D20, gfx_model_emit_word_store_16_dup, game::gfx::model_lit_specular_leaf_1)
VS2_GAME_FUNCTION(0x0C046D60, gfx_model_emit_word_store_16_repeat, game::gfx::model_lit_specular_leaf_2)
VS2_GAME_FUNCTION(0x0C046FA0, gfx_model_emit_leaf_24, game::gfx::model_textured_leaf_0)
VS2_GAME_FUNCTION(0x0C046FE0, gfx_model_emit_leaf_25, game::gfx::model_textured_leaf_1)
VS2_GAME_FUNCTION(0x0C047020, gfx_model_emit_leaf_25_prefetch, game::gfx::model_textured_leaf_2)
VS2_GAME_FUNCTION(0x0C0473E0, gfx_model_leaf_22, game::gfx::model_run_leaf_0)
VS2_GAME_FUNCTION(0x0C047420, gfx_model_leaf_24, game::gfx::model_run_leaf_1)
VS2_GAME_FUNCTION(0x0C047460, gfx_model_leaf_24_stride4, game::gfx::model_run_leaf_2)
VS2_GAME_FUNCTION(0x0C0477E0, gfx_model_leaf_19, game::gfx::model_colour_leaf_0)
VS2_GAME_FUNCTION(0x0C047820, gfx_model_leaf_21, game::gfx::model_colour_leaf_1)
VS2_GAME_FUNCTION(0x0C047860, gfx_model_leaf_21_stride4, game::gfx::model_colour_leaf_2)
VS2_GAME_FUNCTION(0x0C0478A0, gfx_model_leaf_26_prefetch, game::gfx::model_faded_colour_leaf_0)
VS2_GAME_FUNCTION(0x0C0478E0, gfx_model_leaf_28, game::gfx::model_faded_colour_leaf_1)
