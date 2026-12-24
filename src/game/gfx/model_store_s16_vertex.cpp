// gfx_model_emit_block_strip's second emit table (0C048674, loaded into MACH): the entry at +4 unpacks four signed
// halfwords of the mesh stream at r8 into a vertex record at r12. Register-level, like the other emitter leaves
// (model_specular.cpp): r8 stream (restored), r12 output (ends at the record), r6 control word, fr3 the scale.
// FPSCR.SZ = 0 on entry (checked).
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

uint32_t load_s16(uint32_t address) {
    return static_cast<uint32_t>(static_cast<int32_t>(bus::load<int16_t>(address)));
}

// engine_store_s16_vertex_at12 (0C0486D2): halfwords h0..h3 at r8 + 12: fr0 = h0 * fr3, fr1 = h1 * fr3 (as floats),
// the record holds r6 at +32 from the entry r12 (offsets from the entry r12: fr8 at +36, fr9 at +40, fr10 at +44,
// fr0 at +48, fr1 at +52, the packed pair h2 | h3 << 16 at +56).
void store_s16_vertex_at12(Sh4Ctx& cpu) {
    vector_unit::require_single_moves("model emitter leaf entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    const uint32_t* const u = cpu.fr.u;
    mem_pref(r[12]);
    r[8] += 12;
    r[3] = load_s16(r[8]);
    r[8] += 2;
    r[1] = load_s16(r[8]);
    r[8] += 2;
    r[0] = load_s16(r[8]);
    r[8] += 2;
    r[12] += 44;
    cpu.fpul = r[1];
    r[0] <<= 16;
    r[2] = load_s16(r[8]);
    r[8] += 2;
    f[1] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    cpu.fpul = r[3];
    r[0] = (r[0] >> 16) | (r[2] << 16);   // xtrct r2,r0
    f[0] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    bus::store<uint32_t>(r[12], u[10]);
    f[1] *= f[3];
    bus::store<uint32_t>(r[12] + 12, r[0]);
    f[0] *= f[3];
    r[12] -= 4;
    bus::store<uint32_t>(r[12], u[9]);
    r[0] = 20;
    r[12] -= 4;
    bus::store<uint32_t>(r[12], u[8]);
    r[8] -= 20;
    r[12] -= 4;
    bus::store<uint32_t>(r[12], r[6]);
    bus::store<uint32_t>(r[12] + r[0], u[1]);
    r[0] = 16;
    bus::store<uint32_t>(r[12] + r[0], u[0]);
}

}  // namespace
}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0486D2, engine_store_s16_vertex_at12, game::gfx::store_s16_vertex_at12)
