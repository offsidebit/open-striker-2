// The vertex-colour sub-drawer's near-plane clipper stages (texture id -3 meshes; the clip stage 0C040000 and the
// triangle clipper 0C0404E0 call them). They send 64-byte TA vertices through the store queues - {PCW, x, y, 1/w,
// u, v, -, -} then the colour as four floats and an empty offset colour - and keep lit vertices in a ring of four
// 64-byte slots in scratch memory at 0C03FCA0 (it overlays two unused mesh-mode setters, shinobi_mesh_mode.cpp).
//
// Private register protocol (all hand-written): r6 = store-queue write pointer (advanced by 64 per vertex), r5 =
// list write pointer (advanced by 64 per vertex), r3 = strip countdown, r11 / r0 = ring slot numbers, r12 = near
// limit (float bits), r7 = the 1/w given to points on the near plane (float bits), T = strip end for the ring
// vertices. A lit vertex is in fr4..fr7 (depth, x, y, 1/w), its colour in fr8..fr11 and its u, v at @r1.
//
// The PCW of a vertex is its own store-queue address (0xE0..., "vertex, strip continues"), or for the last vertex
// that address shifted right arithmetically (0xF0...) or the constant 0xF0000000.
//
// These are register-level rewrites: every register the originals change is changed the same way, the scratch
// float registers included, and FPSCR.SZ is back to 0 at exit.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sdk/shinobi_fpu.h"

