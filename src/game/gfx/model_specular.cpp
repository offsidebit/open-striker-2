// The lit-vertex leaves of the model emitters (gfx_model_emit_dispatch and the emit tables at 0C046BF4..0C046D60):
// each writes one 32-byte vertex record at r12 (the next tile-accelerator slot) from the mesh's halfword stream at r8,
// with a specular term computed by gfx_model_specular_term from the cosine the emitter's table at MACL holds for the
// vertex's normal. They follow the emitters' register protocol (r8 stream, r12 output, r6 control word, fr3 the
// texture scale, fr4..fr15 the colours the emitter keeps in registers), so they are register-level rewrites that
// leave every register as the originals do. FPSCR.SZ = 0 on entry (checked): the emitters' single moves.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

// The exponent of the specular term, as util_read_block_header stores it: the model header's clamped halfword times
// four (0, 4, .. 40), the byte offset into the power table at 0C047184 the original jumps into.
constexpr uint32_t kSpecularExponent = 0x0C045E3C;
constexpr uint32_t kPowerTable = 0x0C047184;
constexpr uint32_t kOne = 0x3F800000;   // 1.0f

// Raises the specular base in fr0 (= fr2, the squared half-angle cosine) to the power the table entry at `offset`
// computes: the entries are tails of one chain of squarings and products, so fr2 is squared along the way exactly
// as the original's instructions do. An offset off the table (never stored by the header reader, but the word starts
// as whatever the code area held) takes the original's jump.
void raise_specular(Sh4Ctx& cpu, uint32_t offset) {
    float* const f = cpu.fr.f;
    switch (offset) {
        case 0:
        case 4: break;
        case 8: f[0] *= f[0]; break;
        case 12:
            f[2] *= f[2];
            f[0] *= f[2];
            break;
        case 16:
            f[0] *= f[0];
            f[0] *= f[0];
            break;
        case 20:
            f[2] *= f[2];
            f[2] *= f[2];
            f[0] *= f[2];
            break;
        case 24:
            f[2] *= f[2];
            f[0] *= f[2];
            f[0] *= f[2];
            break;
        case 28:
            f[2] *= f[2];
            f[0] *= f[2];
            f[2] *= f[2];
            f[0] *= f[2];
            break;
        case 32:
        case 36:
        case 40:
            // Three, four or five squarings.
            for (uint32_t squarings = (offset - 20) / 4; squarings > 0; --squarings) f[0] *= f[0];
            break;
        default: tail_call_game(kPowerTable + offset); break;
    }
}

// gfx_model_specular_term (fr0 = the cosine between the normal and the half-angle vector): 0 unless the cosine is
// positive and 2 cos^2 - 1 (the cosine of the doubled angle) is above 0 after subtracting 1 from a value above 1;
// then (2 cos^2 - 1)^2 raised further by the model's specular exponent. Leaves fr1 = 1, fr2 the last squared base, T
// the last comparison and r0 the exponent word, as the original does.
void specular_term(Sh4Ctx& cpu) {
    vector_unit::require_single_moves("gfx_model_specular_term entered with FPSCR.SZ=1");
    float* const f = cpu.fr.f;
    cpu.fr.u[2] = cpu.fr.u[0];
    cpu.fr.u[0] = 0;
    cpu.t = f[2] > f[0];
    f[2] *= f[2];
    cpu.fr.u[1] = kOne;
    if (!cpu.t) return;
    f[2] += f[2];
    cpu.t = f[2] > f[1];
    f[2] -= f[1];
    if (!cpu.t) return;
    f[2] *= f[2];
    cpu.r[0] = bus::load<uint32_t>(kSpecularExponent);
    cpu.fr.u[0] = cpu.fr.u[2];
    raise_specular(cpu, cpu.r[0]);
}

// The cosine of the vertex's normal: the s16 normal index at r8 (r8 advances past it) times 8 into the table at
// MACL. Leaves r0 = the byte offset, r1 = MACL and T = bit 29 of the index (the original's shll2/shll).
void load_normal_cosine(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[0] = static_cast<uint32_t>(static_cast<int32_t>(bus::load<int16_t>(r[8])));
    r[8] += 2;
    r[0] <<= 2;
    cpu.t = r[0] >> 31;
    r[0] <<= 1;
    r[1] = cpu.macl;
    cpu.fr.u[0] = bus::load<uint32_t>(r[1] + r[0]);
}

int32_t next_halfword(Sh4Ctx& cpu) {
    const int32_t value = bus::load<int16_t>(cpu.r[8]);
    cpu.r[8] += 2;
    return value;
}

// The record the textured leaves write: { r6, colour (3 floats), u, v, the colour's fourth float, specular }, at
// r12 + `recordAdvance` - 16; r12 ends at that record. `colour` is the first of the four colour registers.
void store_textured_record(Sh4Ctx& cpu, uint32_t recordAdvance, int colour) {
    uint32_t* const r = cpu.r;
    const uint32_t* const u = cpu.fr.u;
    r[12] += recordAdvance;
    r[12] -= 4;
    bus::store<uint32_t>(r[12], u[colour + 2]);
    r[12] -= 4;
    bus::store<uint32_t>(r[12], u[colour + 1]);
    r[12] -= 4;
    bus::store<uint32_t>(r[12], u[colour]);
    r[12] -= 4;
    bus::store<uint32_t>(r[12], r[6]);
    bus::store<uint32_t>(r[12] + 20, u[1]);
    bus::store<uint32_t>(r[12] + 16, u[2]);
    bus::store<uint32_t>(r[12] + 24, u[colour + 3]);
    r[0] = 28;
    bus::store<uint32_t>(r[12] + r[0], u[0]);
}

