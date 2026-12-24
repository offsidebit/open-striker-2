// Two command handlers of the model mesh drawer (commands 17 and 19 of the first table at 0C045B60): they walk a
// mesh's triangle strips, cull each triangle (behind the near plane, facing away), and hand the visible runs to a
// vertex emitter that writes TA vertices through the store queue at r12. Hand-written SH-4 code with a private
// register protocol - r4 = command (returned advanced), r10 = the near-plane word, r13 = the transformed vertices
// (16 bytes each: x, y, the clip word, 1/w), r12 = the store-queue write pointer (stored back through r3_bank),
// MACH = a table of three lighting leaves, MACL = the per-vertex word list - and pair moves (`fschg`) in the middle
// of its loops, so it is rewritten at register level: the same register moves in the same order, FPSCR.SZ flipped
// where the original flips it. Entered with FPSCR.SZ = 0 (checked).
//
// The two differ only in the strip record layout (the 17th's indices are 6 bytes apart and its strip header 8 bytes
// long, the 19th's 2 and 4: r8 follows the records for the leaves), their leaf tables and vertex emitter, and the
// addresses their jsr / loop back-edges use.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kUvOut = 0x0C20E1B8;       // pointer: the per-vertex word list (MACL = it + 4)
constexpr uint32_t kSpecularOn = 0x0C045CEC;  // word: the vertex hook computed specular terms
constexpr uint32_t kEndOfStrip = 0xFFFFFFFFu; // first word of the 32-byte store-queue block that closes a run

// What tells the two handlers apart.
struct StripEmitter {
    uint32_t headerStride;      // bytes from a strip's header to its first index after the first one
    uint32_t vertexStride;      // bytes per index
    uint32_t litLeaves;         // MACH when 0C045CEC is 0 ...
    uint32_t specularLeaves;    // ... and when it is not
    uint32_t vertexEmitter;     // emits a triangle with clipped vertices (r4 = their bits, or 1: a new strip)
    bool compareInDelaySlot;    // the cull loop's `cmp/eq #0,r0` sits in its branch's delay slot
    // jsr return addresses (the instruction after each jsr's delay slot)
    uint32_t afterLeaf0, afterLeaf1, afterLeaf2, afterLeaf2InLoop, afterRunEmit, afterNewStripEmit;
    // loop heads (RC_CHECK_L resume addresses)
    uint32_t stripEnd, cullLoop, emitLoop, runLoop, stripLoop;
    // The word that selects the leaf table (0 = litLeaves).
    uint32_t leafSelect = kSpecularOn;
    // MACL = *0C20E1B8 + 4, or (uvIndirect) the word *0C20E1B8 points at (r0 = the mova'd literal 0C047608).
    bool uvIndirect = false;
    // gfx_model_emit_block_plain's facing test: the area in fr1 (fr0..fr3 as scratch), not fr2.
    bool areaInFr1 = false;
};

constexpr StripEmitter kDispatchEmitter{8, 6, 0x0C046F78, 0x0C046F84, 0x0C041B94, false,
                                        0x0C046EA8, 0x0C046EB0, 0x0C046EB8, 0x0C046F20, 0x0C046F2C, 0x0C046F3E,
                                        0x0C046DD8, 0x0C046E3A, 0x0C046EBC, 0x0C046E36, 0x0C046DE0};
constexpr StripEmitter kRunEmitter{4, 2, 0x0C0473B4, 0x0C0473C0, 0x0C04220C, true,
                                   0x0C0472E6, 0x0C0472EE, 0x0C0472F6, 0x0C04735C, 0x0C047368, 0x0C04737A,
                                   0x0C047218, 0x0C04727A, 0x0C0472FA, 0x0C047276, 0x0C047220};
// gfx_model_emit_block_lit (0C046A20, first table entry 16): gfx_model_emit_block_run's code 0x7C0 bytes earlier,
// with the word-store leaf tables 0C046BF4 / 0C046C00 and the emitter 0C041554.
constexpr StripEmitter kLitEmitter{4, 2, 0x0C046BF4, 0x0C046C00, 0x0C041554, true,
                                   0x0C046B26, 0x0C046B2E, 0x0C046B36, 0x0C046B9C, 0x0C046BA8, 0x0C046BBA,
                                   0x0C046A58, 0x0C046ABA, 0x0C046B3A, 0x0C046AB6, 0x0C046A60};
