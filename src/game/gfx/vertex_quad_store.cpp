// Helpers of the clipping vertex emitter at 0C0427xx (gfx_vertex_emit_block's group): they store one 32-byte TA
// vertex record at r12 - { r4 (control word), fr4, fr5, fr6 (x, y, 1/w), 0, -, r5 (colour), 0 } - with the colour's
// alpha byte scaled by the fade level while the model is drawn faded. Called with `bsr` and a private register
// protocol (r0 / r2 = vertex offsets into the block at r14, r1 / r3 = their position offsets, r8 scratch, r12 the
// store-queue pointer), so they are register-level rewrites.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kPartial = 0x0C045CC0;      // word: the model is drawn faded
constexpr uint32_t kFadeAlpha = 0x0C045CC8;    // word: the alpha scale (0..256) while faded
constexpr uint32_t kNearWLiteral = 0x0C042B64; // literal holding 0C20E19C, the float handed to the divide in fr3
constexpr uint32_t kPerspectiveDivide = 0x0C04143C;   // gfx_vertex_perspective_divide
constexpr uint32_t kColourScale = 0x0C041488;         // gfx_color_scale_u8_by_inv255

// `swap.w rS,rD; mov.w @(4,r8),r0; xtrct r0,rD`: the two s16 halfwords at r8 + 2 and r8 + 4 packed (+2 in the low
// half, +4 in the high half); r0 = the second, sign-extended.
uint32_t pack_halfwords(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[0] = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(r[8] + 2)));
    uint32_t packed = (r[0] << 16) | (r[0] >> 16);
    r[0] = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(r[8] + 4)));
    return (r[0] << 16) | (packed >> 16);
}

void load_position(Sh4Ctx& cpu, uint32_t& address, int first) {
    for (int i = 0; i < 3; ++i) {
        cpu.fr.u[first + i] = load<uint32_t>(address);
        address += 4;
    }
}

}  // namespace

// gfx_vertex_emit_quad_store (0C042AA0): the record; faded, r5's top byte becomes (top byte * 0C045CC8 low
// halfword) >> 8 (mulu.w: MACL keeps the product). r0 = 0, T = not faded, r12 past the record.
void vertex_quad_store(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    const uint32_t* const u = cpu.fr.u;
    r[0] = kPartial;
    r[0] = load<uint32_t>(r[0]);
    cpu.t = r[0] == 0;
    r[0] = 0;
    if (!cpu.t) {
        r[1] = load<uint32_t>(kFadeAlpha);
        r[2] = r[5] >> 24;
        cpu.macl = (r[1] & 0xFFFF) * (r[2] & 0xFFFF);
        r[2] = cpu.macl;
        r[2] >>= 8;
        r[2] <<= 24;
        r[5] <<= 8;
        r[5] >>= 8;
        r[5] |= r[2];
    }
    r[12] += 28;
    store<uint32_t>(r[12], r[0]);
    r[12] -= 4;
    store<uint32_t>(r[12], r[5]);
    r[12] -= 4;
    r[12] -= 4;
    store<uint32_t>(r[12], r[0]);
    r[12] -= 4;
    store<uint32_t>(r[12], u[6]);
    r[12] -= 4;
    store<uint32_t>(r[12], u[5]);
    r[12] -= 4;
    store<uint32_t>(r[12], u[4]);
    r[12] -= 4;
    store<uint32_t>(r[12], r[4]);
    mem_pref(r[12]);
    r[12] += 32;
}

// gfx_vertex_emit_quad_pack (0C042B00): vertex r0 of the block at r14 (r8 = its record; r5 = its two halfwords)
// with the position at r14 + r1 (r1 left past it), then the record.
void vertex_quad_pack(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[8] = load<uint32_t>(r[0] + r[14]);
    r[5] = pack_halfwords(cpu);
    r[1] += r[14];
    load_position(cpu, r[1], 4);
    vertex_quad_store(cpu);   // bra 0C042AA0
}

// gfx_vertex_emit_quad_setup (0C042B16): vertices r0 (r6, fr4..fr6 from r14 + r1) and r2 (r7, fr8..fr10 from
// r14 + r3), fr3 = *0C20E19C, then the perspective divide and the colour scale (generated / bound callees reading
// these registers) and the record.
void vertex_quad_setup(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    const uint32_t callerReturn = cpu.pr;
    {
        GuestFrame frame(4);   // sts.l pr,@-r15
        store<uint32_t>(frame[0], callerReturn);
        r[8] = load<uint32_t>(r[0] + r[14]);
        r[6] = pack_halfwords(cpu);
        r[1] += r[14];
        load_position(cpu, r[1], 4);
        r[0] = r[2];
        r[8] = load<uint32_t>(r[0] + r[14]);
        r[7] = pack_halfwords(cpu);
        r[3] += r[14];
        load_position(cpu, r[3], 8);
        r[0] = kNearWLiteral;
        r[0] = load<uint32_t>(r[0]);
        r[1] = kPerspectiveDivide;
        cpu.fr.u[3] = load<uint32_t>(r[0]);
        jump_to_subroutine(kPerspectiveDivide, 0x0C042B48);
        r[0] = kColourScale;
        jump_to_subroutine(kColourScale, 0x0C042B4E);
        cpu.pr = 0x0C042B52;   // bsr 0C042AA0
        vertex_quad_store(cpu);
        cpu.pr = load<uint32_t>(frame[0]);
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C042AA0, gfx_vertex_emit_quad_store, game::gfx::vertex_quad_store)
VS2_GAME_FUNCTION(0x0C042B00, gfx_vertex_emit_quad_pack, game::gfx::vertex_quad_pack)
VS2_GAME_FUNCTION(0x0C042B16, gfx_vertex_emit_quad_setup, game::gfx::vertex_quad_setup)
