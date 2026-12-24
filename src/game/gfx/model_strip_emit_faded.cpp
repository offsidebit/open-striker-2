// Four strip command handlers of the model mesh drawer's second command table (0C045B60 + 0x80: entries 17..20 and
// their repeats): the same hand-written SH-4 strip walker as gfx_model_emit_dispatch / gfx_model_emit_block_run
// (model_strip_emit.cpp) - cull each triangle of a mesh's triangle strips (behind the near plane, facing away) and
// hand the visible runs to a vertex emitter that writes TA vertices through the store queue at r12 - with the leaf
// table chosen by the word at 0C045CC0 instead of 0C045CEC, and their own strip record layouts, MACL set-up, leaf
// tables and vertex emitters. Private register protocol (r4 = command, returned advanced; r10 = the near-plane
// word; r13 = the transformed vertices, 16 bytes each: x, y, the clip word, 1/w; r12 = the store-queue write
// pointer, stored back through r3_bank; MACH = a table of three leaves) and pair moves (`fschg`) inside the loops,
// so a register-level rewrite: the same register moves in the same order, FPSCR.SZ flipped where the original flips
// it. Entered with FPSCR.SZ = 0 (checked).
//
// The template is a copy of model_strip_emit.cpp's, with three more knobs (MACL set-up, the strip-end shift and the
// leaf-select word); the two can be merged.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kUvOut = 0x0C20E1B8;        // pointer: the per-vertex word list
constexpr uint32_t kLeafSelect = 0x0C045CC0;   // word: 0 = the first leaf table, else the second
constexpr uint32_t kEndOfStrip = 0xFFFFFFFFu;  // first word of the 32-byte store-queue block that closes a run

// What MACL gets at the start: the word list itself (*0C20E1B8), or nothing (the leaves use MACL as scratch).
enum class Macl { WordList, Untouched };

struct StripEmitter {
    uint32_t headerStride;      // bytes from a strip's header to its first index after the first one
    uint32_t vertexStride;      // bytes per index
    uint32_t firstLeaves;       // MACH when 0C045CC0 is 0 ...
    uint32_t secondLeaves;      // ... and when it is not
    uint32_t vertexEmitter;     // emits a triangle with clipped vertices (r4 = their bits, or 1: a new strip)
    Macl macl;
    bool shiftBeforeStripEnd;   // the two-index strip test's `shll2 r0` sits in its branch's delay slot
    bool compareInDelaySlot;    // the cull loop's `cmp/eq #0,r0` sits in its branch's delay slot
    // jsr return addresses (the instruction after each jsr's delay slot)
    uint32_t afterLeaf0, afterLeaf1, afterLeaf2, afterLeaf2InLoop, afterRunEmit, afterNewStripEmit;
    // loop heads (RC_CHECK_L resume addresses)
    uint32_t stripEnd, cullLoop, emitLoop, runLoop, stripLoop;
};

// gfx_model_emit_block_fog (0C047980): 8-byte strip headers, 6-byte index records.
constexpr StripEmitter kFogEmitter{8, 6, 0x0C047B58, 0x0C047B64, 0x0C041868, Macl::WordList, true, true,
                                   0x0C047A84, 0x0C047A8C, 0x0C047A94, 0x0C047AFC, 0x0C047B08, 0x0C047B1A,
                                   0x0C0479B8, 0x0C047A18, 0x0C047A98, 0x0C047A14, 0x0C0479C0};
// gfx_model_emit_block_span (0C047D60): 4-byte strip headers, 2-byte index records.
constexpr StripEmitter kSpanEmitter{4, 2, 0x0C047F3C, 0x0C047F48, 0x0C041ED0, Macl::WordList, false, false,
                                    0x0C047E68, 0x0C047E70, 0x0C047E78, 0x0C047EE0, 0x0C047EEC, 0x0C047EFE,
                                    0x0C047D98, 0x0C047DFA, 0x0C047E7C, 0x0C047DF6, 0x0C047DA0};
