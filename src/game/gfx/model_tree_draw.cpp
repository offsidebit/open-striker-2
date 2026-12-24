// Drawing a model made of a tree of transformed parts (models whose table entry does not use the whole-draw path,
// see model_draw.cpp).
//
// A tree node: +0 flags (0x3E: the node has a transform, pushed before and popped after its subtree; 2 translate
// by the floats at +8, 0x20/0x10/0x08 rotate about z/y/x by the binary angles at +28/+24/+20, 4 scale the rows by
// the vector at +32), +4 the node's meshes (drawn by gfx_mtx_push_pop_block, 0 for none), +44 the first child and
// +48 the next sibling.
//
// The original is hand-written assembly. The two entries save every callee-saved register and GBR, point GBR at the
// drawing state block 0C20E180 (the mesh drawer addresses it through GBR), copy the write pointers of TA lists 0,
// 2 and 4 into it in store-queue form (0xE0000000 | offset), and walk the tree with the return address set to their
// own epilogue (0C045AF4), which copies the pointers back into the lists' words, resets the model scale and
// restores the registers. The walk (0C045A34) keeps its node in r14 and the node's flags in r13 - the mesh drawer
// does not preserve them, so they are reloaded from the stack after it - and leaves them set on return, so it is a
// register-level rewrite.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kDrawState = 0x0C20E180;        // GBR during the walk
constexpr uint32_t kStateList0 = 72, kStateList2 = 80, kStateList4 = 88;   // list write pointers, store-queue form
constexpr uint32_t kListAddresses = 0x0C20F398;    // pointer to the TA lists' write pointers (one word per list)
constexpr uint32_t kList0 = 0, kList2 = 8, kList4 = 16;
constexpr uint32_t kStoreQueueBase = 0xE0000000, kOffsetMask = 0x03FFFFFF;
constexpr uint32_t kModelScale = 0x0C20E1A8;       // float, reset to 1 after the model
constexpr uint32_t kPartial = 0x0C045CC0;          // word: 1 when drawn with a fraction
constexpr uint32_t kFraction = 0x0C045CC4;         // float: the fraction
constexpr uint32_t kFractionByte = 0x0C045CC8;     // word: the fraction times 255, truncated

constexpr uint32_t kWalk = 0x0C045A34;             // model_draw_index_saved (below)
constexpr uint32_t kEpilogue = 0x0C045AF4;         // the entries' epilogue, the walk's return address
constexpr uint32_t kMatrixPush = 0x0C0297D0;       // gfx_mtx_push(mode)
constexpr uint32_t kMatrixPop = 0x0C029780;        // gfx_mtx_pop(levels)
constexpr uint32_t kTranslate = 0x0C029F30;        // gfx_mtx_translate_xyz(fr4, fr5, fr6)
constexpr uint32_t kRotateZ = 0x0C029C10, kRotateY = 0x0C029B50, kRotateX = 0x0C0299A0;   // (u16 angle)
constexpr uint32_t kScaleRows = 0x0C029E70;        // gfx_mtx_scale_rows_by_vec3(vector)
constexpr uint32_t kDrawMeshes = 0x0C0457E0;       // gfx_mtx_push_pop_block(meshes), GBR = kDrawState

// Node flags and fields.
constexpr uint32_t kTransformBits = 0x3E, kTranslateBit = 0x02, kRotateBits = 0x38;
constexpr uint32_t kRotateZBit = 0x20, kRotateYBit = 0x10, kRotateXBit = 0x08, kScaleBit = 0x04;
constexpr uint32_t kNodeMeshes = 4, kNodeTranslation = 8, kNodeAngleX = 20, kNodeAngleY = 24, kNodeAngleZ = 28;
constexpr uint32_t kNodeScale = 32, kNodeChild = 44, kNodeSibling = 48;

uint32_t store_queue_form(uint32_t pointer) { return (pointer & kOffsetMask) | kStoreQueueBase; }