// gfx_model_emit_block_plain (0C0475E0, second table entry 16): the leaf table by the faded word 0C045CC0
// (0C0477B4 / 0C0477C0), MACL = **0C20E1B8 (the colour words), the emitter 0C041160 and its own facing test.
constexpr StripEmitter kPlainEmitter{4, 2, 0x0C0477B4, 0x0C0477C0, 0x0C041160, true,
                                     0x0C0476E4, 0x0C0476EC, 0x0C0476F4, 0x0C047758, 0x0C047764, 0x0C047776,
                                     0x0C047618, 0x0C04767A, 0x0C0476F8, 0x0C047676, 0x0C047620,
                                     0x0C045CC0, true, true};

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

// The signed area of the triangle (fr4, fr5), (fr8, fr9), (fr12, fr13) with dr0 as scratch (SZ = 1), negated when
// r5 < 0 (the strip's winding flips every triangle): the original's two moves of dr12 into dr0 and its fmac.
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

// gfx_model_emit_block_plain's signed area (SZ = 1): dr0 = dr8, dr2 = dr4, then fr0 = fr8 - fr12, fr1 = fr9 - fr13,
// fr2 = fr4 - fr12, fr3 = -fr5 + fr13 and fr1 *= fr2 (the fmac adds fr0 * fr3).
void triangle_area_fr1(Sh4Ctx& cpu) {
    float* const f = cpu.fr.f;
    move_pair(cpu, 0, 8);
    f[0] -= f[12];
    move_pair(cpu, 2, 4);
    f[1] -= f[13];
    cpu.fr.u[3] ^= 0x80000000u;   // fneg
    f[2] -= f[12];
    f[3] += f[13];
    f[1] *= f[2];
}

template <const StripEmitter& E>
void area(Sh4Ctx& cpu) {
    if constexpr (E.areaInFr1)
        triangle_area_fr1(cpu);
    else
        triangle_area(cpu);
}

// The fmac: `fmac fr0,fr1,fr2` (fr2 += fr0 * fr1), or the plain emitter's `fmac fr0,fr3,fr1`.
template <const StripEmitter& E>
void accumulate_area(Sh4Ctx& cpu) {
    float* const f = cpu.fr.f;
    if constexpr (E.areaInFr1)
        f[1] = f[0] * f[3] + f[1];
    else
        f[2] = f[0] * f[1] + f[2];
}

