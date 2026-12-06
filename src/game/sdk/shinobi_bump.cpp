// The bump-mapped mesh sub-drawer's stages (texture id -2 meshes; the sub-drawer 0C0406E0 calls them per block by
// its flags: unclipped strip / triangles, clipped strip / triangles). Each vertex record is 56 bytes {x, y, z,
// normal (3), tangent (3), binormal (3), u, v}; in the record order the normal goes to fr2, fr0, fr1, the tangent to
// fr10, fr8, fr9 and the binormal to fr2, fr0, fr1. A vertex is sent as a 32-byte TA vertex {PCW, x, y, 1/w, u, v,
// base colour (r8), offset colour} whose offset colour carries the PowerVR bump-map parameters for the light
// direction in fr12..fr14: K1 = the top byte of r13, K2 = max(0, light . normal) * k, K3 = sqrt(1 - K2'^2) * k
// (k = the low byte of r13) and Q = the light's azimuth in the tangent plane, from an octant (the signs of light .
// tangent and light . binormal and which is larger) and a byte table of arctangents (pointer in the routine's
// constants) indexed by 128 + 128 * smaller / larger.
//
// Register protocol (hand-written): r4 = block cursor, r5 = list write pointer (+32 per vertex), r6 = store-queue
// pointer (+64 per vertex: the two queues alternate), r3 = strip countdown, r8 = base colour, r12 = near limit (float
// bits; bit 0 is the block's flat flag), r13 = K1 and k, XMTRX = the transform (row 0 = w, row 3 = depth). The
// clipper keeps lit vertices in a ring of four 32-byte slots at 0C040800 (scratch memory over unused code), r11 =
// slot number, r7 = the 1/w given to points on the near plane, T = strip end where a stage takes it.
//
// Register-level rewrites: every register the originals change is changed the same way, the scratch float registers
// included, and FPSCR.SZ is back to 0 at exit.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sdk/shinobi_fpu.h"

namespace vs2::game::sdk {
namespace {

using namespace shinobi;

constexpr uint32_t kSignBit = 0x80000000;
constexpr uint32_t kVertexBytes = 32, kQueueStep = 64;
constexpr uint32_t kRecordBytes = 56;

// The ring of lit vertices: slot i at kRing + 32 * i {depth, x, y, 1/w, u, v, base colour, offset colour}.
constexpr uint32_t kRing = 0x0C040800;
constexpr uint32_t kRingSlotEnd = kRing + 32;   // a slot is filled from its end, downwards (literal 0C040FA0)
constexpr uint32_t kRingSlotShift = 5;

// Each routine has its own copy of the constants (128.0, the next float, the arctangent table pointer) and of the
// octant table (a halfword per octant, its bit 0 = negate the table byte), addressed with `mova`.
struct BumpTables {
    uint32_t octants, constants;
};
constexpr BumpTables kStripTables{0x0C040A70, 0x0C040A60};
constexpr BumpTables kTriangleTables{0x0C040BD0, 0x0C040BC0};
constexpr BumpTables kClipTables{0x0C040E70, 0x0C040E60};

// The stages the clippers call.
constexpr uint32_t kLightVertex = 0x0C040D80;     // model_bump_light_vertex
constexpr uint32_t kSendLitVertex = 0x0C040E80;   // model_bump_send_lit_vertex
constexpr uint32_t kKeepRingVertex = 0x0C040EC0;  // model_bump_keep_ring_vertex
constexpr uint32_t kSendRingVertex = 0x0C040EE0;  // model_bump_send_ring_vertex
constexpr uint32_t kSendNearPoint = 0x0C040F20;   // model_bump_send_near_point
constexpr uint32_t kClassify = 0x0C041100;        // model_bump_classify_triangle

float int_to_float(uint32_t bits) { return static_cast<float>(static_cast<int32_t>(bits)); }
uint32_t sign_extend_byte(uint32_t value) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(value))); }

// The start of an unclipped vertex (0C040924 / 0C040A86): the record at r4 read, the position transformed, 1/w in
// fr7, fr3 = max(0, light . normal) (the comparison's T decides), fr11 = light . tangent, r0 = K1 << 16, r4 at the
// record + 80 (prefetched).
void load_unclipped_vertex(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t& cursor = r[4];
    pop_single(cpu, 4, cursor);
    pop_single(cpu, 5, cursor);
    pop_single(cpu, 6, cursor);
    cpu.fr.u[7] = kOneBits;
    pop_single(cpu, 2, cursor);
    pop_single(cpu, 0, cursor);
    pop_single(cpu, 1, cursor);
    op_ftrv(&cpu, 1);
    cpu.fr.u[3] = kZeroBits;
    pop_single(cpu, 10, cursor);
    r[0] = r[13];
    pop_single(cpu, 8, cursor);
    r[0] >>= 16;
    pop_single(cpu, 9, cursor);
    op_fipr(&cpu, 0, 3);   // fr3 = light . normal
    pop_single(cpu, 2, cursor);
    f[15] -= f[15];
    cpu.fr.u[7] = kOneBits;
    f[7] /= f[4];
    pop_single(cpu, 0, cursor);
    r[0] <<= 16;
    cpu.fr.u[11] = kZeroBits;
    cpu.t = f[3] > f[11];
    pop_single(cpu, 1, cursor);
    cursor += 32;
    op_fipr(&cpu, 2, 3);   // fr11 = light . tangent
    mem_pref(cursor);
    if (!cpu.t) cpu.fr.u[3] = kZeroBits;
}