// The entries' common part: saves the registers in the original's frame layout, swaps the list pointers into the
// state block, walks the tree from `root`, then runs the epilogue (0C045AF4).
void draw_tree(uint32_t root) {
    vector_unit::require_single_moves("model tree drawing entered with FPSCR.SZ=1");
    Sh4Ctx& cpu = g_cpu;
    GuestFrame frame(52);   // fr15..fr12, r14..r8, pr, gbr (pushed in that order)
    for (uint32_t i = 0; i < 4; ++i) bus::store<uint32_t>(frame[48 - 4 * i], cpu.fr.u[15 - i]);
    for (uint32_t i = 0; i < 7; ++i) bus::store<uint32_t>(frame[32 - 4 * i], cpu.r[14 - i]);
    bus::store<uint32_t>(frame[4], cpu.pr);
    bus::store<uint32_t>(frame[0], cpu.gbr);

    const uint32_t lists = bus::load<uint32_t>(kListAddresses);
    const uint32_t list0 = store_queue_form(bus::load<uint32_t>(lists + kList0));
    const uint32_t list2 = store_queue_form(bus::load<uint32_t>(lists + kList2));
    const uint32_t list4 = store_queue_form(bus::load<uint32_t>(lists + kList4));
    cpu.gbr = kDrawState;
    bus::store<uint32_t>(kDrawState + kStateList0, list0);
    bus::store<uint32_t>(kDrawState + kStateList2, list2);
    bus::store<uint32_t>(kDrawState + kStateList4, list4);
    // The registers as the original enters the walk with them.
    cpu.r[0] = list4;
    cpu.r[1] = lists;
    cpu.r[2] = kOffsetMask;
    cpu.r[3] = list2;
    cpu.r[6] = list0;
    cpu.r[7] = kStoreQueueBase;
    cpu.r[8] = list4;
    call_game_returning_to(kEpilogue, kWalk, root);

    // The epilogue: the pointers go back into the lists' words (their top bits kept), GBR is restored, the model
    // scale reset to 1, then every saved register is popped.
    const uint32_t lists_now = bus::load<uint32_t>(kListAddresses);
    constexpr uint32_t kKeep = ~kOffsetMask;
    const uint32_t state0 = bus::load<uint32_t>(cpu.gbr + kStateList0);
    const uint32_t state4 = bus::load<uint32_t>(cpu.gbr + kStateList4);
    const uint32_t state2 = bus::load<uint32_t>(cpu.gbr + kStateList2);
    const uint32_t word0 = bus::load<uint32_t>(lists_now + kList0);
    const uint32_t word2 = bus::load<uint32_t>(lists_now + kList2);
    const uint32_t word4 = bus::load<uint32_t>(lists_now + kList4);
    cpu.gbr = bus::load<uint32_t>(frame[0]);
    bus::store<uint32_t>(lists_now + kList0, (word0 & kKeep) | (state0 & kOffsetMask));
    bus::store<uint32_t>(lists_now + kList2, (word2 & kKeep) | (state2 & kOffsetMask));
    bus::store<uint32_t>(lists_now + kList4, (word4 & kKeep) | (state4 & kOffsetMask));
    bus::store<float>(kModelScale, 1.0f);
    cpu.pr = bus::load<uint32_t>(frame[4]);
    for (uint32_t i = 0; i < 7; ++i) cpu.r[8 + i] = bus::load<uint32_t>(frame[8 + 4 * i]);
    for (uint32_t i = 0; i < 4; ++i) cpu.fr.u[12 + i] = bus::load<uint32_t>(frame[36 + 4 * i]);
}

void push(Sh4Ctx& cpu, uint32_t value) {
    cpu.r[15] -= 4;
    bus::store<uint32_t>(cpu.r[15], value);
}

}  // namespace

// model_draw_index_unit_tail (root): draws the tree at full size (0C045CC0 = 0).
void model_draw_index_unit_tail(uint32_t root) {
    bus::store<uint32_t>(kPartial, 0);
    draw_tree(root);
}

// model_draw_index_block (root, fraction): draws the tree with a fraction below 1: 0C045CC0 = 1, the fraction at
// 0C045CC4 and its 0..255 form at 0C045CC8 (left in FPUL, the product in fr0, as the original does).
void model_draw_index_block(uint32_t root, float fraction) {
    constexpr float kByteScale = 255.0f;   // 0x437F0000 in the original's literal pool
    bus::store<uint32_t>(kPartial, 1);
    bus::store<float>(kFraction, fraction);
    g_cpu.fr.f[0] = kByteScale * fraction;
    g_cpu.fpul = op_ftrc(g_cpu.fr.f[0]);
    bus::store<uint32_t>(kFractionByte, g_cpu.fpul);
    draw_tree(root);
}