template <const StripEmitter& E>
constexpr int kAreaRegister = E.areaInFr1 ? 1 : 2;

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
// (negative: the strip starts with the other winding) and the indices into the transformed vertices. r5 bit 31 =
// the current winding, r4 / r9 = per-vertex bits (clip word above r10 / not negative) shifted in as the strip
// advances, r6 = the write pointer when the run started (0 when no run is open).
template <const StripEmitter& E>
void emit_strips(Sh4Ctx& cpu) {
    vector_unit::require_single_moves("model strip emitter entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    push(cpu, r[14]);
    push(cpu, cpu.pr);
    mem_pref(r[4]);
    r[14] = r[4] + 4;
    if constexpr (E.uvIndirect) {
        r[0] = 0x0C047608;   // mova of the literal holding 0C20E1B8
        r[4] = bus::load<uint32_t>(r[0]);
        r[4] = bus::load<uint32_t>(r[4]);
    } else {
        r[4] = bus::load<uint32_t>(kUvOut);
        r[4] += 4;
    }
    cpu.macl = r[4];
    r[0] = bus::load<uint32_t>(E.leafSelect);
    cpu.t = r[0] == 0;
    r[0] = cpu.t ? E.litLeaves : E.specularLeaves;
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
        r[7] -= 1;
        cpu.t = r[7] == 0;
        if (cpu.t) {   // a strip of two indices: 0C046DD8
            loop_back_edge(E.stripEnd);
        } else {
            load_vertex_pair(cpu, r[0]);
            r[14] += E.vertexStride;
            mem_pref(r[14]);
            cpu.t = r[3] > r[10];
            rotate_through_t(cpu, r[4]);
            cpu.t = static_cast<int32_t>(r[3]) >= 0;
            r[8] -= E.vertexStride;
            if (cpu.t) r[5] = ~r[5];
            rotate_through_t(cpu, r[9]);

            bool runEmitted = false;   // the strip ended inside the emit loop (0C046F54), not at the cull loop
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
                    area<E>(cpu);
                    cpu.t = static_cast<int32_t>(r[5]) >= 0;
                    accumulate_area<E>(cpu);
                    cpu.fr.u[0] = 0;
                    if (!cpu.t) cpu.fr.u[kAreaRegister<E>] ^= 0x80000000u;
                    cpu.t = f[kAreaRegister<E>] > f[0];
                    const bool visible = cpu.t;
                    // `cmp/eq #0,r0`: after the branch, or in its delay slot (then also on the way back).
                    if (visible || E.compareInDelaySlot) cpu.t = r[0] == 0;
                    if (visible) break;
                    loop_back_edge(E.cullLoop);
                }
                if (ranOut) {   // 0C046DD8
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
                    area<E>(cpu);
                    cpu.t = static_cast<int32_t>(r[3]) >= 0;
                    const bool notNegative = cpu.t;
                    rotate_through_t(cpu, r[9]);
                    if (notNegative) r[5] = ~r[5];
                    accumulate_area<E>(cpu);
                    cpu.t = r[3] > r[10];
                    rotate_through_t(cpu, r[4]);
                    cpu.t = static_cast<int32_t>(r[5]) >= 0;
                    cpu.fr.u[0] = 0;
                    if (!cpu.t) cpu.fr.u[kAreaRegister<E>] ^= 0x80000000u;
                    cpu.t = f[kAreaRegister<E>] > f[0];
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
                    // 0C046F30: end the strip, then the emitter starts a new one from this triangle.
                    end_strip(cpu);
                    r[2] = E.vertexEmitter;
                    r[4] = 1;
                    call(E.vertexEmitter, E.afterNewStripEmit);
                    fschg(cpu);   // SZ = 1
                } else {
                    // 0C046F42: a hidden triangle ends the strip.
                    r[0] = kEndOfStrip;
                    fschg(cpu);   // SZ = 1
                    bus::store<uint32_t>(r[12], r[0]);
                    mem_pref(r[12]);
                    r[12] += 32;
                }
                loop_back_edge(E.runLoop);
            }
            if (runEmitted) {
                // 0C046F54 (SZ = 1): close the open run.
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
        // 0C046DD8: the next strip.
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

// gfx_model_emit_dispatch (command 17): strips with 6-byte index records, leaves 0C046F78 / 0C046F84, emitter 0C041B94.
void model_emit_strips_wide(Sh4Ctx& cpu) { emit_strips<kDispatchEmitter>(cpu); }

// gfx_model_emit_block_run (command 19): strips with 2-byte index records, leaves 0C0473B4 / 0C0473C0, emitter 0C04220C.
void model_emit_strips(Sh4Ctx& cpu) { emit_strips<kRunEmitter>(cpu); }

// gfx_model_emit_block_lit (first table entry 16): as command 19 with the word-store leaves and emitter 0C041554.
void model_emit_strips_lit(Sh4Ctx& cpu) { emit_strips<kLitEmitter>(cpu); }

// gfx_model_emit_block_plain (second table entry 16): the colour-word leaves, emitter 0C041160.
void model_emit_strips_plain(Sh4Ctx& cpu) { emit_strips<kPlainEmitter>(cpu); }

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C046DA0, model_mesh_strips_wide, game::gfx::model_emit_strips_wide)
VS2_GAME_FUNCTION(0x0C0471E0, model_mesh_strips, game::gfx::model_emit_strips)
VS2_GAME_FUNCTION(0x0C046A20, gfx_model_emit_block_lit, game::gfx::model_emit_strips_lit)
VS2_GAME_FUNCTION(0x0C0475E0, gfx_model_emit_block_plain, game::gfx::model_emit_strips_plain)
