// The packed-colour mesh drawers that can replace the vertex-colour sub-drawer (texture id -3, model_sub_drawers.cpp):
// when the hook word 0C18A928 is non-zero, 0C03FB80 pushes fr15..fr12 and jumps there. Two hooks exist, twins of
// each other: 0C0399CA (one packed ARGB colour per vertex, the offset colour forced to 0) and 0C03A5AA (packed
// colour and packed offset colour). The only code that stores them in the hook is an unreferenced setter at
// 0C02B880 (hook = 0, 0C0399CA or 0C03A5AA for r4 = 0, 1, 2), so in this game the hook stays 0 and none of this runs.
//
// Each hook has the same stages as the vertex-colour sub-drawer, emitting 32-byte TA vertices {PCW, x/w, y/w, 1/w,
// u, v, colour, offset colour} (packed colour, colour type 0):
//   - unclipped strip (0C039BC0 / 0C03A7A0) and unclipped independent triangles (0C039CE0 / 0C03A8C0);
//   - near-plane clipped strip (0C039DE0 / 0C03A9C0) and clipped triangles (0C03A3A0 / 0C03B000, with the
//     classifier 0C03A500 / 0C03B160);
//   - the clippers' vertex helpers: load and transform a vertex (0C03A160 / 0C03AD40, T = behind the near plane),
//     send it (0C03A1A0 / 0C03AD80), keep it in ring slot r11 (0C03A1E0 / 0C03ADC0), copy a slot's colours to the
//     two previous slots for flat shading (0C03A200 / 0C03ADE0), send a ring slot (0C03A240 / 0C03AE20) and send the
//     point where the edge between two slots meets the near plane, colours interpolated per byte (0C03A280 /
//     0C03AE60).
// The vertex ring is four 32-byte slots {depth, x, y, 1/w, u, v, colour, offset colour} in scratch memory that
// overlays dead code: 0C039AA0 and 0C03A680 (the words recomp's scan took for functions there are these bases).
//
// The two families are the same instructions except that the first one clears fr3 (the offset colour) after every
// vertex load and interpolates only the first colour; HookStages carries that difference and the ring base.
//
// Register protocol (the drawer's, see model_sub_drawers.cpp): r4 = block cursor, r5 = list write pointer, r6 =
// store-queue pointer, r3 = strip countdown, r12 = near limit (float bits; bit 0 = flat shading for clipped blocks),
// r7 = the 1/w given to points on the near plane, r9 = behind bits, r11 = ring slot, XMTRX = the transform (rows:
// w, screen x, screen y, depth). A vertex record is 32 bytes {x, y, z, -, colour, offset colour, u, v} with bit 0
// of the first word set, or 8 bytes {word with bit 0 clear, offset} sharing the record at record + 8 + offset.
//
// Register-level rewrites (debt: private register protocol of hand-written code): every register the originals
// change is changed the same way, scratch float registers, FPUL and T included, and FPSCR.SZ is back to 0 at exit.
// The stages call each other natively (the originals use bsr; the callees are leaves that never look at pr, and the
// callers that bsr saved pr on entry and restore it on exit).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sdk/shinobi_fpu.h"