// The bump parameters (from `fmov fr3,fr8` on): r0 = the offset colour word. Leaves r1 = the word without Q, r2 =
// the arctangent table, FPUL = the table index as an integer, fr15 = 0 and T = the octant's negate bit.
void bump_parameters(Sh4Ctx& cpu, const BumpTables& tables) {
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    cpu.fr.u[8] = cpu.fr.u[3];
    f[8] *= f[8];
    cpu.fr.u[9] = kOneBits;
    op_fipr(&cpu, 3, 0);   // fr15 = light . binormal
    cpu.fr.u[10] = kZeroBits;
    cpu.t = f[10] > f[11];
    r[2] = r[13];
    f[9] -= f[8];
    r[2] &= 0xFF;   // k
    if (cpu.t) cpu.fr.u[11] ^= kSignBit;
    r[0] = cpu.t;
    cpu.t = f[10] > f[15];
    cpu.fpul = r[2];
    f[9] = std::sqrt(f[9]);
    if (cpu.t) cpu.fr.u[15] ^= kSignBit;
    r[1] = cpu.t;
    cpu.t = f[15] > f[11];
    cpu.fr.u[10] = cpu.fr.u[15];
    r[1] <<= 2;
    if (cpu.t) {   // the larger one divides
        cpu.fr.u[15] = cpu.fr.u[11];
        r[0] |= 2;
        cpu.fr.u[11] = cpu.fr.u[10];
    }
    r[1] |= r[0];
    f[10] = int_to_float(cpu.fpul);
    cpu.t = r[1] >> 31;
    r[1] <<= 1;
    r[0] = tables.octants;
    r[1] = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(r[1] + r[0])));
    r[0] = tables.constants;
    pop_single(cpu, 0, r[0]);   // 128.0
    f[15] /= f[11];
    cpu.t = r[1] & 1;
    r[1] >>= 1;
    pop_single(cpu, 11, r[0]);
    f[3] *= f[10];
    r[2] = R32(r[0]);   // the arctangent table
    r[0] = r[13];
    r[0] >>= 16;
    f[9] *= f[10];
    r[0] <<= 16;
    cpu.fpul = op_ftrc(f[3]);
    r[1] |= r[0];
    r[0] = cpu.fpul;
    cpu.fpul = op_ftrc(f[9]);
    r[0] <<= 16;
    r[1] += r[0];
    r[0] = cpu.fpul;
    f[11] = f[0] * f[15] + f[11];
    r[0] <<= 8;
    cpu.fpul = op_ftrc(f[11]);
    cpu.fr.u[15] = kZeroBits;
    r[1] += r[0];
    r[0] = cpu.fpul;
    r[0] &= 0xFF;
    r[0] = sign_extend_byte(R8(r[2] + r[0]));
    if (cpu.t) r[0] = 0u - r[0];
    r[0] += r[1];
}

// The end of an unclipped vertex: the 32-byte vertex written downwards from r6 (offset colour r0, base colour r8,
// u and v read from the record, y and x times 1/w), r14 = the offset colour, r3 counted down (T = strip end) and
// r0 = the PCW of a strip end. The caller writes the PCW.
void write_unclipped_vertex(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t& queue = r[6];
    push_word(r[0], queue);
    toggle_pair_moves(cpu);
    r[1] = pop_word(r[4]);   // u
    f[6] *= f[7];
    r[2] = pop_word(r[4]);   // v
    f[5] *= f[7];
    push_word(r[8], queue);
    r[14] = r[0];
    push_word(r[2], queue);
    r[0] = queue;
    push_word(r[1], queue);
    cpu.t = r[0] & 1;   // shar
    r[0] = static_cast<uint32_t>(static_cast<int32_t>(r[0]) >> 1);
    push_pair(cpu, 6, queue);
    r[3] -= 1;
    cpu.t = r[3] == 0;
    push_pair(cpu, 4, queue);
    toggle_pair_moves(cpu);
}

// One `bsr` of a clipper's case: T and r0 as the case sets them (r11 too where it sets it).
struct ClipStep {
    uint32_t stage;    // kSendRingVertex (slot r0) or kSendNearPoint (edge r0 -> r11); 0 ends the case
    int32_t slotB;     // r11, or -1 when the case leaves it
    uint32_t slotA;    // r0
    bool stripEnd;     // T
    uint32_t returnAddress;
};

}  // namespace