namespace vs2::game::sdk {
namespace {

using namespace shinobi;

constexpr uint32_t kRing = 0x0C03FCA0;          // four 64-byte slots: {depth, x, y, 1/w, u, v, colour[4]}
constexpr uint32_t kRingSlotShift = 6;
constexpr uint32_t kRingColour = kRing + 24;     // where the colour copy addresses the slots from (0C03FCB8)
constexpr uint32_t kRingSlotEnd = kRing + 40;    // where a slot is filled from, downwards (0C03FCC8)
constexpr uint32_t kVertexBytes = 64;

}  // namespace

// 0C040320: sends the vertex just lit. x and y are multiplied by 1/w (fr7) in place; the countdown r3 ends the strip
// at zero (T = countdown reached zero at exit).
void model_vc_send_lit_vertex(Sh4Ctx& cpu) {
    require_single_moves(cpu, "model_vc_send_lit_vertex entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t& queue = r[6];
    toggle_pair_moves(cpu);
    queue += 24;
    load_pair(cpu, 2, r[1]);   // u, v
    f[6] *= f[7];
    push_pair(cpu, 2, queue);   // +16
    f[5] *= f[7];
    cpu.fr.u[2] = kZeroBits;
    r[0] = queue;
    cpu.fr.u[3] = kZeroBits;
    cpu.t = r[0] & 1;   // shar
    r[0] = static_cast<uint32_t>(static_cast<int32_t>(r[0]) >> 1);
    push_pair(cpu, 6, queue);   // +8: y, 1/w
    r[3] -= 1;
    cpu.t = r[3] == 0;
    push_pair(cpu, 4, queue);   // +0: depth (overwritten by the PCW), x
    if (!cpu.t) r[0] = queue;
    W32(queue, r[0]);
    mem_pref(queue);
    queue += kVertexBytes;
    push_pair(cpu, 2, queue);   // +56: empty offset colour
    r[5] += kVertexBytes;
    push_pair(cpu, 2, queue);   // +48
    push_pair(cpu, 10, queue);   // +40: colour
    push_pair(cpu, 8, queue);   // +32
    toggle_pair_moves(cpu);
    mem_pref(queue);
    queue += 32;
}

// 0C040360: keeps the lit vertex (fr4..fr7, u and v from @r1, colour fr8..fr11) in ring slot r11 & 3. r10 is left
// pointing at the slot, fr2/fr3 hold u and v.
void model_vc_keep_ring_vertex(Sh4Ctx& cpu) {
    require_single_moves(cpu, "model_vc_keep_ring_vertex entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    r[0] = r[11];
    r[10] = kRingSlotShift;
    r[0] &= 3;
    r[0] <<= kRingSlotShift;
    r[10] = kRingSlotEnd;
    toggle_pair_moves(cpu);
    r[10] += r[0];
    load_pair(cpu, 2, r[1]);
    push_pair(cpu, 10, r[10]);
    push_pair(cpu, 8, r[10]);
    push_pair(cpu, 2, r[10]);
    push_pair(cpu, 6, r[10]);
    push_pair(cpu, 4, r[10]);
    toggle_pair_moves(cpu);
}

// 0C040380: copies the colour of ring slot r11 & 3 into the two slots before it (flat shading: the strip's next two
// vertices repeat the colour of the vertex that completes the triangle). Leaves the colour in fr8..fr11, r10 at
// 0C03FCB8 and r0 at the last slot's offset + 8.
void model_vc_ring_copy_colour(Sh4Ctx& cpu) {
    require_single_moves(cpu, "model_vc_ring_copy_colour entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    r[1] = kRingSlotShift;
    r[10] = kRingColour;
    r[0] = r[11];
    r[0] &= 3;
    r[0] <<= kRingSlotShift;
    toggle_pair_moves(cpu);
    load_pair(cpu, 8, r[0] + r[10]);
    r[0] += 8;
    load_pair(cpu, 10, r[0] + r[10]);
    for (int back = 0; back < 2; ++back) {
        r[0] += static_cast<uint32_t>(-72);
        r[0] &= 0xFF;   // extu.b: the previous slot, wrapping in the ring
        store_pair(cpu, 8, r[0] + r[10]);
        r[0] += 8;
        store_pair(cpu, 10, r[0] + r[10]);
    }
    toggle_pair_moves(cpu);
}

// 0C0403C0: sends ring slot r0 & 3, x and y divided by w (multiplied by the slot's 1/w). T (from the caller) ends
// the strip: the PCW is then 0xF0000000. Leaves r10 at the slot's colour + 8 (+40) and r2 at the vertex.
void model_vc_send_ring_vertex(Sh4Ctx& cpu) {
    require_single_moves(cpu, "model_vc_send_ring_vertex entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t& queue = r[6];
    r[1] = kRingSlotShift;
    r[10] = kRing;
    r[0] &= 3;
    toggle_pair_moves(cpu);
    r[0] <<= kRingSlotShift;
    cpu.fr.u[6] = kZeroBits;
    r[10] += r[0];
    cpu.fr.u[7] = kZeroBits;
    r[2] = static_cast<uint32_t>(-16);
    pop_pair(cpu, 0, r[10]);   // depth, x
    r[2] <<= 16;
    pop_pair(cpu, 2, r[10]);   // y, 1/w
    queue += 24;
    pop_pair(cpu, 4, r[10]);   // u, v
    f[2] *= f[3];
    pop_pair(cpu, 8, r[10]);   // colour
    f[1] *= f[3];
    load_pair(cpu, 10, r[10]);
    r[2] <<= 8;   // 0xF0000000
    push_pair(cpu, 4, queue);
    r[5] += kVertexBytes;
    push_pair(cpu, 2, queue);
    push_pair(cpu, 0, queue);
    if (!cpu.t) r[2] = queue;
    W32(queue, r[2]);
    r[2] = queue;
    mem_pref(queue);
    queue += kVertexBytes;
    push_pair(cpu, 6, queue);   // empty offset colour
    push_pair(cpu, 6, queue);
    push_pair(cpu, 10, queue);
    push_pair(cpu, 8, queue);
    mem_pref(queue);
    toggle_pair_moves(cpu);
    queue += 32;
}

// 0C040420: sends the point where the edge from ring slot r0 & 3 (a) to ring slot r11 & 3 (b) meets the near plane
// (r12): t = (near - a.depth) / (b.depth - a.depth), every attribute a + t * (b - a), x and y multiplied by the
// near plane's 1/w (r7). T (from the caller) ends the strip. Bytes 24..31 of the vertex are not written.
void model_vc_send_near_point(Sh4Ctx& cpu) {
    require_single_moves(cpu, "model_vc_send_near_point entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t& queue = r[6];
    uint32_t& a = r[10];
    uint32_t& b = r[2];
    r[1] = kRingSlotShift;
    a = kRing;
    r[0] &= 3;
    r[0] <<= kRingSlotShift;
    b = a;
    a += r[0];
    r[0] = r[11];
    r[0] &= 3;
    cpu.fr.u[2] = R32(a);   // a.depth
    r[0] <<= kRingSlotShift;
    cpu.fpul = r[12];
    b += r[0];
    cpu.fr.u[0] = cpu.fpul;   // near limit
    cpu.fr.u[1] = R32(b);   // b.depth
    f[0] -= f[2];
    b += 32;
    toggle_pair_moves(cpu);
    queue += 48;
    f[1] -= f[2];
    load_pair(cpu, 4, b);   // b.colour[2], b.colour[3]
    b += static_cast<uint32_t>(-8);
    cpu.fpul = r[7];
    a += 32;
    f[0] /= f[1];   // t
    // Three attribute pairs, at slot +32, +24 and +16: a + t * (b - a).
    for (int pair = 0; pair < 3; ++pair) {
        load_pair(cpu, 2, a);
        a += static_cast<uint32_t>(-8);
        if (pair == 2) cpu.fr.u[1] = cpu.fpul;   // the near plane's 1/w
        f[4] -= f[2];
        f[5] -= f[3];
        if (pair == 2) queue += static_cast<uint32_t>(-8);   // skips bytes 24..31
        f[2] = f[0] * f[4] + f[2];
        f[3] = f[0] * f[5] + f[3];
        push_pair(cpu, 2, queue);
        if (pair == 2) break;
        load_pair(cpu, 4, b);
        b += static_cast<uint32_t>(-8);
    }
    toggle_pair_moves(cpu);
    push_single(cpu, 1, queue);   // +12: 1/w
    cpu.fr.u[5] = R32(b);   // b.y
    b += static_cast<uint32_t>(-4);
    cpu.fr.u[3] = R32(a);   // a.y
    a += static_cast<uint32_t>(-4);
    cpu.fr.u[4] = R32(b);   // b.x
    cpu.fr.u[2] = R32(a);   // a.x
    f[5] -= f[3];
    f[4] -= f[2];
    r[2] = static_cast<uint32_t>(-16);
    f[3] = f[0] * f[5] + f[3];
    r[2] <<= 16;
    f[2] = f[0] * f[4] + f[2];
    r[2] <<= 8;   // 0xF0000000
    f[3] *= f[1];
    r[5] += kVertexBytes;
    f[2] *= f[1];
    push_single(cpu, 3, queue);   // +8: y
    push_single(cpu, 2, queue);   // +4: x
    if (!cpu.t) r[2] = queue;
    push_word(r[2], queue);   // +0: PCW
    mem_pref(queue);
    queue += kVertexBytes;
    cpu.fr.u[2] = kZeroBits;
    for (int i = 0; i < 4; ++i) push_single(cpu, 2, queue);   // empty offset colour
    mem_pref(queue);
    queue += 16;
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C040320, sdk_libshinobi_leaf_26, game::sdk::model_vc_send_lit_vertex)
VS2_GAME_FUNCTION(0x0C040360, sdk_libshinobi_leaf_14_engine, game::sdk::model_vc_keep_ring_vertex)
VS2_GAME_FUNCTION(0x0C040380, sdk_libshinobi_leaf_20_engine, game::sdk::model_vc_ring_copy_colour)
VS2_GAME_FUNCTION(0x0C0403C0, sdk_libshinobi_leaf_36_engine, game::sdk::model_vc_send_ring_vertex)
VS2_GAME_FUNCTION(0x0C040420, sdk_libshinobi_leaf_83, game::sdk::model_vc_send_near_point)
