// Leaf 24 of the model emitters: one untextured lit vertex record at r12 (which it leaves in place) from the mesh's
// halfword stream at r8, in the emitters' register protocol (r8 stream, r12 output, r6 control word, MACL the cosine
// table, fr4..fr7 the colour), so it is a register-level rewrite that leaves every register as the original does.
// FPSCR.SZ = 0 on entry (checked).
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::gfx {

// gfx_model_leaf_24_prefetch @0C0474A0: the s16 normal index at r8 times 8 selects the cosine (fr0) and the float
// before it (fr3) in the table at MACL; gfx_model_specular_term (0C047166, listed as gfx_model_emit_store_word) turns
// the cosine into the specular term; then the record { r6, fr4, fr5, fr6, fr3, -, fr7, specular } is stored at r12
// (its first four words pushed downwards from r12 + 16). r8 and r12 are left where they started.
void model_leaf_24(Sh4Ctx& cpu) {
    constexpr uint32_t kSpecularTerm = 0x0C047166, kReturn = 0x0C0474B6;
    vector_unit::require_single_moves("model emitter leaf entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    const uint32_t* const u = cpu.fr.u;
    const uint32_t returnAddress = cpu.pr;
    {
        GuestFrame frame(4);   // saved pr
        store<uint32_t>(frame[0], returnAddress);
        r[0] = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(r[8])));
        r[8] += 2;
        r[0] <<= 2;
        cpu.t = r[0] >> 31;
        r[0] <<= 1;
        r[1] = cpu.macl;
        cpu.fr.u[0] = load<uint32_t>(r[1] + r[0]);
        r[1] -= 4;
        cpu.fr.u[3] = load<uint32_t>(r[1] + r[0]);
        r[3] = kSpecularTerm;
        jump_to_subroutine(kSpecularTerm, kReturn);
    }
    r[12] += 16;
    r[8] -= 2;
    r[12] -= 4;
    store<uint32_t>(r[12], u[6]);
    r[12] -= 4;
    store<uint32_t>(r[12], u[5]);
    r[12] -= 4;
    store<uint32_t>(r[12], u[4]);
    r[12] -= 4;
    store<uint32_t>(r[12], r[6]);
    store<uint32_t>(r[12] + 16, u[3]);
    store<uint32_t>(r[12] + 24, u[7]);
    r[0] = 28;
    store<uint32_t>(r[12] + r[0], u[0]);
    cpu.pr = returnAddress;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0474A0, gfx_model_leaf_24_prefetch, game::gfx::model_leaf_24)