// model_draw_index_saved (r4 = node; private protocol): draws a node and its siblings. For each: pushes pr and the
// flags, applies the node's transform (after a matrix push), pushes the node, draws its meshes, walks its children
// recursively, pops the matrix again, and goes on with the next sibling. Every register is set as the original
// sets it (library routine addresses in r1..r3, r13 = flags and r14 = node on return), and the routines are entered
// with `jsr` semantics, so a caller sees exactly the original's machine state.
void model_draw_index_saved(Sh4Ctx& cpu) {
    vector_unit::require_single_moves("model_draw_index_saved entered with FPSCR.SZ=1");
    for (;;) {
        cpu.r[13] = bus::load<uint32_t>(cpu.r[4]);
        cpu.r[14] = cpu.r[4];
        push(cpu, cpu.pr);
        cpu.r[0] = cpu.r[13];
        push(cpu, cpu.r[13]);
        if ((cpu.r[0] & kTransformBits) != 0) {
            cpu.r[1] = kMatrixPush;
            cpu.r[4] = 0;
            jump_to_subroutine(kMatrixPush, 0x0C045A48);
            cpu.r[0] = cpu.r[13];
            cpu.r[1] = kTranslate;
            cpu.r[4] = cpu.r[14] + kNodeTranslation;
            if ((cpu.r[0] & kTranslateBit) != 0) {
                cpu.fr.u[4] = bus::load<uint32_t>(cpu.r[4]);
                cpu.r[4] += 4;
                cpu.fr.u[5] = bus::load<uint32_t>(cpu.r[4]);
                cpu.r[4] += 4;
                cpu.fr.u[6] = bus::load<uint32_t>(cpu.r[4]);
                jump_to_subroutine(kTranslate, 0x0C045A5C);
                cpu.r[0] = cpu.r[13];
            }
            if ((cpu.r[0] & kRotateBits) != 0) {
                cpu.r[3] = kRotateZ;
                if ((cpu.r[0] & kRotateZBit) != 0) {
                    cpu.r[4] = bus::load<uint32_t>(cpu.r[14] + kNodeAngleZ);
                    jump_to_subroutine(kRotateZ, 0x0C045A6C);
                    cpu.r[0] = cpu.r[13];
                }
                cpu.r[2] = kRotateY;
                if ((cpu.r[0] & kRotateYBit) != 0) {
                    cpu.r[4] = bus::load<uint32_t>(cpu.r[14] + kNodeAngleY);
                    jump_to_subroutine(kRotateY, 0x0C045A78);
                    cpu.r[0] = cpu.r[13];
                }
                cpu.r[1] = kRotateX;
                if ((cpu.r[0] & kRotateXBit) != 0) {
                    cpu.r[4] = bus::load<uint32_t>(cpu.r[14] + kNodeAngleX);
                    jump_to_subroutine(kRotateX, 0x0C045A84);
                    cpu.r[0] = cpu.r[13];
                }
            }
            cpu.r[3] = kScaleRows;
            if ((cpu.r[0] & kScaleBit) != 0) {
                cpu.r[4] = cpu.r[14] + kNodeScale;
                jump_to_subroutine(kScaleRows, 0x0C045A92);
            }
        }
        cpu.r[4] = bus::load<uint32_t>(cpu.r[14] + kNodeMeshes);
        push(cpu, cpu.r[14]);
        if (cpu.r[4] != 0) {
            jump_to_subroutine(kDrawMeshes, 0x0C045A9E);
            cpu.r[14] = bus::load<uint32_t>(cpu.r[15]);
            cpu.r[13] = bus::load<uint32_t>(cpu.r[15] + 4);
        }
        cpu.r[4] = bus::load<uint32_t>(cpu.r[14] + kNodeChild);
        if (cpu.r[4] != 0) {
            jump_to_subroutine(kWalk, 0x0C045AAC);
            cpu.r[13] = bus::load<uint32_t>(cpu.r[15] + 4);
            cpu.r[14] = bus::load<uint32_t>(cpu.r[15]);
        }
        cpu.r[0] = cpu.r[13];
        cpu.r[1] = kMatrixPop;
        cpu.r[15] += 8;
        if ((cpu.r[0] & kTransformBits) != 0) {
            cpu.r[4] = 1;
            jump_to_subroutine(kMatrixPop, 0x0C045ABE);
        }
        cpu.r[4] = bus::load<uint32_t>(cpu.r[14] + kNodeSibling);
        cpu.pr = bus::load<uint32_t>(cpu.r[15]);
        cpu.r[15] += 4;
        cpu.t = cpu.r[4] == 0;
        if (cpu.r[4] == 0) return;
        loop_back_edge(kWalk);
    }
}