// The textured leaves: after the normal index (at r8 + `normalSkip`) come the s16 texture coordinates u, v, scaled
// by fr3. `vFirst` is the order the original converts them in (FPUL ends with the other one).
void textured_vertex(Sh4Ctx& cpu, uint32_t normalSkip, uint32_t recordAdvance, int colour, bool vFirst,
                     bool prefetch) {
    vector_unit::require_single_moves("model emitter leaf entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    if (prefetch) mem_pref(r[12]);
    r[8] += normalSkip;
    load_normal_cosine(cpu);
    specular_term(cpu);
    r[3] = static_cast<uint32_t>(next_halfword(cpu));
    r[0] = static_cast<uint32_t>(next_halfword(cpu));
    r[8] -= normalSkip + 6;
    if (vFirst) {
        cpu.fpul = r[0];
        f[1] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
        cpu.fpul = r[3];
        f[2] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    } else {
        cpu.fpul = r[3];
        f[2] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
        cpu.fpul = r[0];
        f[1] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    }
    f[2] *= f[3];
    f[1] *= f[3];
    store_textured_record(cpu, recordAdvance, colour);
}

// The untextured leaves: the table entry before the cosine holds a second float (fr3), stored at +16 of the record
// in place of u (no v); r3 is left at the specular routine's address the original calls through.
void untextured_vertex(Sh4Ctx& cpu, uint32_t normalSkip, int colour) {
    constexpr uint32_t kSpecularTerm = 0x0C047166;
    vector_unit::require_single_moves("model emitter leaf entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    const uint32_t* const u = cpu.fr.u;
    mem_pref(r[12]);
    r[8] += normalSkip;
    load_normal_cosine(cpu);
    r[1] -= 4;
    cpu.fr.u[3] = bus::load<uint32_t>(r[1] + r[0]);
    r[3] = kSpecularTerm;
    specular_term(cpu);
    r[8] -= normalSkip + 2;
    r[12] += 48;
    r[12] -= 4;
    bus::store<uint32_t>(r[12], u[colour + 2]);
    r[12] -= 4;
    bus::store<uint32_t>(r[12], u[colour + 1]);
    r[12] -= 4;
    bus::store<uint32_t>(r[12], u[colour]);
    r[12] -= 4;
    bus::store<uint32_t>(r[12], r[6]);
    bus::store<uint32_t>(r[12] + 16, u[3]);
    bus::store<uint32_t>(r[12] + 24, u[colour + 3]);
    r[0] = 28;
    bus::store<uint32_t>(r[12] + r[0], u[0]);
}

}  // namespace

// gfx_model_specular_term (0C047166; listed as gfx_model_emit_store_word).
void model_specular_term(Sh4Ctx& cpu) { specular_term(cpu); }

// Entry 0 of the specular power table (0C047184): no further power, fr0 stays the squared base (the original
// branches straight to the table's rts, as entry 4 at 0C047188 does).
void model_specular_power_0() {}

// Entry 28 of the specular power table (0C0471A0): fr2 squared into fr0 twice, fr2 squared again in between.
void model_specular_power_28(Sh4Ctx& cpu) {
    vector_unit::require_single_moves("specular power entry entered with FPSCR.SZ=1");
    raise_specular(cpu, 28);
}

// gfx_model_emit_leaf_31: textured, the normal index first, record at r12 (colours fr4..fr7).
void model_emit_leaf_31(Sh4Ctx& cpu) { textured_vertex(cpu, 0, 16, 4, false, false); }

// gfx_model_emit_leaf_33: textured, normal index at r8 + 6, record at r12 + 32 (colours fr8..fr11).
void model_emit_leaf_33(Sh4Ctx& cpu) { textured_vertex(cpu, 6, 48, 8, true, true); }

// gfx_model_emit_leaf_33_stride12: textured, normal index at r8 + 12, record at r12 + 32 (colours fr12..fr15).
void model_emit_leaf_33_stride12(Sh4Ctx& cpu) { textured_vertex(cpu, 12, 48, 12, true, true); }

// gfx_model_leaf_26: untextured, normal index at r8 + 2, record at r12 + 32 (colours fr8..fr11).
void model_leaf_26(Sh4Ctx& cpu) { untextured_vertex(cpu, 2, 8); }

// gfx_model_leaf_26_stride4: untextured, normal index at r8 + 4, record at r12 + 32 (colours fr12..fr15).
void model_leaf_26_stride4(Sh4Ctx& cpu) { untextured_vertex(cpu, 4, 12); }

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C047166, gfx_model_emit_store_word, game::gfx::model_specular_term)
VS2_GAME_FUNCTION(0x0C0471A0, sub_0c0471a0, game::gfx::model_specular_power_28)
VS2_GAME_FUNCTION(0x0C047184, sub_0c047184, game::gfx::model_specular_power_0)
VS2_GAME_FUNCTION(0x0C047060, gfx_model_emit_leaf_31, game::gfx::model_emit_leaf_31)
VS2_GAME_FUNCTION(0x0C0470C0, gfx_model_emit_leaf_33, game::gfx::model_emit_leaf_33)
VS2_GAME_FUNCTION(0x0C047120, gfx_model_emit_leaf_33_stride12, game::gfx::model_emit_leaf_33_stride12)
VS2_GAME_FUNCTION(0x0C0474E0, gfx_model_leaf_26, game::gfx::model_leaf_26)
VS2_GAME_FUNCTION(0x0C047520, gfx_model_leaf_26_stride4, game::gfx::model_leaf_26_stride4)