// gfx_model_emit_block_quad (0C048160): 8-byte strip headers, 6-byte index records; MACL left alone.
constexpr StripEmitter kQuadEmitter{8, 6, 0x0C048334, 0x0C048340, 0x0C042880, Macl::Untouched, false, false,
                                    0x0C048264, 0x0C04826C, 0x0C048274, 0x0C0482DA, 0x0C0482E6, 0x0C0482F8,
                                    0x0C048194, 0x0C0481F6, 0x0C048278, 0x0C0481F2, 0x0C04819C};
// gfx_model_emit_block_strip (0C0484A0): 12-byte strip headers, 10-byte index records.
constexpr StripEmitter kStripEmitter{12, 10, 0x0C048674, 0x0C048680, 0x0C042568, Macl::WordList, false, false,
                                     0x0C0485A4, 0x0C0485AC, 0x0C0485B4, 0x0C04861A, 0x0C048626, 0x0C048638,
                                     0x0C0484D4, 0x0C048536, 0x0C0485B8, 0x0C048532, 0x0C0484DC};

void push(Sh4Ctx& cpu, uint32_t value) {
    cpu.r[15] -= 4;
    bus::store<uint32_t>(cpu.r[15], value);
}

uint32_t pop(Sh4Ctx& cpu) {
    const uint32_t value = bus::load<uint32_t>(cpu.r[15]);
    cpu.r[15] += 4;
    return value;
}

uint32_t load_s16(uint32_t address) {
    return static_cast<uint32_t>(static_cast<int32_t>(bus::load<int16_t>(address)));
}

void fschg(Sh4Ctx& cpu) { cpu.fpscr ^= FPSCR_SZ; }

// With FPSCR.SZ = 1: `fmov @rM,drN` (two words) and `fmov drM,drN`.
void load_pair(Sh4Ctx& cpu, int index, uint32_t address) {
    cpu.fr.u[index] = bus::load<uint32_t>(address);
    cpu.fr.u[index + 1] = bus::load<uint32_t>(address + 4);
}
void move_pair(Sh4Ctx& cpu, int to, int from) {
    cpu.fr.u[to] = cpu.fr.u[from];
    cpu.fr.u[to + 1] = cpu.fr.u[from + 1];
}

// rotcl rN: rN = rN << 1 | T, T = the bit shifted out.
void rotate_through_t(Sh4Ctx& cpu, uint32_t& value) {
    const uint32_t out = value >> 31;
    value = (value << 1) | cpu.t;
    cpu.t = out;
}

// Vertex `index` of the transformed vertices into dr12 / dr14 (SZ = 1); r3 = its clip word, r0 left at +8.
void load_vertex_pair(Sh4Ctx& cpu, uint32_t index) {
    uint32_t* const r = cpu.r;
    r[0] = index << 4;
    load_pair(cpu, 12, r[0] + r[13]);
    r[0] += r[13];
    r[3] = bus::load<uint32_t>(r[0] + 8);
    r[0] += 8;
    load_pair(cpu, 14, r[0]);
}

// The signed area of the triangle (fr4, fr5), (fr8, fr9), (fr12, fr13) with dr0 as scratch (SZ = 1): the original's
// two moves of dr12 into dr0 around its subtractions (its fmac follows at the call sites).
void triangle_area(Sh4Ctx& cpu) {
    float* const f = cpu.fr.f;
    move_pair(cpu, 0, 12);
    f[1] -= f[5];
    f[0] -= f[8];
    f[1] *= f[0];
    cpu.fr.u[2] = 0;
    f[2] -= f[1];
    move_pair(cpu, 0, 12);
    f[1] -= f[9];
    f[0] -= f[4];
}

// `mov #-1,r0; mov.l r0,@r12; pref @r12; add #32,r12`: ends the strip in the store queue.
void end_strip(Sh4Ctx& cpu) {
    cpu.r[0] = kEndOfStrip;
    bus::store<uint32_t>(cpu.r[12], cpu.r[0]);
    mem_pref(cpu.r[12]);
    cpu.r[12] += 32;
}

// `jsr` to a leaf or the vertex emitter (entered and left with FPSCR.SZ = 0: the moves here depend on it).
void call(uint32_t address, uint32_t returnAddress) {
    jump_to_subroutine(address, returnAddress);
    vector_unit::require_single_moves("model strip emitter: a callee left FPSCR.SZ=1");
}