// The entries' epilogue (0C045AF4; private protocol): where the walk returns when an original entry set pr to it
// (draw_tree above runs the same steps inline, so only the entries' originals reach it - VS2_DISABLE_REWRITES, the
// checker). GBR is still the drawing state block: the list pointers go back into the lists' words (top bits kept),
// then GBR, pr, r8..r14 and fr12..fr15 are popped from the entry's frame and the model scale is reset to 1.
// Scratch registers and T end as the original leaves them.
void model_draw_epilogue(Sh4Ctx& cpu) {
    vector_unit::require_single_moves("model tree epilogue entered with FPSCR.SZ=1");
    const uint32_t lists = bus::load<uint32_t>(kListAddresses);
    const uint32_t state0 = bus::load<uint32_t>(cpu.gbr + kStateList0);
    const uint32_t state4 = bus::load<uint32_t>(cpu.gbr + kStateList4);
    const uint32_t state2 = bus::load<uint32_t>(cpu.gbr + kStateList2);
    const uint32_t word0 = bus::load<uint32_t>(lists + kList0);
    const uint32_t word2 = bus::load<uint32_t>(lists + kList2);
    const uint32_t word4 = bus::load<uint32_t>(lists + kList4);
    uint32_t sp = cpu.r[15];
    cpu.gbr = bus::load<uint32_t>(sp);
    sp += 4;
    constexpr uint32_t kKeep = ~kOffsetMask;
    cpu.r[3] = state0 & kOffsetMask;
    cpu.r[0] = state2 & kOffsetMask;
    const uint32_t list4_offset = state4 & kOffsetMask;
    cpu.r[4] = (word0 & kKeep) | cpu.r[3];
    cpu.r[5] = (word2 & kKeep) | cpu.r[0];
    cpu.r[6] = (word4 & kKeep) | list4_offset;
    bus::store<uint32_t>(lists + kList0, cpu.r[4]);
    bus::store<uint32_t>(lists + kList2, cpu.r[5]);
    bus::store<uint32_t>(lists + kList4, cpu.r[6]);
    cpu.r[1] = kModelScale;
    cpu.r[2] = kKeep;
    cpu.r[7] = kOffsetMask;
    cpu.pr = bus::load<uint32_t>(sp);
    sp += 4;
    cpu.r[0] = 0x3F800000;   // 127 << 24, shifted right once (shlr: T = the bit shifted out, 0)
    cpu.t = 0;
    bus::store<uint32_t>(kModelScale, cpu.r[0]);
    for (uint32_t i = 0; i < 7; ++i, sp += 4) cpu.r[8 + i] = bus::load<uint32_t>(sp);
    for (uint32_t i = 0; i < 4; ++i, sp += 4) cpu.fr.u[12 + i] = bus::load<uint32_t>(sp);
    cpu.r[15] = sp;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0459E0, model_draw_index_unit_tail, game::gfx::model_draw_index_unit_tail)
VS2_GAME_FUNCTION(0x0C0459A0, model_draw_index_block, game::gfx::model_draw_index_block)
VS2_GAME_FUNCTION(0x0C045A34, model_draw_index_saved, game::gfx::model_draw_index_saved)
VS2_GAME_FUNCTION(0x0C045AF4, sub_0c045af4, game::gfx::model_draw_epilogue)
