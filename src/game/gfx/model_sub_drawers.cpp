// The model drawer's sub-drawers: meshes with texture id -3 (a colour in every vertex, 0C03FB80) and -2 (bump
// mapped, 0C0406E0), and the vertex-colour sub-drawer's strip stages (0C03FDC0 unclipped, 0C040000 clipped, with its
// vertex helper 0C040260). The drawer (model_drawer.cpp) hands a mesh over with its registers: r4 = cursor on the
// mesh body, r5 = list write pointer, r6 = store-queue address, r10 / r11 = the lists' pointer table and the current
// list's offset in it, r12 = near limit (float bits; bit 0 = the mesh crosses the near plane), r15 = the drawer's
// 64-byte frame, fr0..fr3 = the face colour (when the mesh has one), fr8..fr10 = highlight vector, fr12..fr15 =
// light direction and ambient. A sub-drawer draws the mesh's blocks, stores the list pointer back and returns with
// the next mesh's PCW in r8 (its words +4.. at r4), or with T set at the end of the model.
//
// Per block it sends a 32-byte polygon header built from the header cache (0C1BED80): culling mode from the block
// flags (flipped when the frame's PCW mask is negative, mirrored geometry), then hands the vertices to a stage by the
// block's flags (0x08 independent triangles, 0x10 clipped strip) and the near-plane bit of r12 (rotcr / shll). A
// block that crosses the near plane with neither flag ends in an endless loop, as in the original.
//
// Register-level rewrites: every register the originals change is changed the same way, the scratch float registers
// included, and FPSCR.SZ is back to 0 at exit. The stages they call (shinobi_colour_*.cpp, shinobi_bump.cpp) are
// called with `jsr` semantics (jump_to_subroutine) at the original's return addresses.
#include "gfx/model_sub_drawers.h"

#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sdk/shinobi_fpu.h"

namespace vs2::game::gfx {
namespace {

using namespace sdk::shinobi;

constexpr uint32_t kHeaderCache = 0x0C1BED80;      // PCW, ISP/TSP, TSP, texture word of the mesh being drawn
constexpr uint32_t kFrameLightColour = 24;         // the drawer's frame: fade at +0, light colour at +24..+32
constexpr uint32_t kFramePcwMask = 40;             // PCW mask (negative: mirrored geometry, culling flipped)
constexpr uint32_t kBlockBytes = 32;
constexpr uint32_t kVertexBytes = 64;              // a vertex-colour TA vertex (the store queues alternate)
constexpr uint32_t kRecordBytes = 32, kSharedRecordBytes = 8;

// Block flags.
constexpr uint32_t kBlockTriangles = 0x08, kBlockClippedStrip = 0x10, kBlockGouraud = 0x40, kBlockContinues = 0x80;

// The vertex-colour sub-drawer (0C03FB80) and its stages.
constexpr uint32_t kColourHook = 0x0C18A928;          // when non-zero the sub-drawer jumps there instead
constexpr uint32_t kColourScaleConstant = 0x0C03FC80; // 1/255 (0x3B808080), loaded through mova
constexpr uint32_t kColourEmitStrip = 0x0C03FDC0;     // model_vc_emit_strip_block
constexpr uint32_t kColourEmitTriangles = 0x0C03FEE0; // model_vc_emit_triangle_block
constexpr uint32_t kColourClipStrip = 0x0C040000;     // model_vc_clip_strip_block
constexpr uint32_t kColourClipTriangles = 0x0C0404E0; // model_vc_clip_triangle_block
constexpr uint32_t kColourLightVertex = 0x0C040260;   // model_vc_light_clip_vertex
constexpr uint32_t kColourSendLit = 0x0C040320;       // model_vc_send_lit_vertex
constexpr uint32_t kColourKeepRing = 0x0C040360;      // model_vc_keep_ring_vertex
constexpr uint32_t kColourRingCopy = 0x0C040380;      // model_vc_ring_copy_colour
constexpr uint32_t kColourSendRing = 0x0C0403C0;      // model_vc_send_ring_vertex
constexpr uint32_t kColourSendNear = 0x0C040420;      // model_vc_send_near_point
constexpr uint32_t kFrameLight = 24;                  // 0C03FDC0's frame offset of the light direction + ambient
constexpr uint32_t kClipFrameLight = 36;              // 0C040260's (three more words pushed by 0C040000)

// The bump sub-drawer (0C0406E0) and its stages.
constexpr uint32_t kBumpReciprocal = 0x0C040770;      // scratch word in the routine (mova): 1 / offset colour G
constexpr uint32_t kBumpEmitStrip = 0x0C040920;       // model_bump_emit_strip
constexpr uint32_t kBumpEmitTriangles = 0x0C040A80;   // model_bump_emit_triangles
constexpr uint32_t kBumpClipStrip = 0x0C040BE0;       // model_bump_clip_strip
constexpr uint32_t kBumpClipTriangles = 0x0C040FC0;   // model_bump_clip_triangles

uint32_t sign_extend_byte(uint8_t value) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(value))); }
float int_to_float(uint32_t bits) { return static_cast<float>(static_cast<int32_t>(bits)); }