// `sts mach,r1; mov.l @(offset,r1),r1; jsr @r1`: a leaf of the table at MACH.
void call_leaf(Sh4Ctx& cpu, uint32_t offset, uint32_t returnAddress) {
    cpu.r[1] = cpu.mach;
    cpu.r[1] = bus::load<uint32_t>(cpu.r[1] + offset);
    call(cpu.r[1], returnAddress);
}

// The command: a halfword strip count after the command word, then per strip a signed halfword index count
// (negative: the strip starts with the other winding) and the index records. r5 bit 31 = the current winding,
// r4 / r9 = per-vertex bits (clip word above r10 / not negative) shifted in as the strip advances, r6 = the write
// pointer when the run started (0 when no run is open).
template <const StripEmitter& E>
void emit_strips(Sh4Ctx& cpu) {
    vector_unit::require_single_moves("model strip emitter entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    push(cpu, r[14]);
    push(cpu, cpu.pr);
    mem_pref(r[4]);
    r[14] = r[4] + 4;
    r[4] = bus::load<uint32_t>(kUvOut);   // (fog, span: `mova` of the pool word into r0 first; r0 is reloaded below)
    if constexpr (E.macl == Macl::WordList) cpu.macl = r[4];
    r[0] = bus::load<uint32_t>(kLeafSelect);
    cpu.t = r[0] == 0;
    r[0] = cpu.t ? E.firstLeaves : E.secondLeaves;
    cpu.mach = r[0];
    fschg(cpu);   // SZ = 1
    r[11] = load_s16(r[14]);
    r[14] += 2;

    for (;;) {   // a strip (SZ = 1)
        r[8] = r[14];
        r[0] = load_s16(r[14] + 2);
        r[14] += E.headerStride;
        mem_pref(r[14]);
        r[0] <<= 4;
        r[7] = load_s16(r[8]);
        r[8] += 2;
        load_pair(cpu, 8, r[0] + r[13]);
        r[0] += r[13];
        r[3] = bus::load<uint32_t>(r[0] + 8);
        r[0] += 8;
        load_pair(cpu, 10, r[0]);
        cpu.t = static_cast<int32_t>(r[7]) >= 0;
        r[5] = 0xFFFFFFFFu;
        if (!cpu.t) {
            r[5] = ~r[5];
            r[7] = 0u - r[7];
        }
        cpu.t = r[3] > r[10];
        r[4] = cpu.t;
        cpu.t = static_cast<int32_t>(r[3]) >= 0;
        r[9] = cpu.t;
        if (cpu.t) r[5] = ~r[5];
        r[0] = load_s16(r[14]);
        const uint32_t secondIndex = r[0];
        r[7] -= 1;
        cpu.t = r[7] == 0;
        if constexpr (E.shiftBeforeStripEnd) r[0] <<= 2;
        if (cpu.t) {   // a strip of two indices
            loop_back_edge(E.stripEnd);
        } else {
            load_vertex_pair(cpu, secondIndex);
            r[14] += E.vertexStride;
            mem_pref(r[14]);
            cpu.t = r[3] > r[10];
            rotate_through_t(cpu, r[4]);
            cpu.t = static_cast<int32_t>(r[3]) >= 0;
            r[8] -= E.vertexStride;
            if (cpu.t) r[5] = ~r[5];
            rotate_through_t(cpu, r[9]);

            bool runEmitted = false;   // the strip ended inside the emit loop, not at the cull loop
            for (;;) {   // E.runLoop (SZ = 1)
                r[6] = 0;
                r[0] = r[4];
                bool ranOut = false;
                // Cull loop: skip triangles that are clipped (some vertex beyond r10, r0 = 7 means all three) or
                // face away.
                for (;;) {   // E.cullLoop
                    r[7] -= 1;
                    cpu.t = r[7] == 0;
                    r[1] = load_s16(r[14]);
                    r[2] = 4;
                    if (cpu.t) {
                        ranOut = true;
                        break;
                    }
                    move_pair(cpu, 4, 8);
                    cpu.t = (r[9] & r[2]) == 0;
                    move_pair(cpu, 6, 10);
                    r[2] = 0u - cpu.t;   // subc r2,r2
                    move_pair(cpu, 10, 14);
                    r[1] <<= 4;
                    move_pair(cpu, 8, 12);
                    r[1] += r[13];
                    r[3] = bus::load<uint32_t>(r[1] + 8);
                    r[14] += E.vertexStride;
                    load_pair(cpu, 12, r[1]);
                    r[1] += 8;
                    r[5] ^= r[2];
                    load_pair(cpu, 14, r[1]);
                    r[1] += 8;
                    cpu.t = r[3] > r[10];
                    mem_pref(r[14]);
                    rotate_through_t(cpu, r[0]);
                    cpu.t = static_cast<int32_t>(r[3]) >= 0;
                    r[0] &= 7;
                    if (cpu.t) r[5] = ~r[5];
                    rotate_through_t(cpu, r[9]);
                    cpu.t = r[0] == 7;
                    r[8] += E.vertexStride;
                    if (cpu.t) {
                        loop_back_edge(E.cullLoop);
                        continue;
                    }
                    triangle_area(cpu);
                    cpu.t = static_cast<int32_t>(r[5]) >= 0;
                    f[2] = f[0] * f[1] + f[2];
                    cpu.fr.u[0] = 0;
                    if (!cpu.t) cpu.fr.u[2] ^= 0x80000000u;
                    cpu.t = f[2] > f[0];
                    const bool visible = cpu.t;
                    // `cmp/eq #0,r0`: after the branch, or in its delay slot (then also on the way back).
                    if (visible || E.compareInDelaySlot) cpu.t = r[0] == 0;
                    if (visible) break;
                    loop_back_edge(E.cullLoop);
                }
                if (ranOut) {
                    loop_back_edge(E.stripEnd);
                    break;
                }

                // A visible triangle: r0 = its clip bits, T = (r0 == 0).
                fschg(cpu);   // SZ = 0
                r[6] = r[12];
                if (!cpu.t) {
                    // Some vertex is clipped: the vertex emitter clips the triangle.
                    r[2] = E.vertexEmitter;
                    r[4] = r[0];
                    call(E.vertexEmitter, E.afterRunEmit);
                    fschg(cpu);   // SZ = 1
                    loop_back_edge(E.runLoop);
                    continue;
                }
                // Unclipped: the three leaves light the first triangle into the store queue, then the run goes on
                // one vertex at a time.
                r[4] = r[0];
                call_leaf(cpu, 0, E.afterLeaf0);
                call_leaf(cpu, 4, E.afterLeaf1);
                call_leaf(cpu, 8, E.afterLeaf2);
                r[2] = 4;
                r[0] = load_s16(r[14]);
                enum class RunEnd { StripEnd, Clipped, Hidden } end;
                for (;;) {   // E.emitLoop
                    r[7] -= 1;
                    cpu.t = r[7] == 0;
                    fschg(cpu);   // SZ = 1
                    const bool lastIndex = cpu.t;
                    // `tst r2,r9`: after the branch, or in its delay slot (the strip end overwrites T either way).
                    cpu.t = (r[9] & r[2]) == 0;
                    if (lastIndex) {
                        end = RunEnd::StripEnd;
                        break;
                    }
                    r[0] <<= 2;
                    move_pair(cpu, 4, 8);
                    move_pair(cpu, 6, 10);
                    r[2] = 0u - cpu.t;   // subc r2,r2
                    move_pair(cpu, 8, 12);
                    move_pair(cpu, 10, 14);
                    r[0] <<= 2;
                    load_pair(cpu, 12, r[0] + r[13]);
                    r[0] += r[13];
                    r[3] = bus::load<uint32_t>(r[0] + 8);
                    r[0] += 8;
                    load_pair(cpu, 14, r[0]);
                    r[14] += E.vertexStride;
                    mem_pref(r[14]);
                    r[5] ^= r[2];
                    triangle_area(cpu);
                    cpu.t = static_cast<int32_t>(r[3]) >= 0;
                    const bool notNegative = cpu.t;
                    rotate_through_t(cpu, r[9]);
                    if (notNegative) r[5] = ~r[5];
                    f[2] = f[0] * f[1] + f[2];
                    cpu.t = r[3] > r[10];
                    rotate_through_t(cpu, r[4]);
                    cpu.t = static_cast<int32_t>(r[5]) >= 0;
                    cpu.fr.u[0] = 0;
                    if (!cpu.t) cpu.fr.u[2] ^= 0x80000000u;
                    cpu.t = f[2] > f[0];
                    r[8] += E.vertexStride;
                    fschg(cpu);   // SZ = 0
                    if (!cpu.t) {
                        end = RunEnd::Hidden;
                        break;
                    }
                    cpu.t = r[4] == 0;
                    if (!cpu.t) {
                        end = RunEnd::Clipped;
                        break;
                    }
                    call_leaf(cpu, 8, E.afterLeaf2InLoop);
                    r[2] = 4;
                    r[0] = load_s16(r[14]);
                    loop_back_edge(E.emitLoop);
                }
                if (end == RunEnd::StripEnd) {
                    runEmitted = true;
                    break;
                }
                if (end == RunEnd::Clipped) {
                    // End the strip, then the emitter starts a new one from this triangle.
                    end_strip(cpu);
                    r[2] = E.vertexEmitter;
                    r[4] = 1;
                    call(E.vertexEmitter, E.afterNewStripEmit);
                    fschg(cpu);   // SZ = 1
                } else {
                    // A hidden triangle ends the strip.
                    r[0] = kEndOfStrip;
                    fschg(cpu);   // SZ = 1
                    bus::store<uint32_t>(r[12], r[0]);
                    mem_pref(r[12]);
                    r[12] += 32;
                }
                loop_back_edge(E.runLoop);
            }
            if (runEmitted) {
                // (SZ = 1) close the open run.
                const bool noRun = r[6] == 0;
                r[11] -= 1;
                cpu.t = r[11] == 0;
                if (!noRun) {
                    r[0] = kEndOfStrip;
                    bus::store<uint32_t>(r[12], r[0]);
                    mem_pref(r[12]);
                    r[12] += 32;
                }
                if (!cpu.t) {
                    loop_back_edge(E.stripLoop);
                    continue;
                }
                break;
            }
        }
        // E.stripEnd: the next strip.
        r[11] -= 1;
        cpu.t = r[11] == 0;
        if (cpu.t) break;
        loop_back_edge(E.stripLoop);
    }
    fschg(cpu);   // SZ = 0
    r[3] = cpu.rbank[3];
    bus::store<uint32_t>(r[3], r[12]);
    r[4] = r[14];
    cpu.pr = pop(cpu);
    r[14] = pop(cpu);
}

}  // namespace

