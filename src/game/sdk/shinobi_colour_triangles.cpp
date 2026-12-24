// The vertex-colour sub-drawer's triangle blocks (texture id -3 meshes, block flag 0x08): the unclipped emitter and
// the near-plane clipper with its classifier. The sub-drawer (0C03FB80) calls them per block; the rest of its
// protocol is in shinobi_colour_clip.cpp. A vertex record is 32 bytes {x, y, z, normal bytes + lit flag (byte 15),
// ARGB, -, u, v} with bit 0 of its first word set, or 8 bytes {word with bit 0 clear, offset} that share the
// record at (record + 8 + offset).
//
// Register protocol: r4 = block cursor (on the triangle count), r5 = list write pointer, r6 = store-queue pointer,
// r12 = near limit (float bits) with bit 0 set for flat blocks, r15 = the drawer's frame (light direction at +24,
// ambient at +36), fr12..fr15 = colour factors (fade in fr15, light colour in fr12..fr14), XMTRX = the transform
// (row 0 = w, rows 1-2 = screen x/y before the division, row 3 = depth).
//
// Register-level rewrites: every register the originals change is changed the same way.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sdk/shinobi_fpu.h"

namespace vs2::game::sdk {
namespace {

using namespace shinobi;

constexpr uint32_t kTriangleVertices = 3;
constexpr uint32_t kVertexBytes = 64;
constexpr uint32_t kRecordBytes = 32, kSharedRecordBytes = 8;
constexpr uint32_t kFrameLight = 24;   // the drawer's frame: light direction (3 floats), then the ambient

// The stages called by the clipper.
constexpr uint32_t kClassify = 0x0C040640;        // model_vc_classify_triangle
constexpr uint32_t kLightVertex = 0x0C040260;     // model_vc_light_clip_vertex (generated)
constexpr uint32_t kKeepRingVertex = 0x0C040360;  // model_vc_keep_ring_vertex
constexpr uint32_t kRingCopyColour = 0x0C040380;  // model_vc_ring_copy_colour
constexpr uint32_t kSendLitVertex = 0x0C040320;   // model_vc_send_lit_vertex
constexpr uint32_t kSendRingVertex = 0x0C0403C0;  // model_vc_send_ring_vertex
constexpr uint32_t kSendNearPoint = 0x0C040420;   // model_vc_send_near_point

// Reads the position of the vertex at r4 into fr[n..n+2] and 1.0 into fr[n+3] (single moves), r4 past the record
// (a shared record's 8 bytes, or 32). The first word is moved into fr[n] whatever the record is.
void load_position(Sh4Ctx& cpu, int n, bool skipFullRecord) {
    uint32_t* const r = cpu.r;
    r[0] = R32(r[4]);
    cpu.t = (r[0] & 1) == 0;
    pop_single(cpu, n, r[4]);
    if (cpu.t) {
        r[0] = pop_word(r[4]);
        r[0] += r[4];
        pop_single(cpu, n, r[0]);
        pop_single(cpu, n + 1, r[0]);
        pop_single(cpu, n + 2, r[0]);
        cpu.fr.u[n + 3] = kOneBits;
        return;
    }
    pop_single(cpu, n + 1, r[4]);
    cpu.fr.u[n + 2] = R32(r[4]);
    cpu.fr.u[n + 3] = kOneBits;
    if (skipFullRecord) r[4] += 24;
}

void prefetch_record(Sh4Ctx& cpu) {
    uint32_t& cursor = cpu.r[4];
    mem_pref(cursor);
    cursor += 32;
    mem_pref(cursor);
    cursor -= 32;
}

// cmp/hi r0,r12 then rotcl r9: one bit per vertex, set when its depth bits are below the near limit's.
void shift_in_side(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    cpu.t = r[12] > r[0];
    const uint32_t carry = r[9] >> 31;
    r[9] = r[9] << 1 | cpu.t;
    cpu.t = carry;
}

}  // namespace

// 0C03FEE0: sends an unclipped block of independent triangles (count at r4, then three vertex records per triangle)
// as 64-byte vertices. Each vertex is transformed, divided by w and, when its lit flag byte is positive, lit:
// light = ambient + max(0, normal . light) / 127, which scales its red, green and blue. Alpha, red, green and blue are
// then scaled by fr15, fr14, fr13 and fr12. The third vertex of each triangle ends the strip (PCW 0xFFFFFFFF).
void model_vc_emit_triangle_block(Sh4Ctx& cpu) {
    require_single_moves(cpu, "model_vc_emit_triangle_block entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t& cursor = r[4];
    uint32_t& queue = r[6];
    uint32_t& record = r[14];
    r[9] = pop_word(cursor);   // triangle count
    queue += 32;
    r[3] = kTriangleVertices;
    toggle_pair_moves(cpu);
    for (;;) {   // 0C03FEE8: one triangle
        r[0] = R32(cursor);
        cpu.t = (r[0] & 1) == 0;
        record = cursor;
        cursor += kRecordBytes;
        if (cpu.t) {   // shared record
            record = R32(record + 4);
            cursor += static_cast<uint32_t>(-24);
            record += cursor;
        }
        for (;;) {   // 0C03FEF8: one vertex
            pop_pair(cpu, 4, record);   // x, y
            load_pair(cpu, 6, record);   // z, normal word
            r[1] = record;
            cpu.fr.u[7] = kOneBits;
            r[1] += 16;   // u, v
            r[0] = static_cast<uint32_t>(static_cast<int32_t>(bus::load<int8_t>(record + 7)));   // lit flag
            r[8] = R32(record + 8);   // ARGB
            cpu.t = static_cast<int32_t>(r[0]) > 0;
            r[0] = r[8] & 0xFF;
            op_ftrv(&cpu, 1);
            if (cpu.t) {
                r[2] = R32(record + 4);   // normal bytes
                r[0] = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(r[2])));
                r[2] >>= 8;
                cpu.fpul = r[0];
                r[0] = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(r[2])));
                f[1] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
                r[2] >>= 8;
                cpu.fpul = r[0];
                r[0] = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(r[2])));
                f[0] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
                cpu.fpul = r[0];
                f[2] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
                cpu.fr.u[3] = kZeroBits;
                r[2] = r[15];
                toggle_pair_moves(cpu);
                r[2] += kFrameLight;
                pop_single(cpu, 8, r[2]);
                r[0] = 60;
                pop_single(cpu, 9, r[2]);
                r[0] <<= 8;
                pop_single(cpu, 10, r[2]);
                r[0] |= 1;
                op_fipr(&cpu, 0, 2);   // fr3 = light . normal (fr11 times the zero in fr3 included)
                r[0] <<= 8;
                pop_single(cpu, 2, r[2]);   // ambient
                r[0] |= 2;
                cpu.fr.u[0] = kZeroBits;
                r[0] <<= 8;
                toggle_pair_moves(cpu);
                r[0] |= 4;   // 0x3C010204 = 1/127
                cpu.fpul = r[0];
                r[0] = r[8] & 0xFF;
                cpu.t = f[3] > f[0];
                cpu.fr.u[11] = cpu.fpul;
                if (cpu.t) {
                    f[3] *= f[11];
                    f[2] += f[3];
                }
                cpu.t = true;
            }
            // 0C03FF5A: the colour bytes as floats, 1/w, then the vertex.
            const bool lit = cpu.t;
            cursor += 32;
            cpu.fpul = r[0];
            r[8] >>= 8;
            r[0] = r[8] & 0xFF;
            mem_pref(cursor);
            r[8] >>= 8;
            f[11] = static_cast<float>(static_cast<int32_t>(cpu.fpul));   // blue
            cursor -= 32;
            cpu.fr.u[7] = kOneBits;
            f[7] /= f[4];
            cpu.fpul = r[0];
            f[10] = static_cast<float>(static_cast<int32_t>(cpu.fpul));   // green
            r[0] = r[8] & 0xFF;
            cpu.fpul = r[0];
            r[8] >>= 8;
            f[9] = static_cast<float>(static_cast<int32_t>(cpu.fpul));   // red
            cpu.fpul = r[8];
            queue += static_cast<uint32_t>(-8);
            f[8] = static_cast<float>(static_cast<int32_t>(cpu.fpul));   // alpha
            load_pair(cpu, 0, r[1]);   // u, v
            r[0] = 0xFFFFFFFF;
            cpu.fr.u[3] = kZeroBits;
            f[11] *= f[15];
            push_pair(cpu, 0, queue);
            if (lit) {
                f[9] *= f[2];
                f[10] *= f[2];
                f[11] *= f[2];
            }
            r[3] -= 1;
            cpu.t = r[3] == 0;
            cpu.fr.u[2] = kZeroBits;
            f[6] *= f[7];
            if (!cpu.t) r[0] = queue;
            f[5] *= f[7];
            push_pair(cpu, 6, queue);   // y, 1/w
            r[5] += kVertexBytes;
            push_pair(cpu, 4, queue);   // w (overwritten by the PCW), x
            f[10] *= f[14];
            W32(queue, r[0]);   // PCW
            mem_pref(queue);
            record = cursor;
            record = R32(record + 4);
            queue += kVertexBytes;
            r[0] = pop_word(cursor);
            f[9] *= f[13];
            push_pair(cpu, 2, queue);   // empty offset colour
            f[8] *= f[12];
            push_pair(cpu, 2, queue);
            record += cursor;
            push_pair(cpu, 10, queue);   // colour
            record += 4;
            push_pair(cpu, 8, queue);
            mem_pref(queue);
            if (cpu.t) break;   // the triangle's third vertex
            cpu.t = (r[0] & 1) == 0;
            queue += kVertexBytes;
            cursor += 4;
            if (!cpu.t) {   // a whole record: it is the vertex
                record = cursor;
                cursor += 24;
                record += static_cast<uint32_t>(-8);
            }
            loop_back_edge(0x0C03FEF8);
        }
        cursor += static_cast<uint32_t>(-4);
        r[9] -= 1;
        cpu.t = r[9] == 0;
        queue += kVertexBytes;
        r[3] = kTriangleVertices;
        if (cpu.t) break;
        loop_back_edge(0x0C03FEE8);
    }
    toggle_pair_moves(cpu);
    queue += static_cast<uint32_t>(-32);
}