namespace vs2::game::gfx {
namespace {

using namespace sdk::shinobi;

struct HookStages {
    uint32_t ring;           // four 32-byte vertex slots
    bool dropOffsetColour;   // fldi0 fr3 after every vertex load; only the first colour is interpolated
};
constexpr HookStages kColourStages{0x0C039AA0, true};          // hook 0C0399CA
constexpr HookStages kColourOffsetStages{0x0C03A680, false};   // hook 0C03A5AA

constexpr uint32_t kRingSlotShift = 5;
constexpr uint32_t kRecordBytes = 32, kSharedRecordBytes = 8;
constexpr uint32_t kTriangleVertices = 3;

// --- Small pieces ------------------------------------------------------------------------------------------------

// rotcl r9
void rotate_behind_bits(Sh4Ctx& cpu) {
    uint32_t& bits = cpu.r[9];
    const uint32_t carry = bits >> 31;
    bits = bits << 1 | cpu.t;
    cpu.t = carry;
}

// The record at r4 (first word read into r0): r14 = its data, r4 past it.
void open_record(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[0] = R32(r[4]);
    r[14] = r[4];
    cpu.t = (r[0] & 1) == 0;
    r[4] += kRecordBytes;
    if (cpu.t) {   // shared record
        r[14] = R32(r[14] + 4);
        r[4] += static_cast<uint32_t>(-24);
        r[14] += r[4];
    }
}

// After `r0 = @r4+; r14 = @r4+` (the next record's first two words): r14 = where the record's data continues (a
// shared record: r4 + its offset; a whole record: its start, to be read again from x), r4 past the record.
void locate_record(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    cpu.t = (r[0] & 1) == 0;
    r[14] += r[4];
    if (!cpu.t) {   // whole record: back to its start
        r[14] = r[4];
        r[4] += 24;
        r[14] += static_cast<uint32_t>(-8);
    }
}

// Steps r4 over one record forwards / backwards.
void skip_record_forward(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[0] = R32(r[4]);
    cpu.t = (r[0] & 1) == 0;
    r[4] += kSharedRecordBytes;
    if (!cpu.t) r[4] += kRecordBytes - kSharedRecordBytes;
}
void skip_record_back(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[4] -= kSharedRecordBytes;
    r[0] = R32(r[4] + 4);
    cpu.t = (r[0] & 1) == 0;
    if (!cpu.t) r[4] -= kRecordBytes - kSharedRecordBytes;
}

float int_to_float(uint32_t bits) { return static_cast<float>(static_cast<int32_t>(bits)); }
uint32_t low_byte(uint32_t value) { return value & 0xFF; }

// Interpolates the packed ARGB colours fr[a] (start) and fr[b] (end) per byte by the factor fr0: r8 = the result.
// The original's instruction order is kept (FPUL, r0, r1 and fr8..fr11 end as it leaves them).
void interpolate_packed_colour(Sh4Ctx& cpu, int b, int a) {
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    const uint32_t* const u = cpu.fr.u;
    uint32_t& fpul = cpu.fpul;
    fpul = u[b];
    r[0] = fpul;
    r[0] >>= 16;
    r[1] = r[0];
    r[0] >>= 8;
    r[0] = low_byte(r[0]);
    fpul = r[0];
    f[8] = int_to_float(fpul);   // end alpha
    fpul = u[a];
    r[1] = low_byte(r[1]);
    r[0] = fpul;
    r[0] >>= 16;
    fpul = r[1];
    r[1] = r[0];
    r[0] >>= 8;
    f[10] = int_to_float(fpul);   // end red
    r[0] = low_byte(r[0]);
    fpul = r[0];
    f[9] = int_to_float(fpul);   // start alpha
    f[8] -= f[9];
    f[9] = f[0] * f[8] + f[9];
    r[1] = low_byte(r[1]);
    fpul = op_ftrc(f[9]);
    r[8] = fpul;
    r[8] <<= 8;
    fpul = r[1];
    f[11] = int_to_float(fpul);   // start red
    fpul = u[b];
    f[10] -= f[11];
    r[0] = fpul;
    f[11] = f[0] * f[10] + f[11];
    r[0] >>= 8;
    fpul = op_ftrc(f[11]);
    r[0] = low_byte(r[0]);
    r[1] = fpul;
    r[8] |= r[1];
    fpul = r[0];
    f[8] = int_to_float(fpul);   // end green
    fpul = u[a];
    r[8] <<= 8;
    r[0] = fpul;
    r[0] >>= 8;
    fpul = u[b];
    r[0] = low_byte(r[0]);
    r[1] = fpul;
    r[1] = low_byte(r[1]);
    fpul = r[0];
    f[9] = int_to_float(fpul);   // start green
    fpul = r[1];
    f[10] = int_to_float(fpul);   // end blue
    f[8] -= f[9];
    fpul = u[a];
    f[9] = f[0] * f[8] + f[9];
    r[1] = fpul;
    fpul = op_ftrc(f[9]);
    r[1] = low_byte(r[1]);
    r[0] = fpul;
    r[8] |= r[0];
    fpul = r[1];
    f[11] = int_to_float(fpul);   // start blue
    f[10] -= f[11];
    r[8] <<= 8;
    f[11] = f[0] * f[10] + f[11];
    fpul = op_ftrc(f[11]);
    r[1] = fpul;
    r[8] |= r[1];
}

// --- Unclipped blocks (0C039BC0 / 0C039CE0 and twins) ------------------------------------------------------------
// Two vertices are in flight: A in fr4..fr7 (fv1), B in fr8..fr11 (fv2). Pair moves (SZ = 1) throughout.

// A's division and its colours (9BE2..9BF0): returns T of the countdown (A ends the strip); r0/r14 = the next
// record's first words.
bool divide_a(Sh4Ctx& cpu, const HookStages& stages) {
    uint32_t* const r = cpu.r;
    if (stages.dropOffsetColour) cpu.fr.u[3] = kZeroBits;
    cpu.fr.u[7] = kOneBits;
    cpu.fr.f[7] /= cpu.fr.f[4];
    push_pair(cpu, 2, r[6]);   // +24: colours
    r[3] -= 1;
    cpu.t = r[3] == 0;
    r[0] = pop_word(r[4]);
    const bool last = cpu.t;
    r[14] = pop_word(r[4]);
    return last;
}

// Sends A and loads + transforms B (9C00..9C1C).
void send_a_load_b(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    r[4] += 32;
    pop_pair(cpu, 8, r[14]);
    mem_pref(r[4]);
    pop_pair(cpu, 10, r[14]);
    cpu.fr.u[11] = kOneBits;
    f[6] *= f[7];
    pop_pair(cpu, 2, r[14]);
    f[5] *= f[7];
    push_pair(cpu, 0, r[6]);   // +16: u, v
    op_ftrv(&cpu, 2);
    push_pair(cpu, 6, r[6]);   // +8: y, 1/w
    r[4] += static_cast<uint32_t>(-32);
    push_pair(cpu, 4, r[6]);   // +0: w, x
    W32(r[6], r[2]);           // PCW
    load_pair(cpu, 0, r[14]);
}

// B's division and colours (9C1E..9C32): returns T of the countdown.
bool divide_b(Sh4Ctx& cpu, const HookStages& stages) {
    uint32_t* const r = cpu.r;
    r[3] -= 1;
    cpu.t = r[3] == 0;
    mem_pref(r[6]);
    r[6] += 64;
    if (stages.dropOffsetColour) cpu.fr.u[3] = kZeroBits;
    push_pair(cpu, 2, r[6]);
    r[2] = r[6];
    cpu.fr.u[11] = kOneBits;
    cpu.fr.f[11] /= cpu.fr.f[8];
    r[0] = pop_word(r[4]);
    const bool last = cpu.t;
    r[14] = pop_word(r[4]);
    return last;
}

// Sends B and loads + transforms the next A (9C40..9C64).
void send_b_load_a(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    r[4] += 32;
    pop_pair(cpu, 4, r[14]);
    mem_pref(r[4]);
    pop_pair(cpu, 6, r[14]);
    cpu.fr.u[7] = kOneBits;
    f[10] *= f[11];
    pop_pair(cpu, 2, r[14]);
    f[9] *= f[11];
    push_pair(cpu, 0, r[6]);
    op_ftrv(&cpu, 1);
    push_pair(cpu, 10, r[6]);
    r[4] += static_cast<uint32_t>(-32);
    push_pair(cpu, 8, r[6]);
    r[5] += 64;
    W32(r[6], r[2]);
    load_pair(cpu, 0, r[14]);
    mem_pref(r[6]);
    r[6] += 64;
}

// The last vertex: B moved into A's registers first when B is the last one (9C88).
void move_b_to_a(Sh4Ctx& cpu) {
    cpu.r[5] += 32;
    move_pair(cpu, 8, 4);
    move_pair(cpu, 10, 6);
}

// Sends A as the end of the strip and leaves pair moves (9CB0..9CC8 / 9DC0..9DD6).
void send_last(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    f[6] *= f[7];
    r[2] = static_cast<uint32_t>(-1);
    f[5] *= f[7];
    push_pair(cpu, 0, r[6]);
    r[4] += static_cast<uint32_t>(-8);
    push_pair(cpu, 6, r[6]);
    r[5] += 32;
    push_pair(cpu, 4, r[6]);
    W32(r[6], r[2]);
    toggle_pair_moves(cpu);
    mem_pref(r[6]);
    r[6] += 32;
}

// After the last vertex of a strip (9C68 / 9C90): a positive next word with bit 0x80 continues the block with a
// new strip of r14 vertices (r2 = -1 ends the previous one). Returns whether it continues.
bool strip_continues(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    cpu.t = static_cast<int32_t>(r[0]) > 0;
    r[3] = r[14];
    if (!cpu.t) return false;
    cpu.t = (r[0] & 0x80) == 0;
    if (cpu.t) return false;
    r[0] = pop_word(r[4]);
    r[2] = static_cast<uint32_t>(-1);
    r[14] = pop_word(r[4]);
    locate_record(cpu);
    return true;
}

// After the last vertex of a triangle (9D88 / 9DA8): the next triangle, if any, starts at the next record.
bool triangle_follows(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[9] -= 1;
    cpu.t = r[9] == 0;
    r[2] = static_cast<uint32_t>(-1);
    if (cpu.t) return false;
    cpu.t = (r[0] & 1) == 0;
    r[3] = kTriangleVertices;
    r[14] += r[4];
    if (!cpu.t) {
        r[14] = r[4];
        r[4] += 24;
        r[14] += static_cast<uint32_t>(-8);
    }
    return true;
}

// 0C039BC0 (strips: count at r4, then the records; continuation strips while the next word is positive with bit
// 0x80) and 0C039CE0 (independent triangles: count at r4, three records each).
void emit_block(Sh4Ctx& cpu, const HookStages& stages, bool triangles) {
    require_single_moves(cpu, "hook drawer block stage entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    if (triangles) {
        r[9] = pop_word(r[4]);
        r[6] += 32;
        toggle_pair_moves(cpu);
        r[3] = kTriangleVertices;
    } else {
        r[3] = pop_word(r[4]);
        r[6] += 32;
        toggle_pair_moves(cpu);
    }
    open_record(cpu);
    pop_pair(cpu, 4, r[14]);   // x, y
    pop_pair(cpu, 6, r[14]);   // z, -
    cpu.fr.u[7] = kOneBits;
    pop_pair(cpu, 2, r[14]);   // colour, offset colour
    load_pair(cpu, 0, r[14]);  // u, v
    op_ftrv(&cpu, 1);
    for (;;) {
        if (divide_a(cpu, stages)) {   // A ends the strip / triangle
            if (!(triangles ? triangle_follows(cpu) : strip_continues(cpu))) break;
        } else {
            r[2] = r[6];   // the PCW sent for A: a store-queue address (the strip continues)
            locate_record(cpu);
        }
        send_a_load_b(cpu);
        if (divide_b(cpu, stages)) {   // B ends the strip / triangle
            if (!(triangles ? triangle_follows(cpu) : strip_continues(cpu))) {
                move_b_to_a(cpu);
                break;
            }
        } else {
            locate_record(cpu);
        }
        send_b_load_a(cpu);
    }
    send_last(cpu);
}

// --- Clipper helpers (0C03A160.. / 0C03AD40..) -------------------------------------------------------------------

// 0C03A160: loads the record at r4 and transforms it: fr4 = depth bits, fr5/fr6 = x/y, fr7 = 1/w, fr2/fr3 =
// colours, r2 = its u, v; r4 past it. T = behind the near plane (depth bits below the limit's as unsigned words).
void load_vertex(Sh4Ctx& cpu, const HookStages& stages) {
    uint32_t* const r = cpu.r;
    r[0] = R32(r[4]);
    toggle_pair_moves(cpu);
    cpu.t = (r[0] & 1) == 0;
    r[14] = r[4];
    r[4] += kRecordBytes;
    if (cpu.t) {
        r[14] = R32(r[14] + 4);
        r[4] += static_cast<uint32_t>(-24);
        r[14] += r[4];
    }
    pop_pair(cpu, 4, r[14]);
    pop_pair(cpu, 6, r[14]);
    cpu.fr.u[7] = kOneBits;
    pop_pair(cpu, 2, r[14]);
    if (stages.dropOffsetColour) cpu.fr.u[3] = kZeroBits;
    op_ftrv(&cpu, 1);
    r[4] += 64;
    r[2] = r[14];
    mem_pref(r[4]);
    r[4] += static_cast<uint32_t>(-64);
    cpu.fpul = cpu.fr.u[7];
    cpu.fr.u[7] = kOneBits;
    cpu.fr.f[7] /= cpu.fr.f[4];
    r[0] = cpu.fpul;
    toggle_pair_moves(cpu);
    cpu.fr.u[4] = cpu.fpul;
    cpu.t = r[12] > r[0];
}

// 0C03A1A0: sends the vertex load_vertex left (u, v at @r2); the countdown r3 ends the strip at zero.
void send_loaded_vertex(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    toggle_pair_moves(cpu);
    r[6] += 32;
    load_pair(cpu, 0, r[2]);
    f[6] *= f[7];
    push_pair(cpu, 2, r[6]);
    f[5] *= f[7];
    r[5] += 32;
    push_pair(cpu, 0, r[6]);
    r[2] = static_cast<uint32_t>(-1);
    push_pair(cpu, 6, r[6]);
    r[3] -= 1;
    cpu.t = r[3] == 0;
    push_pair(cpu, 4, r[6]);
    if (!cpu.t) r[2] = r[6];
    W32(r[6], r[2]);
    toggle_pair_moves(cpu);
    mem_pref(r[6]);
    r[6] += 32;
}

// 0C03A1E0: keeps the loaded vertex in ring slot r11 & 3 (r10 left on the slot).
void keep_ring_vertex(Sh4Ctx& cpu, const HookStages& stages) {
    uint32_t* const r = cpu.r;
    r[10] = kRingSlotShift;
    r[0] = r[11];
    r[0] &= 3;
    toggle_pair_moves(cpu);
    r[0] = op_shld(r[0], r[10]);
    r[10] = stages.ring + 32;
    load_pair(cpu, 0, r[2]);   // u, v
    r[10] += r[0];
    push_pair(cpu, 2, r[10]);
    push_pair(cpu, 0, r[10]);
    push_pair(cpu, 6, r[10]);
    push_pair(cpu, 4, r[10]);
    toggle_pair_moves(cpu);
}

// 0C03A200: flat shading - copies slot r11's colours into slots r11 - 1 and r11 - 2.
void copy_ring_colours_back(Sh4Ctx& cpu, const HookStages& stages) {
    uint32_t* const r = cpu.r;
    r[1] = kRingSlotShift;
    r[10] = stages.ring + 32;
    r[0] = r[11];
    r[0] &= 3;
    r[2] = r[10];
    r[0] = op_shld(r[0], r[1]);
    toggle_pair_moves(cpu);
    r[10] += r[0];
    r[10] += static_cast<uint32_t>(-8);
    r[0] = r[11];
    load_pair(cpu, 2, r[10]);
    r[0] += static_cast<uint32_t>(-1);
    r[10] = r[2];
    r[0] &= 3;
    r[0] = op_shld(r[0], r[1]);
    r[2] += r[0];
    r[0] = r[11];
    push_pair(cpu, 2, r[2]);
    r[0] += static_cast<uint32_t>(-2);
    r[0] &= 3;
    r[0] = op_shld(r[0], r[1]);
    r[10] += r[0];
    push_pair(cpu, 2, r[10]);
    toggle_pair_moves(cpu);
}

// 0C03A240: sends ring slot r0 & 3, x and y divided by its w; T = end of the strip.
void send_ring_vertex(Sh4Ctx& cpu, const HookStages& stages) {
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    r[0] &= 3;
    r[2] = kRingSlotShift;
    r[10] = stages.ring;
    r[0] = op_shld(r[0], r[2]);
    toggle_pair_moves(cpu);
    r[10] += r[0];
    pop_pair(cpu, 0, r[10]);   // depth, x
    pop_pair(cpu, 2, r[10]);   // y, 1/w
    r[6] += 32;
    pop_pair(cpu, 4, r[10]);   // u, v
    f[2] *= f[3];
    pop_pair(cpu, 6, r[10]);   // colours
    f[1] *= f[3];
    push_pair(cpu, 6, r[6]);
    r[2] = static_cast<uint32_t>(-1);
    push_pair(cpu, 4, r[6]);
    r[5] += 32;
    push_pair(cpu, 2, r[6]);
    push_pair(cpu, 0, r[6]);
    if (!cpu.t) r[2] = r[6];
    W32(r[6], r[2]);
    toggle_pair_moves(cpu);
    mem_pref(r[6]);
    r[6] += 32;
}

// 0C03A280: sends the point where the edge from ring slot r0 to slot r11 meets the near plane (factor fr0 =
// (limit - depth0) / (depth11 - depth0), 1/w = r7), colours interpolated per byte; T = end of the strip.
void send_near_point(Sh4Ctx& cpu, const HookStages& stages) {
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t* const u = cpu.fr.u;
    r[0] &= 3;
    r[0] <<= 2;
    r[10] = stages.ring;
    r[0] <<= 2;
    r[0] += r[0];
    r[2] = r[10];
    r[10] += r[0];   // slot r0 (start)
    r[0] = r[11];
    r[0] &= 3;
    u[2] = R32(r[10]);
    r[0] <<= 2;
    r[0] <<= 2;
    r[0] += r[0];
    r[2] += r[0];    // slot r11 (end)
    u[1] = R32(r[2]);
    cpu.fpul = r[12];
    u[0] = cpu.fpul;
    f[0] -= f[2];
    r[10] += 24;
    f[1] -= f[2];
    r[2] += 24;
    f[0] /= f[1];
    cpu.fpul = r[7];
    u[1] = cpu.fpul;
    toggle_pair_moves(cpu);
    load_pair(cpu, 4, r[2]);   // end colours
    r[2] += static_cast<uint32_t>(-8);
    load_pair(cpu, 2, r[10]);  // start colours
    r[10] += static_cast<uint32_t>(-8);
    interpolate_packed_colour(cpu, 4, 2);
    if (stages.dropOffsetColour) {
        u[3] = kZeroBits;
        r[6] += 32;
        cpu.fpul = r[8];
        u[2] = cpu.fpul;
    } else {
        r[6] += 32;
        cpu.fpul = r[8];
        u[2] = cpu.fpul;
        interpolate_packed_colour(cpu, 5, 3);
        cpu.fpul = r[8];
        u[3] = cpu.fpul;
    }
    push_pair(cpu, 2, r[6]);   // +24: colours
    load_pair(cpu, 4, r[2]);   // end u, v
    r[2] += static_cast<uint32_t>(-8);
    load_pair(cpu, 2, r[10]);  // start u, v
    r[10] += static_cast<uint32_t>(-8);
    f[4] -= f[2];
    f[5] -= f[3];
    f[2] = f[0] * f[4] + f[2];
    f[3] = f[0] * f[5] + f[3];
    push_pair(cpu, 2, r[6]);   // +16
    toggle_pair_moves(cpu);
    push_single(cpu, 1, r[6]);   // +12: 1/w
    u[5] = R32(r[2]);
    r[2] += static_cast<uint32_t>(-4);
    u[3] = R32(r[10]);
    r[10] += static_cast<uint32_t>(-4);
    u[4] = R32(r[2]);
    u[2] = R32(r[10]);
    f[5] -= f[3];
    f[4] -= f[2];
    r[2] = static_cast<uint32_t>(-16);
    f[3] = f[0] * f[5] + f[3];
    r[2] <<= 16;
    f[2] = f[0] * f[4] + f[2];
    r[2] <<= 8;   // 0xF0000000: end of strip
    f[3] *= f[1];
    r[5] += 32;
    f[2] *= f[1];
    push_single(cpu, 3, r[6]);   // +8: y
    push_single(cpu, 2, r[6]);   // +4: x
    if (!cpu.t) r[2] = r[6];
    push_word(r[2], r[6]);       // +0: PCW
    mem_pref(r[6]);
    r[6] += 32;
}

// --- Clipped strips (0C039DE0 / 0C03A9C0) ------------------------------------------------------------------------

// 0C039DE0: a strip block that crosses the near plane. Vertices in front are sent directly as in emit_block until
// one is behind; from there each vertex goes through the ring (slot r11), r9 collects the last three behind bits and
// a jump table (braf) by them sends the visible part of each triangle of the strip. fr12..fr15 = XMTRX's depth row
// (for fipr). Continuation strips while the next word is positive with bit 0x80; bit 0 of r12 is set at exit.
void clip_strip(Sh4Ctx& cpu, const HookStages& stages) {
    require_single_moves(cpu, "hook drawer clipped strip entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t* const u = cpu.fr.u;
    uint32_t& sp = r[15];
    push_word(r[10], sp);
    push_word(r[11], sp);
    push_word(cpu.pr, sp);
    r[3] = pop_word(r[4]);
    toggle_pair_moves(cpu);
    move_pair(cpu, 3, 0);    // XD2: xf2, xf3
    move_pair(cpu, 7, 12);   // XD6
    move_pair(cpu, 11, 2);   // XD10
    move_pair(cpu, 15, 14);  // XD14
    toggle_pair_moves(cpu);
    u[12] = u[1];            // fr12..fr15 = xf3, xf7, xf11, xf15
    u[14] = u[3];
    bool behind;
strip:   // 9DF8
    r[11] = 0;
    r[9] = 0;
    load_vertex(cpu, stages);
    behind = cpu.t;
    rotate_behind_bits(cpu);
    if (behind) goto first_behind;
    r[11] += 1;
    send_loaded_vertex(cpu);
    load_vertex(cpu, stages);
    behind = cpu.t;
    rotate_behind_bits(cpu);
    if (behind) goto second_behind;
    r[11] += 1;
    send_loaded_vertex(cpu);
direct:   // 9E16: the strip goes on directly
    r[6] += 32;
    r[0] = R32(r[4]);
    toggle_pair_moves(cpu);
    cpu.t = (r[0] & 1) == 0;
    r[14] = r[4];
    r[4] += kRecordBytes;
    if (cpu.t) {
        r[14] = R32(r[14] + 4);
        r[4] += static_cast<uint32_t>(-24);
        r[14] += r[4];
    }
    pop_pair(cpu, 4, r[14]);
    pop_pair(cpu, 6, r[14]);
    cpu.fr.u[7] = kOneBits;
    pop_pair(cpu, 2, r[14]);
    load_pair(cpu, 0, r[14]);
    op_ftrv(&cpu, 1);
    for (;;) {
        // 9E36: A
        if (stages.dropOffsetColour) u[3] = kZeroBits;
        push_pair(cpu, 2, r[6]);
        cpu.fpul = u[7];
        u[7] = kOneBits;
        f[7] /= f[4];
        r[0] = cpu.fpul;
        cpu.t = r[12] > r[0];
        if (cpu.t) {   // 9EF8: A is behind
            r[4] += 32;
            mem_pref(r[4]);
            r[4] += static_cast<uint32_t>(-32);
            goto went_behind;
        }
        r[3] -= 1;
        cpu.t = r[3] == 0;
        r[0] = pop_word(r[4]);
        r[11] += 1;
        bool last = cpu.t;
        r[14] = pop_word(r[4]);
        if (last) {   // 9F18
            r[4] += 32;
            mem_pref(r[4]);
            r[4] += static_cast<uint32_t>(-32);
            goto send_last_direct;
        }
        cpu.t = (r[0] & 1) == 0;
        r[2] = r[6];
        r[14] += r[4];
        if (!cpu.t) {
            r[14] = r[4];
            r[4] += 24;
            r[14] += static_cast<uint32_t>(-8);
        }
        r[4] += 64;
        pop_pair(cpu, 8, r[14]);
        mem_pref(r[4]);
        pop_pair(cpu, 10, r[14]);
        r[4] += static_cast<uint32_t>(-64);
        u[11] = kOneBits;
        f[6] *= f[7];
        pop_pair(cpu, 2, r[14]);
        f[5] *= f[7];
        push_pair(cpu, 0, r[6]);
        op_ftrv(&cpu, 2);
        push_pair(cpu, 6, r[6]);
        push_pair(cpu, 4, r[6]);
        r[5] += 32;
        W32(r[6], r[2]);
        load_pair(cpu, 0, r[14]);
        mem_pref(r[6]);
        r[6] += 64;
        // 9E82: B
        if (stages.dropOffsetColour) u[3] = kZeroBits;
        push_pair(cpu, 2, r[6]);
        cpu.fpul = u[11];
        u[11] = kOneBits;
        f[11] /= f[8];
        r[0] = cpu.fpul;
        cpu.t = r[12] > r[0];
        if (cpu.t) {   // 9EEC: B is behind
            r[4] += 32;
            mem_pref(r[4]);
            r[4] += static_cast<uint32_t>(-32);
            move_pair(cpu, 8, 4);
            move_pair(cpu, 10, 6);
            goto went_behind;
        }
        r[3] -= 1;
        cpu.t = r[3] == 0;
        r[0] = pop_word(r[4]);
        r[11] += 1;
        last = cpu.t;
        r[14] = pop_word(r[4]);
        if (last) {   // 9F0C
            r[4] += 32;
            mem_pref(r[4]);
            r[4] += static_cast<uint32_t>(-32);
            move_pair(cpu, 8, 4);
            move_pair(cpu, 10, 6);
            goto send_last_direct;
        }
        cpu.t = (r[0] & 1) == 0;
        r[2] = r[6];
        r[14] += r[4];
        if (!cpu.t) {
            r[14] = r[4];
            r[4] += 24;
            r[14] += static_cast<uint32_t>(-8);
        }
        pop_pair(cpu, 4, r[14]);
        r[4] += 64;
        pop_pair(cpu, 6, r[14]);
        mem_pref(r[4]);
        u[7] = kOneBits;
        f[10] *= f[11];
        pop_pair(cpu, 2, r[14]);
        f[9] *= f[11];
        push_pair(cpu, 0, r[6]);
        op_ftrv(&cpu, 1);
        push_pair(cpu, 10, r[6]);
        r[4] += static_cast<uint32_t>(-64);
        push_pair(cpu, 8, r[6]);
        r[5] += 32;
        W32(r[6], r[2]);
        load_pair(cpu, 0, r[14]);
        mem_pref(r[6]);
        r[6] += 64;
    }
send_last_direct:   // 9F1E
    f[6] *= f[7];
    r[2] = static_cast<uint32_t>(-1);
    f[5] *= f[7];
    push_pair(cpu, 0, r[6]);
    r[4] += static_cast<uint32_t>(-8);
    push_pair(cpu, 6, r[6]);
    r[5] += 32;
    push_pair(cpu, 4, r[6]);
    W32(r[6], r[2]);
    toggle_pair_moves(cpu);
    mem_pref(r[6]);
    r[6] += 32;
    goto block_end;
went_behind:   // 9EFE: the vertex in fr4.. (its depth bits in FPUL) is behind; the strip goes through the ring
    rotate_behind_bits(cpu);
    toggle_pair_moves(cpu);
    r[2] = r[14];
    u[4] = cpu.fpul;
    r[6] += static_cast<uint32_t>(-24);
    goto keep_third;
first_behind:   // 9F38
    r[3] -= 1;
    cpu.t = r[3] == 0;
    r[11] += 1;
    r[3] -= 1;
    cpu.t = r[3] == 0;
    load_vertex(cpu, stages);
    behind = cpu.t;
    rotate_behind_bits(cpu);
    if (!behind) goto behind_then_front;
skip_behind:   // 9F44: both behind - skip vertices while they stay behind (depth only, fipr)
    r[0] = R32(r[4]);
    r[14] = r[4];
    cpu.t = (r[0] & 1) == 0;
    r[4] += kRecordBytes;
    u[7] = kOneBits;
    if (cpu.t) {
        r[4] += static_cast<uint32_t>(-24);
        r[14] = R32(r[14] + 4);
        r[14] += r[4];
    }
    pop_single(cpu, 4, r[14]);
    pop_single(cpu, 5, r[14]);
    for (;;) {   // 9F5A
        pop_single(cpu, 6, r[14]);
        r[1] = 32;
        r[0] = R32(r[4]);
        r[4] += 32;
        mem_pref(r[4]);
        op_fipr(&cpu, 1, 3);
        cpu.t = (r[0] & 1) == 0;
        r[4] += static_cast<uint32_t>(-32);
        r[14] = r[4];
        if (cpu.t) {
            r[1] = 8;
            r[14] = R32(r[14] + 4);
            r[14] += 8;
            r[14] += r[4];
        }
        cpu.fpul = u[7];
        r[0] = cpu.fpul;
        cpu.t = r[12] > r[0];
        r[11] += 1;
        behind = cpu.t;
        rotate_behind_bits(cpu);
        if (!behind) goto behind_behind_front;
        r[3] -= 1;
        cpu.t = r[3] == 0;
        u[7] = kOneBits;
        if (cpu.t) goto block_end;
        r[4] += r[1];
        pop_single(cpu, 4, r[14]);
        pop_single(cpu, 5, r[14]);
    }
second_behind:   // 9F90: front, then behind
    r[3] -= 1;
    cpu.t = r[3] == 0;
    keep_ring_vertex(cpu, stages);
    skip_record_back(cpu);
    skip_record_back(cpu);
    load_vertex(cpu, stages);
    r[11] = 0;
    keep_ring_vertex(cpu, stages);
    r[11] = 1;
    cpu.t = 0;
    r[0] = 0;
    send_near_point(cpu, stages);
    skip_record_forward(cpu);
    goto ring_vertex;
behind_then_front:   // 9FC6
    r[11] = 1;
    keep_ring_vertex(cpu, stages);
    skip_record_back(cpu);
    skip_record_back(cpu);
    load_vertex(cpu, stages);
    r[11] = 0;
    keep_ring_vertex(cpu, stages);
    r[11] = 1;
    cpu.t = 0;
    r[0] = 0;
    send_near_point(cpu, stages);
    cpu.t = 0;
    r[0] = 1;
    send_ring_vertex(cpu, stages);
    skip_record_forward(cpu);
    goto ring_vertex;
behind_behind_front:   // A002: reload the last three vertices into the ring
    skip_record_back(cpu);
    load_vertex(cpu, stages);
keep_third:   // A010
    keep_ring_vertex(cpu, stages);
    skip_record_back(cpu);
    skip_record_back(cpu);
    skip_record_back(cpu);
    load_vertex(cpu, stages);
    r[11] += static_cast<uint32_t>(-2);
    keep_ring_vertex(cpu, stages);
    load_vertex(cpu, stages);
    r[11] += 1;
    keep_ring_vertex(cpu, stages);
    skip_record_forward(cpu);
    r[11] += 1;
    r[0] = r[12];
    cpu.t = (r[0] & 1) == 0;
    r[0] = r[9];
    if (!cpu.t) {
        copy_ring_colours_back(cpu, stages);
        r[0] = r[9];
    }
    goto dispatch;
ring_vertex:   // A05E: next vertex into the ring
    r[11] += 1;
    load_vertex(cpu, stages);
    rotate_behind_bits(cpu);
    keep_ring_vertex(cpu, stages);
    r[0] = r[12];
    cpu.t = (r[0] & 1) == 0;
    r[0] = r[9];
    if (!cpu.t) {
        copy_ring_colours_back(cpu, stages);
        r[0] = r[9];
    }
dispatch:   // A074: braf by the last three behind bits (oldest highest)
    r[0] &= 7;
    r[0] <<= 2;
    switch (r[0] >> 2) {
    case 2:   // A0BA
        cpu.t = 0;
        r[0] = r[11];
        send_ring_vertex(cpu, stages);
        r[0] = r[11];
        cpu.t = 0;
        r[0] += static_cast<uint32_t>(-1);
        send_near_point(cpu, stages);
        r[3] -= 1;
        cpu.t = r[3] == 0;
        r[0] = r[11];
        send_ring_vertex(cpu, stages);
        if (!cpu.t) goto ring_vertex;
        goto block_end;
    case 3:   // A0D4
        r[0] = r[11];
        cpu.t = 1;
        r[0] += static_cast<uint32_t>(-2);
        send_near_point(cpu, stages);
        r[3] -= 1;
        cpu.t = r[3] == 0;
        if (cpu.t) goto block_end;
        goto skip_behind;
    case 4:   // A0E4
        r[0] = r[11];
        cpu.t = 0;
        r[0] += static_cast<uint32_t>(-2);
        send_near_point(cpu, stages);
        r[0] = r[11];
        cpu.t = 0;
        r[0] += static_cast<uint32_t>(-1);
        send_ring_vertex(cpu, stages);
        r[3] -= 1;
        cpu.t = r[3] == 0;
        r[0] = r[11];
        send_ring_vertex(cpu, stages);
        if (cpu.t) goto block_end;
        r[11] += 1;
        goto direct;
    case 5:   // A104
        r[0] = r[11];
        r[3] -= 1;
        cpu.t = r[3] == 0;
        r[0] += static_cast<uint32_t>(-1);
        send_near_point(cpu, stages);
        if (!cpu.t) goto ring_vertex;
        goto block_end;
    case 6:   // A112
        r[0] = r[11];
        cpu.t = (r[0] & 1) == 0;
        if (!cpu.t) {
            r[0] = r[11];
            cpu.t = 0;
            r[0] += static_cast<uint32_t>(-1);
            send_near_point(cpu, stages);
            r[0] = r[11];
            cpu.t = 0;
            r[0] += static_cast<uint32_t>(-2);
            send_near_point(cpu, stages);
            r[0] = r[11];
            cpu.t = 0;
            r[0] += static_cast<uint32_t>(-1);
            send_near_point(cpu, stages);
        } else {
            r[0] = r[11];
            cpu.t = 0;
            r[0] += static_cast<uint32_t>(-2);
            send_near_point(cpu, stages);
            r[0] = r[11];
            cpu.t = 0;
            r[0] += static_cast<uint32_t>(-1);
            send_near_point(cpu, stages);
        }
        r[3] -= 1;
        cpu.t = r[3] == 0;
        r[0] = r[11];
        send_ring_vertex(cpu, stages);
        if (!cpu.t) goto ring_vertex;
        goto block_end;
    default:   // 0, 1, 7: A09C
        r[0] = r[11];
        cpu.t = 0;
        r[0] += static_cast<uint32_t>(-2);
        send_near_point(cpu, stages);
        r[0] = r[11];
        cpu.t = 0;
        r[0] += static_cast<uint32_t>(-1);
        send_ring_vertex(cpu, stages);
        r[0] = r[11];
        r[3] -= 1;
        cpu.t = r[3] == 0;
        r[0] += static_cast<uint32_t>(-1);
        send_near_point(cpu, stages);
        if (!cpu.t) goto ring_vertex;
        goto block_end;
    }
block_end: {   // 9ED0: a positive next word with bit 0x80 is another strip (its count follows)
        r[0] = pop_word(r[4]);
        cpu.t = static_cast<int32_t>(r[0]) > 0;
        const bool positive = cpu.t;
        cpu.t = (r[0] & 0x80) == 0;
        if (positive) {
            r[3] = pop_word(r[4]);
            if (!cpu.t) goto strip;
            r[4] += static_cast<uint32_t>(-4);
        }
    }
    cpu.pr = pop_word(sp);
    r[0] = 1;
    r[11] = pop_word(sp);
    r[4] += static_cast<uint32_t>(-4);
    r[10] = pop_word(sp);
    r[12] |= r[0];
}

// --- Clipped triangles (0C03A3A0 / 0C03B000) ---------------------------------------------------------------------

// 0C03A500: transforms the three vertices at r4 (r4 unchanged) and shifts one bit per vertex into r9, set when it
// is behind the near plane (first vertex highest).
void classify_triangle(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    uint32_t* const u = cpu.fr.u;
    r[1] = r[4];
    r[0] = R32(r[4]);
    cpu.t = (r[0] & 1) == 0;
    pop_single(cpu, 4, r[4]);
    if (cpu.t) {
        r[0] = pop_word(r[4]);
        r[0] += r[4];
        pop_single(cpu, 4, r[0]);
        pop_single(cpu, 5, r[0]);
        pop_single(cpu, 6, r[0]);
        u[7] = kOneBits;
    } else {
        pop_single(cpu, 5, r[4]);
        u[6] = R32(r[4]);
        u[7] = kOneBits;
        r[4] += 24;
    }
    mem_pref(r[4]);
    r[4] += 32;
    mem_pref(r[4]);
    r[4] += static_cast<uint32_t>(-32);
    op_ftrv(&cpu, 1);
    r[0] = R32(r[4]);
    cpu.t = (r[0] & 1) == 0;
    pop_single(cpu, 0, r[4]);
    if (cpu.t) {
        r[0] = pop_word(r[4]);
        r[0] += r[4];
        pop_single(cpu, 0, r[0]);
        pop_single(cpu, 1, r[0]);
        pop_single(cpu, 2, r[0]);
        u[3] = kOneBits;
    } else {
        pop_single(cpu, 1, r[4]);
        u[2] = R32(r[4]);
        u[3] = kOneBits;
        r[4] += 24;
    }
    r[4] += 32;
    mem_pref(r[4]);
    r[4] += static_cast<uint32_t>(-32);
    op_ftrv(&cpu, 0);
    cpu.fpul = u[7];
    r[0] = R32(r[4]);
    cpu.t = (r[0] & 1) == 0;
    pop_single(cpu, 4, r[4]);
    if (cpu.t) {
        r[0] = pop_word(r[4]);
        r[0] += r[4];
        pop_single(cpu, 4, r[0]);
        pop_single(cpu, 5, r[0]);
        pop_single(cpu, 6, r[0]);
        u[7] = kOneBits;
    } else {
        pop_single(cpu, 5, r[4]);
        u[6] = R32(r[4]);
        u[7] = kOneBits;
    }
    r[4] = r[1];
    r[0] = cpu.fpul;
    op_ftrv(&cpu, 1);
    cpu.t = r[12] > r[0];
    cpu.fpul = u[3];
    rotate_behind_bits(cpu);
    r[0] = cpu.fpul;
    cpu.t = r[12] > r[0];
    cpu.fpul = u[7];
    rotate_behind_bits(cpu);
    r[0] = cpu.fpul;
    cpu.t = r[12] > r[0];
    rotate_behind_bits(cpu);
}

// One clipped triangle's sends: `ring` sends slot `slot` (send_ring_vertex), otherwise the near point between slot
// `slot` and slot r11 (= `edgeEnd` when not negative); T = end of the strip.
struct ClipSend {
    bool ring;
    int8_t edgeEnd;   // r11 set before the send, -1: unchanged
    uint8_t slot;
    bool end;
};

void clip_sends(Sh4Ctx& cpu, const HookStages& stages, const ClipSend* sends, int count) {
    uint32_t* const r = cpu.r;
    for (int i = 0; i < count; ++i) {
        const ClipSend& s = sends[i];
        cpu.t = s.end;
        if (s.edgeEnd >= 0) r[11] = static_cast<uint32_t>(s.edgeEnd);
        r[0] = s.slot;
        if (s.ring)
            send_ring_vertex(cpu, stages);
        else
            send_near_point(cpu, stages);
    }
}

// 0C03A3A0: a block of independent triangles that crosses the near plane (count at r4). Triangles wholly in front
// are sent as they are, wholly behind skipped, the others kept in ring slots 0..2 and sent clipped by a jump table
// (braf) on their behind bits. Bit 0 of r12 is set at exit.
void clip_triangles(Sh4Ctx& cpu, const HookStages& stages) {
    require_single_moves(cpu, "hook drawer clipped triangles entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    uint32_t& sp = r[15];
    push_word(r[10], sp);
    push_word(r[11], sp);
    push_word(cpu.pr, sp);
    r[3] = pop_word(r[4]);
    do {   // A3A8
        r[9] = 0;
        classify_triangle(cpu);
        r[0] = r[9];
        cpu.t = r[0] == 0;
        if (cpu.t) {   // A40E: wholly in front
            r[9] = r[3];
            r[3] = kTriangleVertices;
            for (int i = 0; i < 3; ++i) {
                load_vertex(cpu, stages);
                send_loaded_vertex(cpu);
            }
            r[3] = r[9];
        } else if (cpu.t = r[0] == 7; cpu.t) {   // A42C: wholly behind
            skip_record_forward(cpu);
            skip_record_forward(cpu);
            skip_record_forward(cpu);
        } else {
            for (uint32_t slot = 0; slot < 3; ++slot) {
                r[11] = slot;
                load_vertex(cpu, stages);
                keep_ring_vertex(cpu, stages);
            }
            r[0] = r[12];
            cpu.t = (r[0] & 1) == 0;
            r[9] <<= 2;
            if (!cpu.t) copy_ring_colours_back(cpu, stages);
            switch (r[9] >> 2) {
            case 0:
            case 1: {   // A44E
                static constexpr ClipSend kSends[] = {
                    {true, -1, 0, false}, {true, -1, 1, false}, {false, 2, 0, false}, {false, -1, 1, true}};
                clip_sends(cpu, stages, kSends, 4);
                break;
            }
            case 2: {   // A46C
                static constexpr ClipSend kSends[] = {
                    {true, -1, 0, false}, {false, 1, 0, false}, {true, 2, 2, false}, {false, -1, 1, true}};
                clip_sends(cpu, stages, kSends, 4);
                break;
            }
            case 3: {   // A48C
                static constexpr ClipSend kSends[] = {{true, -1, 0, false}, {false, 1, 0, false}, {false, 2, 0, true}};
                clip_sends(cpu, stages, kSends, 3);
                break;
            }
            case 4: {   // A4A6
                static constexpr ClipSend kSends[] = {
                    {false, 1, 0, false}, {true, -1, 1, false}, {false, 2, 0, false}, {true, -1, 2, true}};
                clip_sends(cpu, stages, kSends, 4);
                break;
            }
            case 5: {   // A4C6
                static constexpr ClipSend kSends[] = {{false, 1, 0, false}, {true, -1, 1, false}, {false, 2, 1, true}};
                clip_sends(cpu, stages, kSends, 3);
                break;
            }
            case 6: {   // A4E0
                static constexpr ClipSend kSends[] = {{false, 2, 0, false}, {false, -1, 1, false}, {true, -1, 2, true}};
                clip_sends(cpu, stages, kSends, 3);
                break;
            }
            default:   // 7 (not reached: wholly behind is handled above) falls into the loop test
                break;
            }
        }
        r[3] -= 1;   // A3FE
        cpu.t = r[3] == 0;
    } while (!cpu.t);
    r[0] = 1;
    cpu.pr = pop_word(sp);
    r[12] |= r[0];
    r[11] = pop_word(sp);
    r[10] = pop_word(sp);
}

// --- The packed colour + offset colour hook (0C03A5AA) -----------------------------------------------------------

constexpr uint32_t kHeaderCache = 0x0C1BED80;   // PCW, ISP/TSP, TSP, texture word of the mesh being drawn
constexpr uint32_t kFramePcwMask = 40;          // the drawer's frame (above the pushed words): PCW mask
constexpr uint32_t kBlockTriangles = 0x08, kBlockClippedStrip = 0x10, kBlockGouraud = 0x40;
// The original's return addresses of its stage calls (the clip stages save pr).
constexpr uint32_t kTrianglesReturn = 0x0C03A644, kStripReturn = 0x0C03A64C, kClipStripReturn = 0x0C03A660,
                   kClipTrianglesReturn = 0x0C03A66A, kHangLoop = 0x0C03A670;

}  // namespace

// 0C03A5AA (hook entry, after 0C03FB80 pushed fr15..fr12): draws the mesh's blocks with packed colour and offset
// colour per vertex. Pushes fr11..fr8, pr and the header cache address; per block (word > 0) a 32-byte polygon
// header from the cached one (Gouraud from the block flags, colour type 0 = packed, culling from the block, flipped
// when the frame's PCW mask is negative) and the block's stage. A word <= 0 ends the mesh: it is left in r8, the
// list pointer is stored back and T = (word >= 0), set at the end of the model (cmp/pz).
void hook_draw_colour_offset_mesh(Sh4Ctx& cpu) {
    require_single_moves(cpu, "gfx_dispatch_variant_85 entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    uint32_t& sp = r[15];
    for (int n = 11; n >= 8; --n) push_single(cpu, n, sp);
    push_word(cpu.pr, sp);
    r[0] = kHeaderCache;
    push_word(r[0], sp);
    r[0] = pop_word(r[4]);
    for (;;) {   // A5BA
        cpu.t = static_cast<int32_t>(r[0]) > 0;
        r[9] = R32(sp);
        const bool block = cpu.t;
        cpu.t = static_cast<int32_t>(r[0]) >= 0;
        if (!block) {
            r[8] = r[0];
            r[0] = r[11];
            W32(r[10] + r[0], r[5]);
            sp += 4;
            cpu.pr = pop_word(sp);
            for (int n = 8; n <= 15; ++n) pop_single(cpu, n, sp);
            return;
        }
        // A5E0: the header
        r[1] = r[0];
        r[2] = static_cast<uint32_t>(-5);
        r[3] = pop_word(r[9]);
        r[0] &= kBlockGouraud;
        r[0] = op_shld(r[0], r[2]);
        r[2] = static_cast<uint32_t>(-3);
        r[3] &= r[2];
        r[3] |= r[0];
        r[4] += 32;
        r[2] = static_cast<uint32_t>(-49);
        r[3] &= r[2];   // colour type 0
        r[0] = r[1];
        r[2] = sp;
        r[2] += 40;
        cpu.fpul = r[3];
        r[2] = R32(r[2] + kFramePcwMask);
        cpu.t = static_cast<int32_t>(r[2]) >= 0;
        r[2] = 27;
        r[0] &= 3;
        if (!cpu.t) r[0] ^= 1;
        r[0] = op_shld(r[0], r[2]);
        r[3] = 3;
        toggle_pair_moves(cpu);
        r[3] = op_shld(r[3], r[2]);
        mem_pref(r[4]);
        r[3] = ~r[3];
        r[2] = pop_word(r[9]);
        r[2] &= r[3];
        cpu.fr.u[0] = cpu.fpul;
        r[2] |= r[0];
        cpu.fpul = r[2];
        r[4] += static_cast<uint32_t>(-32);
        cpu.fr.u[1] = cpu.fpul;
        r[6] += 16;
        pop_pair(cpu, 2, r[9]);   // TSP, texture word
        push_pair(cpu, 2, r[6]);
        r[5] += 32;
        push_pair(cpu, 0, r[6]);  // PCW, ISP/TSP
        toggle_pair_moves(cpu);
        mem_pref(r[6]);
        r[6] += 32;
        // A634: rotcr r12 / shll r12 around the branch on the near-plane bit
        uint32_t& limit = r[12];
        const uint32_t bit = limit & 1;
        limit = (limit >> 1) | (cpu.t << 31);
        cpu.t = bit;
        r[0] = r[1];
        const bool crosses = cpu.t;
        cpu.t = limit >> 31;
        limit <<= 1;
        if (!crosses) {
            cpu.t = (r[0] & kBlockTriangles) == 0;
            if (cpu.t) {
                cpu.pr = kStripReturn;
                emit_block(cpu, kColourOffsetStages, false);
            } else {
                cpu.pr = kTrianglesReturn;
                emit_block(cpu, kColourOffsetStages, true);
            }
        } else {
            r[1] = 0;
            cpu.t = (r[0] & kBlockGouraud) == 0;
            const uint64_t sum = static_cast<uint64_t>(r[12]) + r[1] + cpu.t;   // addc r1,r12
            r[12] = static_cast<uint32_t>(sum);
            cpu.t = static_cast<uint32_t>(sum >> 32);
            cpu.t = (r[0] & kBlockClippedStrip) == 0;
            const bool clippedStrip = !cpu.t;
            cpu.t = (r[0] & kBlockTriangles) == 0;
            if (clippedStrip) {
                cpu.pr = kClipStripReturn;
                clip_strip(cpu, kColourOffsetStages);
            } else if (!cpu.t) {
                cpu.pr = kClipTrianglesReturn;
                clip_triangles(cpu, kColourOffsetStages);
            } else {
                for (;;) loop_back_edge(kHangLoop);   // neither flag: the original spins here for ever
            }
        }
        r[0] = pop_word(r[4]);
    }
}

// The bound stages. Family 1 (hook 0C0399CA: packed colour, offset colour 0).
void hook_colour_emit_strip(Sh4Ctx& cpu) { emit_block(cpu, kColourStages, false); }
void hook_colour_emit_triangles(Sh4Ctx& cpu) { emit_block(cpu, kColourStages, true); }
void hook_colour_clip_strip(Sh4Ctx& cpu) { clip_strip(cpu, kColourStages); }
void hook_colour_load_vertex(Sh4Ctx& cpu) { load_vertex(cpu, kColourStages); }
void hook_colour_send_loaded_vertex(Sh4Ctx& cpu) { send_loaded_vertex(cpu); }
void hook_colour_keep_ring_vertex(Sh4Ctx& cpu) { keep_ring_vertex(cpu, kColourStages); }
void hook_colour_copy_ring_colours_back(Sh4Ctx& cpu) { copy_ring_colours_back(cpu, kColourStages); }
void hook_colour_send_ring_vertex(Sh4Ctx& cpu) { send_ring_vertex(cpu, kColourStages); }
void hook_colour_send_near_point(Sh4Ctx& cpu) { send_near_point(cpu, kColourStages); }
void hook_colour_clip_triangles(Sh4Ctx& cpu) { clip_triangles(cpu, kColourStages); }
void hook_colour_classify_triangle(Sh4Ctx& cpu) { classify_triangle(cpu); }

// Family 2 (hook 0C03A5AA: packed colour and offset colour).
void hook_colour_offset_emit_strip(Sh4Ctx& cpu) { emit_block(cpu, kColourOffsetStages, false); }
void hook_colour_offset_emit_triangles(Sh4Ctx& cpu) { emit_block(cpu, kColourOffsetStages, true); }
void hook_colour_offset_clip_strip(Sh4Ctx& cpu) { clip_strip(cpu, kColourOffsetStages); }
void hook_colour_offset_load_vertex(Sh4Ctx& cpu) { load_vertex(cpu, kColourOffsetStages); }
void hook_colour_offset_send_loaded_vertex(Sh4Ctx& cpu) { send_loaded_vertex(cpu); }
void hook_colour_offset_keep_ring_vertex(Sh4Ctx& cpu) { keep_ring_vertex(cpu, kColourOffsetStages); }
void hook_colour_offset_copy_ring_colours_back(Sh4Ctx& cpu) { copy_ring_colours_back(cpu, kColourOffsetStages); }
void hook_colour_offset_send_ring_vertex(Sh4Ctx& cpu) { send_ring_vertex(cpu, kColourOffsetStages); }
void hook_colour_offset_send_near_point(Sh4Ctx& cpu) { send_near_point(cpu, kColourOffsetStages); }
void hook_colour_offset_clip_triangles(Sh4Ctx& cpu) { clip_triangles(cpu, kColourOffsetStages); }
void hook_colour_offset_classify_triangle(Sh4Ctx& cpu) { classify_triangle(cpu); }

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C039BC0, model_hook_colour_emit_strip, game::gfx::hook_colour_emit_strip)
VS2_GAME_FUNCTION(0x0C039CE0, model_hook_colour_emit_triangles, game::gfx::hook_colour_emit_triangles)
VS2_GAME_FUNCTION(0x0C039DE0, model_hook_colour_clip_strip, game::gfx::hook_colour_clip_strip)
VS2_GAME_FUNCTION(0x0C03A160, model_hook_colour_load_vertex, game::gfx::hook_colour_load_vertex)
VS2_GAME_FUNCTION(0x0C03A1A0, model_hook_colour_send_loaded_vertex, game::gfx::hook_colour_send_loaded_vertex)
VS2_GAME_FUNCTION(0x0C03A1E0, model_hook_colour_keep_ring_vertex, game::gfx::hook_colour_keep_ring_vertex)
VS2_GAME_FUNCTION(0x0C03A200, model_hook_colour_copy_ring_colours_back, game::gfx::hook_colour_copy_ring_colours_back)
VS2_GAME_FUNCTION(0x0C03A240, model_hook_colour_send_ring_vertex, game::gfx::hook_colour_send_ring_vertex)
VS2_GAME_FUNCTION(0x0C03A280, model_hook_colour_send_near_point, game::gfx::hook_colour_send_near_point)
VS2_GAME_FUNCTION(0x0C03A3A0, model_hook_colour_clip_triangles, game::gfx::hook_colour_clip_triangles)
VS2_GAME_FUNCTION(0x0C03A500, model_hook_colour_classify_triangle, game::gfx::hook_colour_classify_triangle)
VS2_GAME_FUNCTION(0x0C03A5AA, model_hook_draw_colour_offset_mesh, game::gfx::hook_draw_colour_offset_mesh)
VS2_GAME_FUNCTION(0x0C03A7A0, model_hook_colour_offset_emit_strip, game::gfx::hook_colour_offset_emit_strip)
VS2_GAME_FUNCTION(0x0C03A8C0, model_hook_colour_offset_emit_triangles, game::gfx::hook_colour_offset_emit_triangles)
VS2_GAME_FUNCTION(0x0C03A9C0, model_hook_colour_offset_clip_strip, game::gfx::hook_colour_offset_clip_strip)
VS2_GAME_FUNCTION(0x0C03AD40, model_hook_colour_offset_load_vertex, game::gfx::hook_colour_offset_load_vertex)
VS2_GAME_FUNCTION(0x0C03AD80, model_hook_colour_offset_send_loaded_vertex, game::gfx::hook_colour_offset_send_loaded_vertex)
VS2_GAME_FUNCTION(0x0C03ADC0, model_hook_colour_offset_keep_ring_vertex, game::gfx::hook_colour_offset_keep_ring_vertex)
VS2_GAME_FUNCTION(0x0C03ADE0, model_hook_colour_offset_copy_ring_colours_back, game::gfx::hook_colour_offset_copy_ring_colours_back)
VS2_GAME_FUNCTION(0x0C03AE20, model_hook_colour_offset_send_ring_vertex, game::gfx::hook_colour_offset_send_ring_vertex)
VS2_GAME_FUNCTION(0x0C03AE60, model_hook_colour_offset_send_near_point, game::gfx::hook_colour_offset_send_near_point)
VS2_GAME_FUNCTION(0x0C03B000, model_hook_colour_offset_clip_triangles, game::gfx::hook_colour_offset_clip_triangles)
VS2_GAME_FUNCTION(0x0C03B160, model_hook_colour_offset_classify_triangle, game::gfx::hook_colour_offset_classify_triangle)