// rotcl r9: T shifted in at bit 0, bit 31 out into T.
void rotate_left_through_t(Sh4Ctx& cpu, uint32_t& reg) {
    const uint32_t carry = reg >> 31;
    reg = reg << 1 | cpu.t;
    cpu.t = carry;
}

// The block's 32-byte polygon header, shared by both sub-drawers (0C03FBE8.. / 0C040774..): r0 = the block flags,
// r3 = the PCW the caller made from the cached one, r9 at the cached ISP/TSP word, r4 on the block's vertex count.
// ISP/TSP gets the culling mode `culling` (bits 28..27) - the caller computed it with the mask's sign in T. Leaves
// r6 past the header, r5 advanced by 32, r9 past the cache, fr0..fr3 = the four words.
void send_block_header(Sh4Ctx& cpu, uint32_t culling) {
    uint32_t* const r = cpu.r;
    cpu.fpul = r[3];
    r[0] = op_shld(culling, 27);
    r[3] = 3;
    toggle_pair_moves(cpu);
    r[3] <<= 27;
    mem_pref(r[4]);
    r[3] = ~r[3];
    r[2] = pop_word(r[9]);
    r[2] &= r[3];
    cpu.fr.u[0] = cpu.fpul;
    r[2] |= r[0];
    cpu.fpul = r[2];
    r[4] -= 32;
    cpu.fr.u[1] = cpu.fpul;
    r[6] += 16;
    pop_pair(cpu, 2, r[9]);   // TSP, texture word
    push_pair(cpu, 2, r[6]);   // +8
    r[5] += kBlockBytes;
    push_pair(cpu, 0, r[6]);   // +0: PCW, ISP/TSP
    toggle_pair_moves(cpu);
    mem_pref(r[6]);
    r[6] += kBlockBytes;
}

// rotcr r12 / shll r12 around the branch on the near-plane bit: returns the bit, r12 loses it, T = the T before.
bool take_near_plane_bit(Sh4Ctx& cpu) {
    uint32_t& limit = cpu.r[12];
    const uint32_t bit = limit & 1;
    limit = (limit >> 1) | (cpu.t << 31);
    cpu.t = bit;
    const bool crosses = cpu.t;
    cpu.t = limit >> 31;
    limit <<= 1;
    return crosses;
}

// The stage for one block (0C03FC40.. / 0C0407BA..) by the flags in r0 and the near-plane bit; crossing blocks
// get the flat-shading flag (no Gouraud bit) in bit 0 of r12 (addc). The two stage pairs and their return
// addresses differ per sub-drawer.
struct BlockStages {
    uint32_t strip, triangles, clipStrip, clipTriangles;
    uint32_t stripReturn, trianglesReturn, clipStripReturn, clipTrianglesReturn;
    uint32_t hangLoop;
};
constexpr BlockStages kColourStages{kColourEmitStrip, kColourEmitTriangles, kColourClipStrip, kColourClipTriangles,
                                    0x0C03FC58, 0x0C03FC50, 0x0C03FC6C, 0x0C03FC76, 0x0C03FC7C};
constexpr BlockStages kBumpStages{kBumpEmitStrip, kBumpEmitTriangles, kBumpClipStrip, kBumpClipTriangles,
                                  0x0C0407D2, 0x0C0407CA, 0x0C0407E8, 0x0C0407F2, 0x0C0407F8};

void draw_block_vertices(Sh4Ctx& cpu, const BlockStages& stages) {
    uint32_t* const r = cpu.r;
    const bool crosses = take_near_plane_bit(cpu);
    r[0] = r[1];   // (mov r1,r0 sits between rotcr and the branch; T is not touched)
    if (!crosses) {
        cpu.t = (r[0] & kBlockTriangles) == 0;
        if (cpu.t)
            jump_to_subroutine(stages.strip, stages.stripReturn);
        else
            jump_to_subroutine(stages.triangles, stages.trianglesReturn);
        return;
    }
    r[1] = 0;
    cpu.t = (r[0] & kBlockGouraud) == 0;
    const uint64_t sum = static_cast<uint64_t>(r[12]) + r[1] + cpu.t;   // addc r1,r12
    r[12] = static_cast<uint32_t>(sum);
    cpu.t = static_cast<uint32_t>(sum >> 32);
    cpu.t = (r[0] & kBlockClippedStrip) == 0;
    const bool clippedStrip = !cpu.t;
    cpu.t = (r[0] & kBlockTriangles) == 0;
    if (clippedStrip) {
        jump_to_subroutine(stages.clipStrip, stages.clipStripReturn);
        return;
    }
    if (!cpu.t) {
        jump_to_subroutine(stages.clipTriangles, stages.clipTrianglesReturn);
        return;
    }
    // Neither flag: the original spins here for ever.
    for (;;) loop_back_edge(stages.hangLoop);
}

// --- 0C040000's helpers ------------------------------------------------------------------------------------------

// Steps r4 back over one vertex record (add #-8; a whole record when the word before is one's last word, bit 0).
void step_back_record(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[4] -= kSharedRecordBytes;
    r[0] = R32(r[4] + 4);
    cpu.t = (r[0] & 1) == 0;
    if (!cpu.t) r[4] -= kRecordBytes - kSharedRecordBytes;
}