// gfx_model_emit_block_fog: leaves 0C047B58 / 0C047B64, emitter 0C041868.
void model_emit_strips_fog(Sh4Ctx& cpu) { emit_strips<kFogEmitter>(cpu); }

// gfx_model_emit_block_span: leaves 0C047F3C / 0C047F48, emitter 0C041ED0.
void model_emit_strips_span(Sh4Ctx& cpu) { emit_strips<kSpanEmitter>(cpu); }

// gfx_model_emit_block_quad: leaves 0C048334 / 0C048340, emitter 0C042880.
void model_emit_strips_quad(Sh4Ctx& cpu) { emit_strips<kQuadEmitter>(cpu); }

// gfx_model_emit_block_strip: leaves 0C048674 / 0C048680, emitter 0C042568.
void model_emit_strips_packed(Sh4Ctx& cpu) { emit_strips<kStripEmitter>(cpu); }

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C047980, gfx_model_emit_block_fog, game::gfx::model_emit_strips_fog)
VS2_GAME_FUNCTION(0x0C047D60, gfx_model_emit_block_span, game::gfx::model_emit_strips_span)
VS2_GAME_FUNCTION(0x0C048160, gfx_model_emit_block_quad, game::gfx::model_emit_strips_quad)
VS2_GAME_FUNCTION(0x0C0484A0, gfx_model_emit_block_strip, game::gfx::model_emit_strips_packed)