// 0C040640: transforms the triangle's three vertices at r4 (r4 is kept; r1 = r4) and shifts one bit per vertex into
// r9, first vertex first: set when the vertex is behind the near plane (its depth bits below r12's as unsigned
// words). Leaves the transformed second vertex in fv0 and the third in fv1, r0/FPUL = the third's depth bits.
void model_vc_classify_triangle(Sh4Ctx& cpu) {
    require_single_moves(cpu, "model_vc_classify_triangle entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    r[1] = r[4];
    load_position(cpu, 4, true);
    prefetch_record(cpu);
    op_ftrv(&cpu, 1);
    load_position(cpu, 0, true);
    prefetch_record(cpu);
    op_ftrv(&cpu, 0);
    cpu.fpul = cpu.fr.u[7];   // first vertex's depth
    load_position(cpu, 4, false);
    r[4] = r[1];
    r[0] = cpu.fpul;
    op_ftrv(&cpu, 1);
    shift_in_side(cpu);
    cpu.fpul = cpu.fr.u[3];   // second vertex's depth
    r[0] = cpu.fpul;
    shift_in_side(cpu);
    cpu.fpul = cpu.fr.u[7];   // third vertex's depth
    r[0] = cpu.fpul;
    shift_in_side(cpu);
}

// 0C0404E0: sends a block of independent triangles that crosses the near plane (count at r4). Per triangle the
// classifier gives a 3-bit code (bit 2 = first vertex behind): 0 sends the three vertices lit (as a strip of three),
// 7 skips the three records, anything else lights the three into ring slots 0..2 (copying the last colour back for
// flat blocks) and sends a strip made of the vertices in front and the points where the edges meet the near plane.
// The cases are reached with `braf` through a table of branches (0C04051E + 4 * code); the generated code cannot
// follow it. Sets bit 0 of r12 at the end. r10 and r11 are saved on the stack and restored.
void model_vc_clip_triangle_block(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    uint32_t& cursor = r[4];
    push_word(r[10], r[15]);
    push_word(r[11], r[15]);
    push_word(cpu.pr, r[15]);
    r[3] = pop_word(cursor);   // triangle count

    // One `bsr` of a case: T and r0 as the case sets them (r11 too where it sets it).
    struct Step {
        uint32_t stage;    // kSendRingVertex (slot r0) or kSendNearPoint (edge r0 -> r11)
        int32_t slotB;     // r11, or -1 when the case leaves it
        uint32_t slotA;    // r0
        bool stripEnd;     // T
        uint32_t returnAddress;
    };
    constexpr uint32_t R = kSendRingVertex, N = kSendNearPoint;
    static constexpr Step kCases[6][4] = {
        // 1: the third vertex behind (0C04058E)
        {{R, -1, 0, false, 0x0C040594}, {R, -1, 1, false, 0x0C04059A}, {N, 2, 0, false, 0x0C0405A2},
         {N, -1, 1, true, 0x0C0405A8}},
        // 2: the second behind (0C0405AC)
        {{R, -1, 0, false, 0x0C0405B2}, {N, 1, 0, false, 0x0C0405BA}, {R, 2, 2, false, 0x0C0405C2},
         {N, -1, 1, true, 0x0C0405C8}},
        // 3: the second and third behind (0C0405CC)
        {{R, -1, 0, false, 0x0C0405D2}, {N, 1, 0, false, 0x0C0405DA}, {N, 2, 0, true, 0x0C0405E2}, {0, 0, 0, false, 0}},
        // 4: the first behind (0C0405E6)
        {{N, 1, 0, false, 0x0C0405EE}, {R, -1, 1, false, 0x0C0405F4}, {N, 2, 0, false, 0x0C0405FC},
         {R, -1, 2, true, 0x0C040602}},
        // 5: the first and third behind (0C040606)
        {{N, 1, 0, false, 0x0C04060E}, {R, -1, 1, false, 0x0C040614}, {N, 2, 1, true, 0x0C04061C}, {0, 0, 0, false, 0}},
        // 6: the first and second behind (0C040620)
        {{N, 2, 0, false, 0x0C040628}, {N, -1, 1, false, 0x0C04062E}, {R, -1, 2, true, 0x0C040634}, {0, 0, 0, false, 0}},
    };

    for (;;) {   // 0C0404E8: one triangle
        r[9] = 0;
        jump_to_subroutine(kClassify, 0x0C0404EC);
        r[0] = r[9];
        if (r[0] == 0) {   // 0C04054E: all in front
            cpu.t = true;
            r[9] = r[3];
            r[3] = kTriangleVertices;
            jump_to_subroutine(kLightVertex, 0x0C040554);
            jump_to_subroutine(kSendLitVertex, 0x0C040558);
            jump_to_subroutine(kLightVertex, 0x0C04055C);
            jump_to_subroutine(kSendLitVertex, 0x0C040560);
            jump_to_subroutine(kLightVertex, 0x0C040564);
            jump_to_subroutine(kSendLitVertex, 0x0C040568);
            r[3] = r[9];
        } else if (r[0] == 7) {   // 0C04056C: all behind
            cpu.t = true;
            for (uint32_t i = 0; i < kTriangleVertices; ++i) {
                r[0] = R32(cursor);
                cpu.t = (r[0] & 1) == 0;
                cursor += kSharedRecordBytes;
                if (!cpu.t) cursor += kRecordBytes - kSharedRecordBytes;
            }
        } else {
            cpu.t = false;   // cmp/eq #7
            r[11] = 0;
            jump_to_subroutine(kLightVertex, 0x0C0404FA);
            jump_to_subroutine(kKeepRingVertex, 0x0C0404FE);
            r[11] = 1;
            jump_to_subroutine(kLightVertex, 0x0C040502);
            jump_to_subroutine(kKeepRingVertex, 0x0C040506);
            r[11] = 2;
            jump_to_subroutine(kLightVertex, 0x0C04050A);
            jump_to_subroutine(kKeepRingVertex, 0x0C04050E);
            r[0] = r[12];
            cpu.t = (r[0] & 1) == 0;
            r[9] <<= 2;
            if (!cpu.t) jump_to_subroutine(kRingCopyColour, 0x0C04051A);
            // braf r9: the code is still 1..6 here (the stages called since do not touch r9).
            const uint32_t code = r[9] >> 2;
            if (code < 1 || code > 6) sh4_fatal("model_vc_clip_triangle_block: side code out of the table", 0x0C04051A);
            for (const Step& step : kCases[code - 1]) {
                if (step.stage == 0) break;
                cpu.t = step.stripEnd;
                if (step.slotB >= 0) r[11] = static_cast<uint32_t>(step.slotB);
                r[0] = step.slotA;
                jump_to_subroutine(step.stage, step.returnAddress);
            }
        }
        loop_back_edge(0x0C04053E);
        r[3] -= 1;
        cpu.t = r[3] == 0;
        if (cpu.t) break;
        loop_back_edge(0x0C0404E8);
    }
    r[0] = 1;
    cpu.pr = pop_word(r[15]);
    r[12] |= r[0];
    r[11] = pop_word(r[15]);
    r[10] = pop_word(r[15]);
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C03FEE0, sdk_libshinobi_body_125, game::sdk::model_vc_emit_triangle_block)
VS2_GAME_FUNCTION(0x0C040640, sdk_libshinobi_leaf_63, game::sdk::model_vc_classify_triangle)
VS2_GAME_FUNCTION(0x0C0404E0, sdk_libshinobi_pair_52, game::sdk::model_vc_clip_triangle_block)