// Steps r4 forward over one vertex record.
void step_forward_record(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[0] = R32(r[4]);
    cpu.t = (r[0] & 1) == 0;
    r[4] += kSharedRecordBytes;
    if (!cpu.t) r[4] += kRecordBytes - kSharedRecordBytes;
}

}  // namespace

// 0C03FB80: draws a mesh whose vertices carry their own ARGB colour. With the hook word at 0C18A928 set it jumps
// there after pushing fr15..fr12. Otherwise fr12..fr15 become the frame's fade and light colour (+0, +24, +28,
// +32) times 1/255, fr8..fr11, pr and the header cache address are pushed, and every block gets its header (Gouraud
// from the block flags, colour type forced to floating) and its stage. A block word <= 0 ends the mesh.
ExitsThroughPc model_subdrawer_vertex_colour(Sh4Ctx& cpu) {
    require_single_moves(cpu, "model_subdrawer_vertex_colour entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t& sp = r[15];
    r[2] = kColourHook;
    r[0] = kColourScaleConstant;
    r[2] = R32(r[2]);
    r[1] = sp;   // the drawer's frame
    cpu.fr.u[0] = R32(r[0]);
    r[0] = r[2];
    push_single(cpu, 15, sp);
    cpu.t = r[0] == 0;
    push_single(cpu, 14, sp);
    push_single(cpu, 13, sp);
    if (!cpu.t) {
        push_single(cpu, 12, sp);
        jump_game(r[0]);
        return {};
    }
    push_single(cpu, 12, sp);
    r[0] = 0;
    cpu.fr.u[12] = R32(r[1] + r[0]);   // fade
    r[0] = kFrameLightColour;
    cpu.fr.u[13] = R32(r[1] + r[0]);
    r[0] = kFrameLightColour + 4;
    cpu.fr.u[14] = R32(r[1] + r[0]);
    r[0] = kFrameLightColour + 8;
    cpu.fr.u[15] = R32(r[1] + r[0]);
    push_single(cpu, 11, sp);
    f[12] *= f[0];
    push_single(cpu, 10, sp);
    f[13] *= f[0];
    push_single(cpu, 9, sp);
    f[14] *= f[0];
    push_single(cpu, 8, sp);
    f[15] *= f[0];
    push_word(cpu.pr, sp);
    r[0] = kHeaderCache;
    push_word(r[0], sp);   // read back into r9 for every block
    r[0] = pop_word(r[4]);
    for (;;) {   // 0C03FBC2
        cpu.t = static_cast<int32_t>(r[0]) > 0;
        r[9] = R32(sp);
        const bool block = cpu.t;
        cpu.t = static_cast<int32_t>(r[0]) >= 0;
        if (!block) {   // end of the mesh (T: end of the model)
            r[8] = r[0];
            r[0] = r[11];
            W32(r[10] + r[0], r[5]);
            sp += 4;
            cpu.pr = pop_word(sp);
            for (int n = 8; n <= 15; ++n) pop_single(cpu, n, sp);
            cpu.pc = cpu.pr;
            return {};
        }
        // The PCW: Gouraud from the block, colour type 1 (floating colour).
        r[1] = r[0];
        r[2] = static_cast<uint32_t>(-5);
        r[3] = pop_word(r[9]);
        r[0] &= kBlockGouraud;
        r[0] = op_shld(r[0], r[2]);
        r[2] = static_cast<uint32_t>(-3);
        r[3] &= r[2];
        r[3] |= r[0];
        r[4] += 32;
        r[2] = static_cast<uint32_t>(-33);
        r[3] &= r[2];
        r[2] = 16;
        r[3] |= r[2];
        r[0] = r[1];
        r[2] = sp;
        r[2] += 40;
        r[2] = R32(r[2] + kFramePcwMask);
        cpu.t = static_cast<int32_t>(r[2]) >= 0;
        r[2] = 27;
        r[0] &= 3;
        if (!cpu.t) r[0] ^= 1;
        send_block_header(cpu, r[0]);
        draw_block_vertices(cpu, kColourStages);
        r[0] = pop_word(r[4]);
        loop_back_edge(0x0C03FBC2);
    }
}

// 0C03FDC0: sends a strip block that does not cross the near plane (count at r4) and the strips chained to it
// (flag 0x80) as 64-byte vertices {PCW, x, y, 1/w, u, v, -, -, alpha, red, green, blue, empty offset colour}. A
// vertex whose lit flag (byte 15) is positive is lit: ambient + max(0, light . normal) / 127 scales its red, green
// and blue; then alpha, red, green and blue are scaled by fr15, fr14, fr13 and fr12. The light direction and
// ambient are the drawer's fr12..fr15 the sub-drawer saved at r15 + 24.
void model_vc_emit_strip_block(Sh4Ctx& cpu) {
    require_single_moves(cpu, "model_vc_emit_strip_block entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t& cursor = r[4];
    uint32_t& queue = r[6];
    uint32_t& record = r[14];
    r[3] = pop_word(cursor);   // vertex count
    queue += 32;
    toggle_pair_moves(cpu);
    for (;;) {   // 0C03FDC6: a strip
        r[0] = R32(cursor);
        cpu.t = (r[0] & 1) == 0;
        record = cursor;
        cursor += kRecordBytes;
        if (cpu.t) {   // shared record
            record = R32(record + 4);
            cursor += static_cast<uint32_t>(-24);
            record += cursor;
        }
        for (;;) {   // 0C03FDD6: one vertex
            pop_pair(cpu, 4, record);   // x, y
            load_pair(cpu, 6, record);   // z, normal word
            r[1] = record;
            cpu.fr.u[7] = kOneBits;
            r[1] += 16;   // u, v
            r[0] = sign_extend_byte(R8(record + 7));   // lit flag
            r[8] = R32(record + 8);   // ARGB
            cpu.t = static_cast<int32_t>(r[0]) > 0;
            r[0] = r[8] & 0xFF;
            op_ftrv(&cpu, 1);
            if (cpu.t) {
                r[2] = R32(record + 4);   // normal bytes
                r[0] = sign_extend_byte(static_cast<uint8_t>(r[2]));
                r[2] >>= 8;
                cpu.fpul = r[0];
                r[0] = sign_extend_byte(static_cast<uint8_t>(r[2]));
                f[1] = int_to_float(cpu.fpul);
                r[2] >>= 8;
                cpu.fpul = r[0];
                r[0] = sign_extend_byte(static_cast<uint8_t>(r[2]));
                f[0] = int_to_float(cpu.fpul);
                cpu.fpul = r[0];
                f[2] = int_to_float(cpu.fpul);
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
            // 0C03FE38: the colour bytes as floats, 1/w, then the vertex.
            const bool lit = cpu.t;
            cursor += 32;
            cpu.fpul = r[0];
            r[8] >>= 8;
            r[0] = r[8] & 0xFF;
            mem_pref(cursor);
            r[8] >>= 8;
            f[11] = int_to_float(cpu.fpul);   // blue
            cursor -= 32;
            cpu.fr.u[7] = kOneBits;
            f[7] /= f[4];
            cpu.fpul = r[0];
            f[10] = int_to_float(cpu.fpul);   // green
            r[0] = r[8] & 0xFF;
            cpu.fpul = r[0];
            r[8] >>= 8;
            f[9] = int_to_float(cpu.fpul);   // red
            cpu.fpul = r[8];
            queue += static_cast<uint32_t>(-8);
            f[8] = int_to_float(cpu.fpul);   // alpha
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
            if (!cpu.t) r[0] = queue;   // PCW: the queue address, or 0xFFFFFFFF for the strip's last vertex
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
            if (cpu.t) break;   // the strip's last vertex
            cpu.t = (r[0] & 1) == 0;
            queue += kVertexBytes;
            cursor += 4;
            if (!cpu.t) {   // a whole record: it is the vertex
                record = cursor;
                cursor += 24;
                record += static_cast<uint32_t>(-8);
            }
            loop_back_edge(0x0C03FDD6);
        }
        // 0C03FEB4: r0 is the word after the strip: a chained strip's flags and count follow.
        queue += kVertexBytes;
        cpu.t = static_cast<int32_t>(r[0]) > 0;
        const bool positive = cpu.t;
        cpu.t = (r[0] & kBlockContinues) == 0;
        if (positive) {
            const bool continues = !cpu.t;
            r[3] = pop_word(cursor);
            if (continues) {
                loop_back_edge(0x0C03FDC6);
                continue;
            }
            cursor += static_cast<uint32_t>(-4);
        }
        toggle_pair_moves(cpu);
        cursor += static_cast<uint32_t>(-4);
        queue += static_cast<uint32_t>(-32);
        return;
    }
}

// 0C040000: sends a strip block that crosses the near plane (count at r4), and the strips chained to it. Vertices
// in front are lit (0C040260) and sent as they come; behind the plane they are only transformed until one comes
// back in front. At every change of side the current vertex and the two before it are lit again into the ring
// (slots by vertex number r11), the colour is copied back for flat blocks (bit 0 of r12), and by the sides of those
// three (r9: bit 0 = newest) the strip is continued with ring vertices and the points where the edges meet the near
// plane. Sets bit 0 of r12 at the end; r10 and r11 are saved on the stack and restored.
void model_vc_clip_strip_block(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    uint32_t& cursor = r[4];
    uint32_t& slot = r[11];
    uint32_t& sides = r[9];
    const auto light = [](uint32_t returnAddress) { jump_to_subroutine(kColourLightVertex, returnAddress); };
    const auto send_lit = [](uint32_t returnAddress) { jump_to_subroutine(kColourSendLit, returnAddress); };
    const auto keep = [](uint32_t returnAddress) { jump_to_subroutine(kColourKeepRing, returnAddress); };
    const auto copy_colour = [](uint32_t returnAddress) { jump_to_subroutine(kColourRingCopy, returnAddress); };
    const auto send_ring = [](uint32_t returnAddress) { jump_to_subroutine(kColourSendRing, returnAddress); };
    const auto send_near = [](uint32_t returnAddress) { jump_to_subroutine(kColourSendNear, returnAddress); };
    const auto count_down = [&cpu, r] {   // dt r3
        r[3] -= 1;
        cpu.t = r[3] == 0;
    };

    push_word(r[10], r[15]);
    push_word(r[11], r[15]);
    push_word(cpu.pr, r[15]);
    r[3] = pop_word(cursor);

    // The original's labels.
    enum class At { BlockStart, FrontLoop, FirstBehind, BehindLoop, BlockEnd, FrontThenBehind, BehindThenFront,
                    BackInFront, SideChange, NextVertex, Dispatch, CaseNearRingNear, CaseRingNearRing,
                    CaseNearOnlyBehind, CaseNearRingRing, CaseNear, CaseNearNearRing };
    // The end of most cases: T (the strip countdown reached zero, as the stage left it) closes the block.
    const auto after_case = [&cpu] {
        if (!cpu.t) {
            loop_back_edge(0x0C04016C);
            return At::NextVertex;
        }
        loop_back_edge(0x0C040082);
        return At::BlockEnd;
    };
    At at = At::BlockStart;
    for (;;) {
        switch (at) {
        case At::BlockStart: {   // 0C040008
            slot = 0;
            sides = 0;
            light(0x0C04000E);
            bool behind = cpu.t;
            rotate_left_through_t(cpu, sides);
            if (behind) {
                at = At::FirstBehind;
                break;
            }
            slot += 1;
            send_lit(0x0C040016);
            light(0x0C04001A);
            behind = cpu.t;
            rotate_left_through_t(cpu, sides);
            if (behind) {
                at = At::FrontThenBehind;
                break;
            }
            slot += 1;
            send_lit(0x0C040022);
            at = At::FrontLoop;
            break;
        }
        case At::FrontLoop: {   // 0C040022
            light(0x0C040026);
            const bool behind = cpu.t;
            rotate_left_through_t(cpu, sides);
            if (behind) {
                at = At::SideChange;
                break;
            }
            slot += 1;
            send_lit(0x0C04002E);
            if (!cpu.t) {
                loop_back_edge(0x0C040022);
                break;
            }
            at = At::BlockEnd;
            break;
        }
        case At::FirstBehind: {   // 0C040034
            count_down();
            slot += 1;
            count_down();
            light(0x0C04003C);
            const bool behind = cpu.t;
            rotate_left_through_t(cpu, sides);
            at = behind ? At::BehindLoop : At::BehindThenFront;
            break;
        }
        case At::BehindLoop: {   // 0C040040: transformed only, until a vertex is in front
            r[0] = R32(cursor);
            r[14] = cursor;
            cpu.t = (r[0] & 1) == 0;
            cursor += kRecordBytes;
            cpu.fr.u[7] = kOneBits;
            if (cpu.t) {   // shared record
                cursor += static_cast<uint32_t>(-24);
                r[14] = R32(r[14] + 4);
                r[14] += cursor;
            }
            pop_single(cpu, 4, r[14]);
            pop_single(cpu, 5, r[14]);
            pop_single(cpu, 6, r[14]);
            r[1] = 32;
            r[0] = R32(cursor);
            cursor += 32;
            cpu.t = (r[0] & 1) == 0;
            op_ftrv(&cpu, 1);
            mem_pref(cursor);
            cursor -= 32;
            r[14] = cursor;
            if (cpu.t) {
                r[1] = 8;
                r[14] = R32(r[14] + 4);
                r[14] += 8;
                r[14] += cursor;
            }
            cpu.fpul = cpu.fr.u[7];   // depth
            r[0] = cpu.fpul;
            cpu.t = r[12] > r[0];
            slot += 1;
            const bool behind = cpu.t;
            rotate_left_through_t(cpu, sides);
            if (!behind) {
                at = At::BackInFront;
                break;
            }
            count_down();
            if (!cpu.t) {
                loop_back_edge(0x0C040040);
                break;
            }
            at = At::BlockEnd;
            break;
        }
        case At::BlockEnd: {   // 0C040082: a chained strip (flag 0x80) continues, anything else ends the block
            r[0] = pop_word(cursor);
            cpu.t = static_cast<int32_t>(r[0]) > 0;
            const bool positive = cpu.t;
            cpu.t = (r[0] & kBlockContinues) == 0;
            if (positive) {
                const bool continues = !cpu.t;
                r[3] = pop_word(cursor);
                if (continues) {
                    loop_back_edge(0x0C040008);
                    at = At::BlockStart;
                    break;
                }
                cursor += static_cast<uint32_t>(-4);
            }
            cpu.pr = pop_word(r[15]);
            r[0] = 1;
            r[11] = pop_word(r[15]);
            cursor += static_cast<uint32_t>(-4);
            r[10] = pop_word(r[15]);
            r[12] |= r[0];
            return;
        }
        case At::FrontThenBehind: {   // 0C04009E: the first vertex in front, the second behind
            count_down();
            keep(0x0C0400A2);
            step_back_record(cpu);
            step_back_record(cpu);
            light(0x0C0400BA);
            slot = 0;
            keep(0x0C0400BE);
            slot = 1;
            cpu.t = false;
            r[0] = 0;
            send_near(0x0C0400C6);
            step_forward_record(cpu);
            at = At::NextVertex;
            break;
        }
        case At::BehindThenFront: {   // 0C0400D4: the first vertex behind, the second in front
            slot = 1;
            keep(0x0C0400D8);
            step_back_record(cpu);
            step_back_record(cpu);
            light(0x0C0400F0);
            slot = 0;
            keep(0x0C0400F4);
            slot = 1;
            cpu.t = false;
            r[0] = 0;
            send_near(0x0C0400FC);
            cpu.t = false;
            r[0] = 1;
            send_ring(0x0C040102);
            step_forward_record(cpu);
            at = At::NextVertex;
            break;
        }
        case At::BackInFront: {   // 0C040110: relight the vertex just found in front
            step_back_record(cpu);
            light(0x0C04011E);
            at = At::SideChange;
            break;
        }
        case At::SideChange: {   // 0C04011E: the vertex and the two before it into the ring
            keep(0x0C040122);
            step_back_record(cpu);
            step_back_record(cpu);
            step_back_record(cpu);
            light(0x0C040144);
            slot += static_cast<uint32_t>(-2);
            keep(0x0C040148);
            light(0x0C04014C);
            slot += 1;
            keep(0x0C040150);
            step_forward_record(cpu);
            r[0] = r[12];
            slot += 1;
            cpu.t = (r[0] & 1) == 0;
            const bool gouraud = cpu.t;
            r[0] = sides;
            if (!gouraud) {
                copy_colour(0x0C040168);
                r[0] = sides;
            }
            at = At::Dispatch;
            break;
        }
        case At::NextVertex: {   // 0C04016C
            slot += 1;
            light(0x0C040170);
            rotate_left_through_t(cpu, sides);
            keep(0x0C040174);
            r[0] = r[12];
            cpu.t = (r[0] & 1) == 0;
            const bool gouraud = cpu.t;
            r[0] = sides;
            if (!gouraud) {
                copy_colour(0x0C040180);
                r[0] = sides;
            }
            at = At::Dispatch;
            break;
        }
        case At::Dispatch: {   // 0C040182: braf by the sides of the last three vertices (bit 0 = newest, behind)
            r[0] &= 7;
            r[0] <<= 2;
            switch (r[0] >> 2) {
            case 2: at = At::CaseRingNearRing; break;
            case 3: at = At::CaseNearOnlyBehind; break;
            case 4: at = At::CaseNearRingRing; break;
            case 5: at = At::CaseNear; break;
            case 6: at = At::CaseNearNearRing; break;
            default: at = At::CaseNearRingNear; break;   // 0, 1 and 7 (the table's nops run into 0C0401AA)
            }
            break;
        }
        case At::CaseNearRingNear: {   // 0C0401AA
            r[0] = slot;
            cpu.t = false;
            r[0] += static_cast<uint32_t>(-2);
            send_near(0x0C0401B2);
            r[0] = slot;
            cpu.t = false;
            r[0] += static_cast<uint32_t>(-1);
            send_ring(0x0C0401BA);
            r[0] = slot;
            count_down();
            r[0] += static_cast<uint32_t>(-1);
            send_near(0x0C0401C2);
            at = after_case();
            break;
        }
        case At::CaseRingNearRing: {   // 0C0401C8
            cpu.t = false;
            r[0] = slot;
            send_ring(0x0C0401CE);
            r[0] = slot;
            cpu.t = false;
            r[0] += static_cast<uint32_t>(-1);
            send_near(0x0C0401D6);
            count_down();
            r[0] = slot;
            send_ring(0x0C0401DC);
            at = after_case();
            break;
        }
        case At::CaseNearOnlyBehind: {   // 0C0401E2: the strip goes behind the plane
            r[0] = slot;
            cpu.t = true;
            r[0] += static_cast<uint32_t>(-2);
            send_near(0x0C0401EA);
            count_down();
            if (cpu.t) {
                loop_back_edge(0x0C040082);
                at = At::BlockEnd;
                break;
            }
            loop_back_edge(0x0C040040);
            at = At::BehindLoop;
            break;
        }
        case At::CaseNearRingRing: {   // 0C0401F2: the strip comes back in front
            r[0] = slot;
            cpu.t = false;
            r[0] += static_cast<uint32_t>(-2);
            send_near(0x0C0401FA);
            r[0] = slot;
            cpu.t = false;
            r[0] += static_cast<uint32_t>(-1);
            send_ring(0x0C040202);
            count_down();
            r[0] = slot;
            send_ring(0x0C040208);
            if (!cpu.t) {
                slot += 1;
                loop_back_edge(0x0C040022);
                at = At::FrontLoop;
                break;
            }
            loop_back_edge(0x0C040082);
            at = At::BlockEnd;
            break;
        }
        case At::CaseNear: {   // 0C040212
            r[0] = slot;
            count_down();
            r[0] += static_cast<uint32_t>(-1);
            send_near(0x0C04021A);
            at = after_case();
            break;
        }
        case At::CaseNearNearRing: {   // 0C040220
            r[0] = slot;
            cpu.t = (r[0] & 1) == 0;
            if (!cpu.t) {
                r[0] = slot;
                cpu.t = false;
                r[0] += static_cast<uint32_t>(-1);
                send_near(0x0C04022E);
            }
            r[0] = slot;
            cpu.t = false;
            r[0] += static_cast<uint32_t>(-2);
            send_near(0x0C040236);
            r[0] = slot;
            cpu.t = false;
            r[0] += static_cast<uint32_t>(-1);
            send_near(0x0C04023E);
            count_down();
            r[0] = slot;
            send_ring(0x0C040244);
            at = after_case();
            break;
        }
        }
    }
}

// 0C040260: transforms the vertex at r4 (r4 past its record) and, when its lit flag byte is positive, lights it:
// fr2 = ambient + max(0, light . normal) / 127 (light direction and ambient at r15 + 36, inside its callers'
// frames). Its colour bytes become fr8..fr11 (alpha, red, green, blue) times fr12..fr15 and, lit, red, green and
// blue times fr2. Leaves the depth (bits) in fr4 and r0, x and y in fr5 / fr6, 1/w in fr7 and fr1, u and v at r1,
// and T = behind the near plane (r12's bits above the depth's).
void model_vc_light_clip_vertex(Sh4Ctx& cpu) {
    require_single_moves(cpu, "model_vc_light_clip_vertex entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t& cursor = r[4];
    uint32_t& record = r[14];
    r[0] = R32(cursor);
    cpu.t = (r[0] & 1) == 0;
    record = cursor;
    cursor += kRecordBytes;
    if (cpu.t) {   // shared record
        record = R32(record + 4);
        cursor += static_cast<uint32_t>(-24);
        record += cursor;
    }
    pop_single(cpu, 4, record);
    pop_single(cpu, 5, record);
    cpu.fr.u[6] = R32(record);
    r[1] = record;
    cpu.fr.u[7] = kOneBits;
    r[0] = sign_extend_byte(R8(record + 7));   // lit flag
    r[1] += 16;   // u, v
    r[8] = R32(record + 8);   // ARGB
    cpu.t = static_cast<int32_t>(r[0]) > 0;
    r[0] = r[8] & 0xFF;
    op_ftrv(&cpu, 1);
    if (cpu.t) {
        r[2] = R32(record + 4);   // normal bytes
        r[0] = sign_extend_byte(static_cast<uint8_t>(r[2]));
        r[2] >>= 8;
        cpu.fpul = r[0];
        r[0] = sign_extend_byte(static_cast<uint8_t>(r[2]));
        f[1] = int_to_float(cpu.fpul);
        r[2] >>= 8;
        cpu.fpul = r[0];
        r[0] = sign_extend_byte(static_cast<uint8_t>(r[2]));
        f[0] = int_to_float(cpu.fpul);
        cpu.fpul = r[0];
        f[2] = int_to_float(cpu.fpul);
        cpu.fr.u[3] = kZeroBits;
        r[2] = r[15];
        r[2] += kClipFrameLight;
        pop_single(cpu, 8, r[2]);
        r[0] = 60;
        pop_single(cpu, 9, r[2]);
        r[0] <<= 8;
        pop_single(cpu, 10, r[2]);
        r[0] |= 1;
        op_fipr(&cpu, 0, 2);   // fr3 = light . normal
        r[0] <<= 8;
        pop_single(cpu, 2, r[2]);   // ambient
        r[0] |= 2;
        cpu.fr.u[0] = kZeroBits;
        r[0] <<= 8;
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
    // 0C0402D0
    cpu.fr.u[1] = kOneBits;
    cpu.fpul = r[0];
    r[8] >>= 8;
    r[0] = r[8] & 0xFF;
    r[8] >>= 8;
    f[1] /= f[4];   // 1/w
    f[11] = int_to_float(cpu.fpul);   // blue
    cpu.fpul = r[0];
    f[10] = int_to_float(cpu.fpul);   // green
    r[0] = r[8] & 0xFF;
    cpu.fpul = r[0];
    r[8] >>= 8;
    f[9] = int_to_float(cpu.fpul);   // red
    cpu.fpul = r[8];
    f[8] = int_to_float(cpu.fpul);   // alpha
    cpu.fpul = cpu.fr.u[7];   // depth
    f[11] *= f[15];
    r[0] = cpu.fpul;
    f[10] *= f[14];
    cpu.fr.u[4] = cpu.fpul;
    const bool lit = cpu.t;
    f[9] *= f[13];
    if (lit) {
        f[9] *= f[2];
        f[10] *= f[2];
        f[11] *= f[2];
    }
    cpu.t = r[12] > r[0];   // behind the near plane
    f[8] *= f[12];
    cpu.fr.u[7] = cpu.fr.u[1];
}

// 0C0406E0: draws a bump-mapped mesh. The face colour fr0..fr3 times 255 becomes the base colour ARGB in r8 and
// the face offset colour's alpha and red (+60, +64) times 255 the K1 / k bytes of r13; the light fr12..fr14 is
// multiplied by the offset colour's green (+68) and divided back (times its reciprocal, kept in the routine's
// scratch word 0C040770) at the end. fr8..fr10, fr15, r13 and pr are pushed. Every block gets its header (colour
// type bits cleared) and its stage (shinobi_bump.cpp). A block word <= 0 ends the mesh.
void model_subdrawer_bump(Sh4Ctx& cpu) {
    require_single_moves(cpu, "model_subdrawer_bump entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t& sp = r[15];
    r[0] = 67;
    r[0] <<= 8;
    r[0] |= 0x7F;
    r[0] <<= 16;   // 0x437F0000 = 255.0
    cpu.fpul = r[0];
    cpu.fr.u[7] = cpu.fpul;
    f[0] *= f[7];
    r[4] += static_cast<uint32_t>(-20);   // the mesh's face offset colour (+60)
    f[1] *= f[7];
    pop_single(cpu, 4, r[4]);
    f[2] *= f[7];
    pop_single(cpu, 5, r[4]);
    f[3] *= f[7];
    pop_single(cpu, 6, r[4]);
    cpu.fpul = op_ftrc(f[0]);
    r[0] = cpu.fpul;
    r[4] += 8;
    cpu.fr.u[0] = kOneBits;
    cpu.fpul = op_ftrc(f[1]);
    r[1] = cpu.fpul;
    cpu.fpul = op_ftrc(f[2]);
    r[2] = cpu.fpul;
    cpu.fpul = op_ftrc(f[3]);
    r[8] = cpu.fpul;
    f[0] /= f[6];
    r[0] <<= 8;
    r[1] |= r[0];
    r[1] <<= 16;
    r[2] <<= 8;
    r[8] |= r[2];
    r[8] |= r[1];   // base colour
    push_single(cpu, 15, sp);
    push_single(cpu, 10, sp);
    push_single(cpu, 9, sp);
    f[12] *= f[6];
    push_single(cpu, 8, sp);
    f[13] *= f[6];
    push_word(r[13], sp);
    r[0] = kBumpReciprocal;
    f[14] *= f[6];
    push_word(cpu.pr, sp);
    W32(r[0], cpu.fr.u[0]);
    f[5] *= f[7];
    f[4] *= f[7];
    cpu.fpul = op_ftrc(f[5]);
    r[0] = cpu.fpul;
    cpu.fpul = op_ftrc(f[4]);
    r[0] <<= 16;
    r[13] = cpu.fpul;
    r[0] <<= 8;
    r[13] |= r[0];   // K1 (top byte) and k (low byte)
    r[0] = pop_word(r[4]);
    for (;;) {   // 0C040748
        cpu.t = static_cast<int32_t>(r[0]) > 0;
        r[9] = kHeaderCache;
        const bool block = cpu.t;
        cpu.t = static_cast<int32_t>(r[0]) >= 0;
        if (!block) {   // end of the mesh (T: end of the model)
            r[8] = r[0];
            r[0] = r[11];
            W32(r[10] + r[0], r[5]);
            r[0] = kBumpReciprocal;
            cpu.pr = pop_word(sp);
            cpu.fr.u[0] = R32(r[0]);
            r[13] = pop_word(sp);
            f[12] *= f[0];
            pop_single(cpu, 8, sp);
            f[13] *= f[0];
            pop_single(cpu, 9, sp);
            f[14] *= f[0];
            pop_single(cpu, 10, sp);
            pop_single(cpu, 15, sp);
            return;
        }
        // The PCW without the colour type bits; the culling mode from the block flags. With a non-negative PCW
        // mask the whole flags word is shifted into place (bits 2..4 of the flags land on ISP/TSP bits 29..31).
        r[1] = r[0];
        r[3] = pop_word(r[9]);
        r[4] += 32;
        r[2] = static_cast<uint32_t>(-49);
        r[3] &= r[2];
        r[2] = sp;
        r[2] += 24;
        r[2] = R32(r[2] + kFramePcwMask);
        cpu.t = static_cast<int32_t>(r[2]) >= 0;
        r[2] = 27;
        if (!cpu.t) {
            r[0] &= 3;
            r[0] ^= 1;
        }
        send_block_header(cpu, r[0]);
        draw_block_vertices(cpu, kBumpStages);
        r[0] = pop_word(r[4]);
        loop_back_edge(0x0C040748);
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C03FB80, model_subdrawer_vertex_colour, game::gfx::model_subdrawer_vertex_colour)
VS2_GAME_FUNCTION(0x0C03FDC0, model_vc_emit_strip_block, game::gfx::model_vc_emit_strip_block)
VS2_GAME_FUNCTION(0x0C040000, model_vc_clip_strip_block, game::gfx::model_vc_clip_strip_block)
VS2_GAME_FUNCTION(0x0C040260, model_vc_light_clip_vertex, game::gfx::model_vc_light_clip_vertex)
VS2_GAME_FUNCTION(0x0C0406E0, model_subdrawer_bump, game::gfx::model_subdrawer_bump)