// 0C040920: sends an unclipped strip block (count at r4, then the records). The last vertex's PCW is its own
// store-queue address shifted right arithmetically (end of strip); a following block word that is positive with
// bit 7 set continues with another strip, anything else ends (r4 is left on that word).
void model_bump_emit_strip(Sh4Ctx& cpu) {
    require_single_moves(cpu, "model_bump_emit_strip entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    uint32_t& cursor = r[4];
    uint32_t& queue = r[6];
    r[3] = pop_word(cursor);
    queue += 32;
    for (;;) {   // 0C040924
        load_unclipped_vertex(cpu);
        bump_parameters(cpu, kStripTables);
        cursor += 32;
        mem_pref(cursor);
        cursor += static_cast<uint32_t>(-64);
        write_unclipped_vertex(cpu);
        if (!cpu.t) {
            W32(queue, queue);
            r[5] += kVertexBytes;
            mem_pref(queue);
            queue += kQueueStep;
            loop_back_edge(0x0C040924);
            continue;
        }
        W32(queue, r[0]);
        r[5] += kVertexBytes;
        r[0] = pop_word(cursor);
        mem_pref(queue);
        queue += kQueueStep;
        const bool another = static_cast<int32_t>(r[0]) > 0;
        cpu.t = (r[0] & 0x80) == 0;
        if (!another) break;
        r[3] = pop_word(cursor);
        if (!cpu.t) {
            loop_back_edge(0x0C040924);
            continue;
        }
        cursor += static_cast<uint32_t>(-4);
        break;
    }
    cursor += static_cast<uint32_t>(-4);
    queue += static_cast<uint32_t>(-32);
}

// 0C040A80: sends an unclipped block of independent triangles (count at r4, then three records per triangle); the
// third vertex of each ends the strip.
void model_bump_emit_triangles(Sh4Ctx& cpu) {
    require_single_moves(cpu, "model_bump_emit_triangles entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    uint32_t& cursor = r[4];
    uint32_t& queue = r[6];
    r[9] = pop_word(cursor);
    queue += 32;
    r[3] = 3;
    for (;;) {   // 0C040A86
        load_unclipped_vertex(cpu);
        bump_parameters(cpu, kTriangleTables);
        cursor += 32;
        mem_pref(cursor);
        cursor += static_cast<uint32_t>(-64);
        write_unclipped_vertex(cpu);
        if (!cpu.t) {
            W32(queue, queue);
            r[5] += kVertexBytes;
            mem_pref(queue);
            queue += kQueueStep;
            loop_back_edge(0x0C040A86);
            continue;
        }
        r[5] += kVertexBytes;
        W32(queue, r[0]);
        r[9] -= 1;
        cpu.t = r[9] == 0;
        mem_pref(queue);
        queue += kQueueStep;
        r[3] = 3;
        if (cpu.t) break;
        loop_back_edge(0x0C040A86);
    }
    queue += static_cast<uint32_t>(-32);
}

// 0C040D80: lights the vertex at r4 for the clipper without sending it: fr4 = its depth, fr5 = x, fr6 = y (not yet
// divided), fr7 = 1/w, fr2/fr3 = u, v, r1 = the offset colour, r2 = the depth bits and T = the vertex is behind the
// near plane (depth bits below r12's). r4 moves to the next record.
void model_bump_light_vertex(Sh4Ctx& cpu) {
    require_single_moves(cpu, "model_bump_light_vertex entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t& cursor = r[4];
    pop_single(cpu, 4, cursor);
    pop_single(cpu, 5, cursor);
    pop_single(cpu, 6, cursor);
    cpu.fr.u[7] = kOneBits;
    pop_single(cpu, 2, cursor);
    pop_single(cpu, 0, cursor);
    pop_single(cpu, 1, cursor);
    op_ftrv(&cpu, 1);
    cpu.fr.u[3] = kZeroBits;
    pop_single(cpu, 10, cursor);
    r[0] = r[13];
    pop_single(cpu, 8, cursor);
    r[0] >>= 16;
    pop_single(cpu, 9, cursor);
    op_fipr(&cpu, 0, 3);   // fr3 = light . normal
    pop_single(cpu, 2, cursor);
    f[15] -= f[15];
    pop_single(cpu, 0, cursor);
    r[0] <<= 16;
    cpu.fpul = cpu.fr.u[7];   // depth
    cpu.fr.u[7] = kOneBits;
    f[7] /= f[4];
    cpu.fr.u[11] = kZeroBits;
    cpu.t = f[3] > f[11];
    cpu.fr.u[4] = cpu.fpul;
    op_fipr(&cpu, 2, 3);   // fr11 = light . tangent
    pop_single(cpu, 1, cursor);
    if (!cpu.t) cpu.fr.u[3] = kZeroBits;
    bump_parameters(cpu, kClipTables);
    cursor += 32;
    mem_pref(cursor);
    cursor += 32;
    mem_pref(cursor);
    cursor += static_cast<uint32_t>(-64);
    cpu.fpul = cpu.fr.u[4];
    r[2] = cpu.fpul;
    r[1] = r[0];
    pop_single(cpu, 2, cursor);   // u
    pop_single(cpu, 3, cursor);   // v
    cpu.t = r[12] > r[2];
}

// 0C040E80: sends the vertex just lit (x and y times 1/w); the countdown r3 ends the strip at zero (T).
void model_bump_send_lit_vertex(Sh4Ctx& cpu) {
    require_single_moves(cpu, "model_bump_send_lit_vertex entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t& queue = r[6];
    toggle_pair_moves(cpu);
    queue += 32;
    push_word(r[1], queue);   // offset colour
    f[6] *= f[7];
    f[5] *= f[7];
    push_word(r[8], queue);   // base colour
    r[0] = queue;
    push_pair(cpu, 2, queue);   // u, v
    cpu.t = r[0] & 1;
    r[0] = static_cast<uint32_t>(static_cast<int32_t>(r[0]) >> 1);
    push_pair(cpu, 6, queue);   // y, 1/w
    r[3] -= 1;
    cpu.t = r[3] == 0;
    push_pair(cpu, 4, queue);   // depth (overwritten by the PCW), x
    if (!cpu.t) r[0] = queue;
    W32(queue, r[0]);
    toggle_pair_moves(cpu);
    r[5] += kVertexBytes;
    mem_pref(queue);
    queue += 32;
}

// 0C040EC0: keeps the vertex just lit in ring slot r11 & 3. r10 is left at the slot.
void model_bump_keep_ring_vertex(Sh4Ctx& cpu) {
    require_single_moves(cpu, "model_bump_keep_ring_vertex entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    r[0] = r[11];
    r[10] = kRingSlotShift;
    r[0] &= 3;
    r[0] <<= kRingSlotShift;
    r[10] = kRingSlotEnd;
    toggle_pair_moves(cpu);
    r[10] += r[0];
    push_word(r[1], r[10]);
    push_word(r[8], r[10]);
    push_pair(cpu, 2, r[10]);
    push_pair(cpu, 6, r[10]);
    push_pair(cpu, 4, r[10]);
    toggle_pair_moves(cpu);
}

// 0C040EE0: sends ring slot r0 & 3 with x and y times its 1/w. T (from the caller) ends the strip: the PCW is then
// 0xF0000000.
void model_bump_send_ring_vertex(Sh4Ctx& cpu) {
    require_single_moves(cpu, "model_bump_send_ring_vertex entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t& queue = r[6];
    r[1] = kRingSlotShift;
    r[10] = kRing;
    r[0] &= 3;
    toggle_pair_moves(cpu);
    r[0] <<= kRingSlotShift;
    r[10] += r[0];
    r[2] = static_cast<uint32_t>(-16);
    pop_pair(cpu, 0, r[10]);   // depth, x
    r[2] <<= 16;
    pop_pair(cpu, 2, r[10]);   // y, 1/w
    queue += 32;
    pop_pair(cpu, 4, r[10]);   // u, v
    f[2] *= f[3];
    pop_pair(cpu, 6, r[10]);   // base and offset colour
    f[1] *= f[3];
    r[2] <<= 8;   // 0xF0000000
    push_pair(cpu, 6, queue);
    r[5] += kVertexBytes;
    push_pair(cpu, 4, queue);
    push_pair(cpu, 2, queue);
    push_pair(cpu, 0, queue);
    if (!cpu.t) r[2] = queue;
    W32(queue, r[2]);
    toggle_pair_moves(cpu);
    mem_pref(queue);
    queue += 32;
}

// 0C040F20: sends the point where the edge from ring slot r0 & 3 (a) to ring slot r11 & 3 (b) meets the near plane
// (r12): t = (near - a.depth) / (b.depth - a.depth); x, y, u and v are a + t * (b - a), x and y then times the near
// plane's 1/w (r7); the colours are b's. T (from the caller) ends the strip.
void model_bump_send_near_point(Sh4Ctx& cpu) {
    require_single_moves(cpu, "model_bump_send_near_point entered with FPSCR.SZ=1");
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
    b += 24;
    toggle_pair_moves(cpu);
    queue += 32;
    f[1] -= f[2];
    load_pair(cpu, 4, b);   // b's colours
    b += static_cast<uint32_t>(-8);
    cpu.fpul = r[7];
    a += 16;
    f[0] /= f[1];   // t
    push_pair(cpu, 4, queue);   // +24
    load_pair(cpu, 4, b);   // b.u, b.v
    b += static_cast<uint32_t>(-8);
    load_pair(cpu, 2, a);   // a.u, a.v
    a += static_cast<uint32_t>(-8);
    cpu.fr.u[1] = cpu.fpul;   // the near plane's 1/w
    f[4] -= f[2];
    f[5] -= f[3];
    f[2] = f[0] * f[4] + f[2];
    f[3] = f[0] * f[5] + f[3];
    push_pair(cpu, 2, queue);   // +16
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
    queue += 32;
}

// 0C041100: transforms the triangle's three vertices at r4 (r4 is kept) and shifts one bit per vertex into r9,
// first vertex first: set when the vertex is behind the near plane. Leaves the second vertex in fv0, the third in
// fv1, r0/FPUL = the third's depth bits.
void model_bump_classify_triangle(Sh4Ctx& cpu) {
    require_single_moves(cpu, "model_bump_classify_triangle entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    uint32_t& cursor = r[4];
    const auto shift_in_side = [&cpu, r] {   // cmp/hi r0,r12 then rotcl r9
        cpu.t = r[12] > r[0];
        const uint32_t carry = r[9] >> 31;
        r[9] = r[9] << 1 | cpu.t;
        cpu.t = carry;
    };
    const auto prefetch = [&cursor] {
        cursor += 48;
        mem_pref(cursor);
        cursor += 32;
        mem_pref(cursor);
        cursor += static_cast<uint32_t>(-32);
    };
    pop_single(cpu, 4, cursor);
    pop_single(cpu, 5, cursor);
    cpu.fr.u[6] = R32(cursor);
    cpu.fr.u[7] = kOneBits;
    prefetch();
    op_ftrv(&cpu, 1);
    pop_single(cpu, 0, cursor);
    pop_single(cpu, 1, cursor);
    cpu.fr.u[2] = R32(cursor);
    cpu.fr.u[3] = kOneBits;
    prefetch();
    op_ftrv(&cpu, 0);
    cpu.fpul = cpu.fr.u[7];   // first vertex's depth
    r[0] = cpu.fpul;
    pop_single(cpu, 4, cursor);
    pop_single(cpu, 5, cursor);
    cpu.fr.u[6] = R32(cursor);
    cpu.fr.u[7] = kOneBits;
    cursor += static_cast<uint32_t>(-120);
    op_ftrv(&cpu, 1);
    shift_in_side();   // the original compares before the transform, which does not touch r0, r12 or T
    cpu.fpul = cpu.fr.u[3];   // second vertex's depth
    r[0] = cpu.fpul;
    shift_in_side();
    cpu.fpul = cpu.fr.u[7];   // third vertex's depth
    r[0] = cpu.fpul;
    shift_in_side();
}

// 0C040BE0: sends a strip block that crosses the near plane (count at r4), and any strips chained to it. Vertices
// in front are sent as they come; at every change of side the current vertex and the two before it are lit again
// into the ring (slots by vertex number r11) and, by the sides of those three (r9: bit 0 = newest), the strip is
// continued with ring vertices and the points where the edges meet the near plane. Sets bit 0 of r12 at the end.
// r10 and r11 are saved on the stack and restored.
void model_bump_clip_strip(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    uint32_t& cursor = r[4];
    uint32_t& slot = r[11];
    const auto rotate_side_in = [&cpu, r] {   // rotcl r9
        const uint32_t carry = r[9] >> 31;
        r[9] = r[9] << 1 | cpu.t;
        cpu.t = carry;
    };
    const auto light = [](uint32_t returnAddress) { jump_to_subroutine(kLightVertex, returnAddress); };
    const auto send_lit = [](uint32_t returnAddress) { jump_to_subroutine(kSendLitVertex, returnAddress); };
    const auto keep = [](uint32_t returnAddress) { jump_to_subroutine(kKeepRingVertex, returnAddress); };
    const auto send_ring = [](uint32_t returnAddress) { jump_to_subroutine(kSendRingVertex, returnAddress); };
    const auto send_near = [](uint32_t returnAddress) { jump_to_subroutine(kSendNearPoint, returnAddress); };

    push_word(r[10], r[15]);
    push_word(r[11], r[15]);
    push_word(cpu.pr, r[15]);
    r[3] = pop_word(cursor);

    // The original's labels.
    enum class At { BlockStart, FrontLoop, BehindLoop, BlockEnd, FirstBehindAfterOne, FirstFrontAfterOne, SideChange,
                    NextVertex, Dispatch, CaseNearRingNear, CaseRingNearRing, CaseNearEnd, CaseNearRingRing,
                    CaseNearOnly, CaseNearNearRing };
    // The end of most cases: T (the strip countdown reached zero, or the strip end a stage left) closes the block.
    const auto after_case = [&cpu] {
        if (!cpu.t) {
            loop_back_edge(0x0C040C9C);
            return At::NextVertex;
        }
        loop_back_edge(0x0C040C2C);
        return At::BlockEnd;
    };
    At at = At::BlockStart;
    for (;;) {
        switch (at) {
        case At::BlockStart: {   // 0C040BE8
            slot = 0;
            r[9] = 0;
            light(0x0C040BEE);
            bool behind = cpu.t;
            rotate_side_in();
            if (behind) {   // 0C040C14: the first vertex is behind
                r[3] -= 1;
                cpu.t = r[3] == 0;
                slot += 1;
                r[3] -= 1;
                cpu.t = r[3] == 0;
                light(0x0C040C1C);
                behind = cpu.t;
                rotate_side_in();
                at = behind ? At::BehindLoop : At::FirstFrontAfterOne;
                break;
            }
            slot += 1;
            send_lit(0x0C040BF6);
            light(0x0C040BFA);
            behind = cpu.t;
            rotate_side_in();
            if (behind) {
                at = At::FirstBehindAfterOne;
                break;
            }
            slot += 1;
            send_lit(0x0C040C02);
            at = At::FrontLoop;
            break;
        }
        case At::FrontLoop: {   // 0C040C02
            light(0x0C040C06);
            const bool behind = cpu.t;
            rotate_side_in();
            if (behind) {
                at = At::SideChange;
                break;
            }
            slot += 1;
            send_lit(0x0C040C0E);
            if (!cpu.t) {
                loop_back_edge(0x0C040C02);
                break;
            }
            at = At::BlockEnd;
            break;
        }
        case At::BehindLoop: {   // 0C040C20
            slot += 1;
            light(0x0C040C24);
            const bool behind = cpu.t;
            rotate_side_in();
            if (!behind) {
                at = At::SideChange;
                break;
            }
            r[3] -= 1;
            cpu.t = r[3] == 0;
            if (!cpu.t) {
                loop_back_edge(0x0C040C20);
                break;
            }
            at = At::BlockEnd;
            break;
        }
        case At::BlockEnd: {   // 0C040C2C
            r[0] = pop_word(cursor);
            const bool another = static_cast<int32_t>(r[0]) > 0;
            cpu.t = (r[0] & 0x80) == 0;
            if (another) {
                r[3] = pop_word(cursor);
                if (!cpu.t) {
                    loop_back_edge(0x0C040BE8);
                    at = At::BlockStart;
                    break;
                }
                cursor += static_cast<uint32_t>(-4);
            }
            cpu.pr = pop_word(r[15]);
            r[11] = pop_word(r[15]);
            r[0] = 1;
            r[10] = pop_word(r[15]);
            cursor += static_cast<uint32_t>(-4);
            r[12] |= r[0];
            return;
        }
        case At::FirstBehindAfterOne:   // 0C040C48: the second vertex is behind, the first was sent
            r[3] -= 1;
            cpu.t = r[3] == 0;
            keep(0x0C040C4C);
            cursor += static_cast<uint32_t>(-2 * static_cast<int32_t>(kRecordBytes));
            light(0x0C040C50);
            slot = 0;
            keep(0x0C040C54);
            slot = 1;
            cpu.t = false;
            r[0] = 0;
            send_near(0x0C040C5C);
            cursor += kRecordBytes;
            at = At::NextVertex;
            break;
        case At::FirstFrontAfterOne:   // 0C040C60: the first vertex is behind, the second in front
            slot = 1;
            keep(0x0C040C64);
            cursor += static_cast<uint32_t>(-2 * static_cast<int32_t>(kRecordBytes));
            light(0x0C040C68);
            slot = 0;
            keep(0x0C040C6C);
            slot = 1;
            cpu.t = false;
            r[0] = 0;
            send_near(0x0C040C74);
            cpu.t = false;
            r[0] = 1;
            send_ring(0x0C040C7A);
            cursor += kRecordBytes;
            at = At::NextVertex;
            break;
        case At::SideChange:   // 0C040C7E: the current vertex and the two before it into the ring
            keep(0x0C040C82);
            cursor += static_cast<uint32_t>(-static_cast<int32_t>(kRecordBytes));
            cursor += static_cast<uint32_t>(-2 * static_cast<int32_t>(kRecordBytes));
            light(0x0C040C88);
            slot += static_cast<uint32_t>(-2);
            keep(0x0C040C8C);
            light(0x0C040C90);
            slot += 1;
            keep(0x0C040C94);
            cursor += kRecordBytes;
            slot += 1;
            r[0] = r[9];
            at = At::Dispatch;
            break;
        case At::NextVertex:   // 0C040C9C
            slot += 1;
            light(0x0C040CA0);
            rotate_side_in();
            keep(0x0C040CA4);
            r[0] = r[9];
            at = At::Dispatch;
            break;
        case At::Dispatch: {   // 0C040CA6: braf through the table at 0C040CAE by the last three sides
            r[0] &= 7;
            r[0] <<= 2;
            static constexpr At kTable[8] = {At::CaseNearRingNear, At::CaseNearRingNear, At::CaseRingNearRing,
                                             At::CaseNearEnd,      At::CaseNearRingRing, At::CaseNearOnly,
                                             At::CaseNearNearRing, At::CaseNearRingNear};
            at = kTable[r[0] >> 2];
            break;
        }
        case At::CaseNearRingNear:   // 0C040CCE (sides 0, 1, 7)
            r[0] = slot;
            cpu.t = false;
            r[0] += static_cast<uint32_t>(-2);
            send_near(0x0C040CD6);
            r[0] = slot;
            cpu.t = false;
            r[0] += static_cast<uint32_t>(-1);
            send_ring(0x0C040CDE);
            r[0] = slot;
            r[3] -= 1;
            cpu.t = r[3] == 0;
            r[0] += static_cast<uint32_t>(-1);
            send_near(0x0C040CE6);
            at = after_case();
            break;
        case At::CaseRingNearRing:   // 0C040CEC (sides 2)
            cpu.t = false;
            r[0] = slot;
            send_ring(0x0C040CF2);
            r[0] = slot;
            cpu.t = false;
            r[0] += static_cast<uint32_t>(-1);
            send_near(0x0C040CFA);
            r[3] -= 1;
            cpu.t = r[3] == 0;
            r[0] = slot;
            send_ring(0x0C040D00);
            at = after_case();
            break;
        case At::CaseNearEnd:   // 0C040D06 (sides 3): back to the vertices behind
            r[0] = slot;
            cpu.t = true;
            r[0] += static_cast<uint32_t>(-2);
            send_near(0x0C040D0E);
            r[3] -= 1;
            cpu.t = r[3] == 0;
            if (cpu.t) {
                loop_back_edge(0x0C040C2C);
                at = At::BlockEnd;
                break;
            }
            loop_back_edge(0x0C040C20);
            at = At::BehindLoop;
            break;
        case At::CaseNearRingRing:   // 0C040D16 (sides 4): back to the vertices in front
            r[0] = slot;
            cpu.t = false;
            r[0] += static_cast<uint32_t>(-2);
            send_near(0x0C040D1E);
            r[0] = slot;
            cpu.t = false;
            r[0] += static_cast<uint32_t>(-1);
            send_ring(0x0C040D26);
            r[3] -= 1;
            cpu.t = r[3] == 0;
            r[0] = slot;
            send_ring(0x0C040D2C);
            if (!cpu.t) {
                slot += 1;
                loop_back_edge(0x0C040C02);
                at = At::FrontLoop;
                break;
            }
            loop_back_edge(0x0C040C2C);
            at = At::BlockEnd;
            break;
        case At::CaseNearOnly:   // 0C040D36 (sides 5)
            r[0] = slot;
            r[3] -= 1;
            cpu.t = r[3] == 0;
            r[0] += static_cast<uint32_t>(-1);
            send_near(0x0C040D3E);
            at = after_case();
            break;
        case At::CaseNearNearRing:   // 0C040D44 (sides 6)
            r[0] = slot;
            cpu.t = (r[0] & 1) == 0;
            if (!cpu.t) {
                r[0] = slot;
                cpu.t = false;
                r[0] += static_cast<uint32_t>(-1);
                send_near(0x0C040D52);
            }
            r[0] = slot;
            cpu.t = false;
            r[0] += static_cast<uint32_t>(-2);
            send_near(0x0C040D5A);
            r[0] = slot;
            cpu.t = false;
            r[0] += static_cast<uint32_t>(-1);
            send_near(0x0C040D62);
            r[3] -= 1;
            cpu.t = r[3] == 0;
            r[0] = slot;
            send_ring(0x0C040D68);
            at = after_case();
            break;
        }
    }
}

// 0C040FC0: sends a block of independent triangles that crosses the near plane (count at r4). Per triangle the
// classifier gives a 3-bit code (bit 2 = first vertex behind): 0 sends the three vertices lit, 7 skips the three
// records, anything else lights the three into ring slots 0..2 and sends a strip made of the vertices in front and
// the points where the edges meet the near plane. The cases are reached with `braf` through a table of branches
// (0C040FF4 + 4 * code) that the generated code cannot follow. Sets bit 0 of r12 at the end; r10 and r11 are saved
// on the stack and restored.
void model_bump_clip_triangles(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    uint32_t& cursor = r[4];
    push_word(r[10], r[15]);
    push_word(r[11], r[15]);
    push_word(cpu.pr, r[15]);
    r[3] = pop_word(cursor);   // triangle count

    constexpr uint32_t R = kSendRingVertex, N = kSendNearPoint;
    static constexpr ClipStep kCases[6][4] = {
        // 1: the third vertex behind (0C041048)
        {{R, -1, 0, false, 0x0C04104E}, {R, -1, 1, false, 0x0C041054}, {N, 2, 0, false, 0x0C04105C},
         {N, -1, 1, true, 0x0C041062}},
        // 2: the second behind (0C041066)
        {{R, -1, 0, false, 0x0C04106C}, {N, 1, 0, false, 0x0C041074}, {R, 2, 2, false, 0x0C04107C},
         {N, -1, 1, true, 0x0C041082}},
        // 3: the second and third behind (0C041086)
        {{R, -1, 0, false, 0x0C04108C}, {N, 1, 0, false, 0x0C041094}, {N, 2, 0, true, 0x0C04109C}, {0, 0, 0, false, 0}},
        // 4: the first behind (0C0410A0)
        {{N, 1, 0, false, 0x0C0410A8}, {R, -1, 1, false, 0x0C0410AE}, {N, 2, 0, false, 0x0C0410B6},
         {R, -1, 2, true, 0x0C0410BC}},
        // 5: the first and third behind (0C0410C0)
        {{N, 1, 0, false, 0x0C0410C8}, {R, -1, 1, false, 0x0C0410CE}, {N, 2, 1, true, 0x0C0410D6}, {0, 0, 0, false, 0}},
        // 6: the first and second behind (0C0410DA)
        {{N, 2, 0, false, 0x0C0410E2}, {N, -1, 1, false, 0x0C0410E8}, {R, -1, 2, true, 0x0C0410EE}, {0, 0, 0, false, 0}},
    };

    for (;;) {   // 0C040FC8: one triangle
        r[9] = 0;
        jump_to_subroutine(kClassify, 0x0C040FCC);
        r[0] = r[9];
        if (r[0] == 0) {   // 0C041024: all in front
            cpu.t = true;
            r[9] = r[3];
            r[3] = 3;
            jump_to_subroutine(kLightVertex, 0x0C04102A);
            jump_to_subroutine(kSendLitVertex, 0x0C04102E);
            jump_to_subroutine(kLightVertex, 0x0C041032);
            jump_to_subroutine(kSendLitVertex, 0x0C041036);
            jump_to_subroutine(kLightVertex, 0x0C04103A);
            jump_to_subroutine(kSendLitVertex, 0x0C04103E);
            r[3] = r[9];
        } else if (r[0] == 7) {   // 0C041042: all behind
            cpu.t = true;
            cursor += kRecordBytes;
            cursor += 2 * kRecordBytes;
        } else {
            cpu.t = false;   // cmp/eq #7
            r[11] = 0;
            jump_to_subroutine(kLightVertex, 0x0C040FDA);
            jump_to_subroutine(kKeepRingVertex, 0x0C040FDE);
            r[11] = 1;
            jump_to_subroutine(kLightVertex, 0x0C040FE2);
            jump_to_subroutine(kKeepRingVertex, 0x0C040FE6);
            r[11] = 2;
            jump_to_subroutine(kLightVertex, 0x0C040FEA);
            jump_to_subroutine(kKeepRingVertex, 0x0C040FEE);
            r[9] <<= 2;
            // braf r9: the code is still 1..6 here (the stages called since do not touch r9).
            const uint32_t code = r[9] >> 2;
            if (code < 1 || code > 6) sh4_fatal("model_bump_clip_triangles: side code out of the table", 0x0C040FF0);
            for (const ClipStep& step : kCases[code - 1]) {
                if (step.stage == 0) break;
                cpu.t = step.stripEnd;
                if (step.slotB >= 0) r[11] = static_cast<uint32_t>(step.slotB);
                r[0] = step.slotA;
                jump_to_subroutine(step.stage, step.returnAddress);
            }
        }
        loop_back_edge(0x0C041014);
        r[3] -= 1;
        cpu.t = r[3] == 0;
        if (cpu.t) break;
        loop_back_edge(0x0C040FC8);
    }
    r[0] = 1;
    cpu.pr = pop_word(r[15]);
    r[12] |= r[0];
    r[11] = pop_word(r[15]);
    r[10] = pop_word(r[15]);
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C040920, sdk_libshinobi_leaf_125, game::sdk::model_bump_emit_strip)
VS2_GAME_FUNCTION(0x0C040A80, sdk_libshinobi_leaf_122, game::sdk::model_bump_emit_triangles)
VS2_GAME_FUNCTION(0x0C040BE0, sdk_libshinobi_body_134, game::sdk::model_bump_clip_strip)
VS2_GAME_FUNCTION(0x0C040D80, sdk_libshinobi_leaf_99, game::sdk::model_bump_light_vertex)
VS2_GAME_FUNCTION(0x0C040E80, sdk_libshinobi_leaf_19, game::sdk::model_bump_send_lit_vertex)
VS2_GAME_FUNCTION(0x0C040EC0, sdk_libshinobi_leaf_13, game::sdk::model_bump_keep_ring_vertex)
VS2_GAME_FUNCTION(0x0C040EE0, sdk_libshinobi_leaf_27, game::sdk::model_bump_send_ring_vertex)
VS2_GAME_FUNCTION(0x0C040F20, sdk_libshinobi_leaf_60, game::sdk::model_bump_send_near_point)
VS2_GAME_FUNCTION(0x0C040FC0, sdk_libshinobi_body_35, game::sdk::model_bump_clip_triangles)
VS2_GAME_FUNCTION(0x0C041100, sdk_libshinobi_leaf_38, game::sdk::model_bump_classify_triangle)
