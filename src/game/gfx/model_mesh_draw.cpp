// The model mesh drawer (hand-written SH-4 code): gfx_mtx_push_pop_block draws the meshes of one model node, the
// two vertex-transform hooks it calls through GBR + 16 transform and light a mesh's vertices, and the polygon-header
// command opens a TA polygon in the store queues.
//
// Every routine here talks to its callers and callees through registers of its own choosing - the command pointer
// in r4 that each command handler returns advanced, the TA write pointer in r12, the drawing-state block at GBR
// (0C20E180), the light vector the hooks leave in fr12..fr14, r10 / r13 / fr3 / the r3 and r4 bank registers the
// emitters read - so they are register-level rewrites that do the original's register moves in the original's
// order and leave every register as the original does. All are entered with FPSCR.SZ = 0 (checked); the culling
// loop flips to pair moves (`fschg`) and back, as the original does.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

// Drawing state (GBR = 0C20E180 while a model is drawn).
constexpr uint32_t kGbrHookMode = 12;       // 0 with one light, 0x80 with several (unused here but loaded)
constexpr uint32_t kGbrVertexHook = 16;     // transforms and lights a mesh's vertices (0C045D00 / 0C045E40)
constexpr uint32_t kGbrLightHook = 20;      // turns the lights into model space (0C028480 / 0C028420)
constexpr uint32_t kGbrRadiusScale = 40;    // float: scales the mesh's bounding radius
constexpr uint32_t kGbrNoVertexPass = 68;   // > 0: the mesh's vertices are already transformed
constexpr uint32_t kGbrOpaqueList = 72;     // TA store-queue write pointer of the opaque list
constexpr uint32_t kGbrTranslucentList = 80;

constexpr uint32_t kDrawState = 0x0C20E180;
constexpr uint32_t kFarLimit = 0x0C20E1A0;      // float: farthest depth drawn
constexpr uint32_t kClipWord = 0x0C20E1A4;      // word the emitters compare against (r10)
constexpr uint32_t kModelScale = 0x0C20E1A8;    // float
constexpr uint32_t kVertexOut = 0x0C20E1AC;     // pointer: transformed vertices (16 bytes each)
constexpr uint32_t kVertexEnd = 0x0C20E1B0;     // where the vertex hook stopped writing
constexpr uint32_t kUvOut = 0x0C20E1B8;         // pointer: per-vertex words (8 bytes each)
constexpr uint32_t kOutEnd = 0x0C20E1BC;
constexpr uint32_t kMultiMode = 0x0C18A790;     // word: > 0 selects the second command table and the env-map leaf
constexpr uint32_t kViewportWidth = 0x0C18A8B4; // floats handed to the screen-matrix routine in fr4 / fr5
constexpr uint32_t kViewportHeight = 0x0C18A8B8;
constexpr uint32_t kFrustumPlanes = 0x0C1AD578; // four planes of four floats
constexpr uint32_t kCommandTables = 0x0C045B60; // two tables of 32 handlers (the second at +128)
constexpr uint32_t kCommandLiteral = 0x0C045918; // r0 after the screen-matrix call (the literal's address)
constexpr uint32_t kInverse256Bits = 0x3B800000; // 1/256, read from the literal at 0C045928

constexpr uint32_t kMatrixPush = 0x0C0297D0;
constexpr uint32_t kMatrixPop = 0x0C029780;
constexpr uint32_t kScreenMatrix = 0x0C02B320;  // gfx_screen_matrix_multiply_by_slot_matrix
constexpr uint32_t kEnvMapUv = 0x0C047560;      // gfx_model_leaf_32
constexpr uint32_t kEnvMapVertices = 0x0C0480E0; // gfx_model_leaf_33_from_mtx
constexpr uint32_t kEnvMapBit = 0x20;           // mesh flags: environment-mapped

// Vertex hooks.
constexpr uint32_t kLightRecords = 0x0C1AC6B4;  // 176-byte light records (the first light's direction at +128)
constexpr uint32_t kLightRecordSize = 176;
constexpr uint32_t kAmbient = 0x0C1AD1B4;       // float, then three floats: the ambient colour
constexpr uint32_t kSpecularOn = 0x0C045CEC;    // word: 1 when the specular vector at 0C045CE0 is used
constexpr uint32_t kViewPoint = 0x0C045CE0;     // three floats
constexpr uint32_t kSpecularFlag = 4;           // mesh flags
constexpr uint32_t kLightSphereMask = 0x0C0494A0;
constexpr uint32_t k255Bits = 0x437F0000;       // 255.0f, built with shifts by the original

// Polygon header.
constexpr uint32_t kQueueAreas = 0xFF000038;    // QACR0 / QACR1
constexpr uint32_t kListSlots = 0x0C20F398;     // pointer to the list base words (opaque +0, translucent +8)
constexpr uint32_t kColourBlock = 0x0C20F200;   // two 16-byte colour sets
constexpr uint32_t kPartial = 0x0C045CC0;       // word: the model is drawn faded (translucent list)
constexpr uint32_t kFadeWord = 0x0C045CC4;
constexpr uint32_t kBlendMode = 0x0C18A610;
constexpr uint32_t kOpaqueListWord = kDrawState + kGbrOpaqueList;        // 0C20E1C8 (into r3_bank)
constexpr uint32_t kTranslucentListWord = kDrawState + kGbrTranslucentList;  // 0C20E1D0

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

// fmov.s @rN+,frI with FPSCR.SZ = 0.
void load_float(Sh4Ctx& cpu, int index, uint32_t& address) {
    cpu.fr.u[index] = bus::load<uint32_t>(address);
    address += 4;
}

// fmov.s frI,@-rN with FPSCR.SZ = 0.
void push_float(Sh4Ctx& cpu, int index, uint32_t& address) {
    address -= 4;
    bus::store<uint32_t>(address, cpu.fr.u[index]);
}

float reciprocal_sqrt(float value) { return 1.0f / std::sqrt(value); }   // fsrra

// The tail of gfx_mtx_push_pop_block: `lds.l @r15+,pr` and a jump (`jmp`, rc_jump as the generated code does) to
// gfx_mtx_pop with r4 = 1, which returns to the drawer's caller (pc = pr, as call_native then leaves it).
void pop_matrix_and_return(Sh4Ctx& cpu) {
    cpu.r[3] = kMatrixPop;
    cpu.pr = pop(cpu);
    cpu.r[4] = 1;
    jump_game(kMatrixPop);
}

// The two vertex loops of gfx_mtx_leaf_121: vertices of 24 bytes from r4 (position, then normal), transformed by
// XMTRX into 16-byte records written backwards from r5 + 28 (x/w, y/w, 1/w, then the light intensity); the
// specular variant also writes the normal's dot product with fv3 every 8 bytes from r3.
template <bool kSpecular>
void light_vertices(Sh4Ctx& cpu, uint32_t loopHead) {
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t* const fu = cpu.fr.u;
    for (;;) {
        load_float(cpu, 4, r[4]);
        r[5] += 28;
        load_float(cpu, 5, r[4]);
        load_float(cpu, 6, r[4]);
        fu[7] = 0x3F800000u;
        mem_pref(r[5]);
        op_ftrv(&cpu, 1);
        load_float(cpu, 0, r[4]);
        load_float(cpu, 1, r[4]);
        load_float(cpu, 2, r[4]);
        fu[3] = 0;
        op_fipr(&cpu, 2, 0);
        fu[6] = 0x3F800000u;
        f[6] /= f[7];
        mem_pref(r[4]);
        cpu.t = f[3] > f[11];
        if (cpu.t) fu[11] = 0;
        f[11] += f[15];
        bus::store<uint32_t>(r[5], fu[11]);
        if constexpr (kSpecular) {
            op_fipr(&cpu, 0, 3);
            bus::store<uint32_t>(r[3], fu[3]);
            r[3] += 8;
        }
        r[6] -= 1;
        cpu.t = r[6] == 0;
        push_float(cpu, 6, r[5]);
        f[5] *= f[6];
        f[4] *= f[6];
        push_float(cpu, 5, r[5]);
        push_float(cpu, 4, r[5]);
        if (cpu.t) break;
        loop_back_edge(loopHead);
    }
}

// The light scan of gfx_mtx_leaf_205 (0C045F5E): shifts the mask in r13 one bit per light record (r14 += 176)
// until a set bit - true, at that record (after `pref @r14`) - or until the mask is empty - false. fr3 = 1.
bool next_light(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    for (;;) {
        r[0] = kLightRecordSize;   // mov #-80, extu.b
        cpu.t = r[13] == 0;
        cpu.fr.u[3] = 0x3F800000u;
        if (cpu.t) return false;
        cpu.t = r[13] & 1;
        r[13] >>= 1;
        r[14] += r[0];
        if (cpu.t) {
            mem_pref(r[14]);
            loop_back_edge(0x0C045EA0);
            return true;
        }
        loop_back_edge(0x0C045F5E);
    }
}

}  // namespace

// gfx_mtx_push_pop_block (r4 = mesh, GBR = drawing state; jsr protocol, register level): culls the mesh's bounding
// sphere (centre +16, radius +28) against the near/far depths and the four frustum planes; if it is visible pushes
// the matrix, lets the light hook (GBR + 20) and, for an environment-mapped mesh, the env-map leaf run, sets up the
// screen matrix, transforms the vertices (the hook at GBR + 16, unless GBR + 68 > 0), then runs the mesh's command
// stream (+12): each command's low byte picks a handler from the table at 0C045B60 (+128 in multi-light mode),
// which returns r4 advanced; a negative command ends it. Pops the matrix at the end.
void mesh_draw(Sh4Ctx& cpu) {
    vector_unit::require_single_moves("gfx_mtx_push_pop_block entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t* const fu = cpu.fr.u;

    // Near/far test of the sphere's centre in view space.
    r[13] = r[4];
    r[4] += 16;
    r[0] = bus::load<uint32_t>(cpu.gbr + kGbrRadiusScale);
    load_float(cpu, 0, r[4]);
    load_float(cpu, 1, r[4]);
    load_float(cpu, 2, r[4]);
    fu[3] = 0x3F800000u;
    r[3] = kFarLimit;
    op_ftrv(&cpu, 0);
    cpu.fpul = r[0];
    fu[6] = cpu.fpul;
    fu[4] = bus::load<uint32_t>(r[4]);
    fu[5] = bus::load<uint32_t>(r[3]);
    fu[2] ^= 0x80000000u;   // fneg
    f[4] *= f[6];
    fu[7] = fu[2];
    fu[8] = fu[2];
    f[7] += f[4];
    fu[9] = 0;
    f[8] -= f[4];
    cpu.t = f[9] > f[7];
    r[3] = kMatrixPush;
    if (cpu.t) return;
    cpu.t = f[8] > f[5];
    if (cpu.t) return;

    push(cpu, cpu.pr);
    r[4] = 0;
    jump_to_subroutine(kMatrixPush, 0x0C045820);
    r[0] = bus::load<uint32_t>(cpu.gbr + kGbrLightHook);
    jump_to_subroutine(r[0], 0x0C045826);
    r[0] = bus::load<uint32_t>(r[13]);
    r[1] = kEnvMapBit;
    cpu.t = (r[1] & r[0]) == 0;
    if (!cpu.t) {
        r[0] = bus::load<uint32_t>(kMultiMode);
        cpu.t = r[0] == 0;
        r[0] = cpu.t ? kEnvMapUv : kEnvMapVertices;
        r[4] = bus::load<uint32_t>(r[13] + 4);
        r[6] = bus::load<uint32_t>(r[13] + 8);
        jump_to_subroutine(r[0], 0x0C04584C);
    }

    // The four frustum planes, two per pass with pair moves.
    vector_unit::require_single_moves("gfx_mtx_push_pop_block: a callee left FPSCR.SZ=1");
    r[4] = r[13] + 16;
    r[0] = bus::load<uint32_t>(cpu.gbr + kGbrRadiusScale);
    load_float(cpu, 0, r[4]);
    load_float(cpu, 1, r[4]);
    load_float(cpu, 2, r[4]);
    fu[3] = 0x3F800000u;
    op_ftrv(&cpu, 0);
    cpu.fpul = r[0];
    fu[6] = cpu.fpul;
    r[0] = kFrustumPlanes;
    r[3] = 2;
    load_float(cpu, 15, r[4]);
    f[15] *= f[6];
    for (;;) {
        cpu.fpscr ^= FPSCR_SZ;   // fschg: the four loads below are pair moves (dr4, dr6, dr8, dr10)
        for (int i = 4; i < 12; ++i) load_float(cpu, i, r[0]);
        op_fipr(&cpu, 1, 0);
        op_fipr(&cpu, 2, 0);
        cpu.t = f[15] > f[7];
        cpu.fpscr ^= FPSCR_SZ;
        if (!cpu.t) return pop_matrix_and_return(cpu);
        cpu.t = f[15] > f[11];
        if (!cpu.t) return pop_matrix_and_return(cpu);
        r[3] -= 1;
        cpu.t = r[3] == 0;
        if (cpu.t) break;
        loop_back_edge(0x0C04586A);
    }

    r[3] = kScreenMatrix;
    r[1] = kViewportWidth;
    fu[4] = bus::load<uint32_t>(r[1]);
    r[1] = kViewportHeight;
    r[0] = kCommandLiteral;
    fu[5] = bus::load<uint32_t>(r[1]);
    jump_to_subroutine(kScreenMatrix, 0x0C045894);

    // The vertex pass.
    r[1] = kVertexOut;
    r[0] = bus::load<uint32_t>(cpu.gbr + kGbrNoVertexPass);
    r[3] = r[0];
    r[0] = bus::load<uint32_t>(cpu.gbr + kGbrVertexHook);
    r[4] = bus::load<uint32_t>(r[13] + 4);
    r[6] = bus::load<uint32_t>(r[13] + 8);
    cpu.t = static_cast<int32_t>(r[3]) > 0;
    r[7] = r[13];
    if (!cpu.t) {
        r[5] = bus::load<uint32_t>(r[1]);
        jump_to_subroutine(r[0], 0x0C0458AA);
    }

    // The command stream.
    r[10] = kClipWord;
    fu[3] = kInverse256Bits;
    r[3] = kVertexOut;
    r[0] = bus::load<uint32_t>(cpu.gbr + kGbrHookMode);
    r[4] = bus::load<uint32_t>(r[13] + 12);
    r[1] = 0xF0000000u;   // mov #-16, shll16, shll8
    r[10] = bus::load<uint32_t>(r[10]);
    r[2] = 0;
    r[14] = r[0];
    cpu.rbank[3] = r[2];
    r[13] = bus::load<uint32_t>(r[3]);
    cpu.rbank[4] = r[1];
    r[0] = load_s16(r[4]);
    r[14] = kCommandTables;
    r[5] = bus::load<uint32_t>(kMultiMode);
    cpu.t = static_cast<int32_t>(r[5]) > 0;
    r[5] = 0xFFFFFF80u;   // mov #-128
    if (cpu.t) {
        r[5] = 0x80;
        r[14] += r[5];
    }
    for (;;) {
        cpu.t = static_cast<int32_t>(r[0]) >= 0;
        r[0] = (r[0] & 0xFF) << 2;
        if (!cpu.t) break;
        r[3] = bus::load<uint32_t>(r[14] + r[0]);
        jump_to_subroutine(r[3], 0x0C0458E8);
        r[0] = load_s16(r[4]);
        loop_back_edge(0x0C0458DA);
    }
    pop_matrix_and_return(cpu);
}

// gfx_mtx_leaf_121 (the vertex hook with one light; r4 = vertices, r6 = count, r7 = mesh): the light's direction
// (record 0 at 0C1AC6B4, +128) over the model scale goes to fr8..fr10; each vertex is transformed and its light
// intensity (the normal's dot product with it, at least 0, plus the ambient level at 0C1AD1B4) stored. With the
// mesh's specular flag (+0 bit 2) the half vector of the light and the viewpoint (0C045CE0) is normalised into
// fr12..fr14 and each normal's dot product with it goes to the word list at *0C20E1B8 + 4 (every 8 bytes).
// 0C045CEC says which; the end pointers go to 0C20E1B0 (and 0C20E1BC).
void mesh_light_vertices_single(Sh4Ctx& cpu) {
    vector_unit::require_single_moves("gfx_mtx_leaf_121 entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t* const fu = cpu.fr.u;
    mem_pref(r[4]);
    r[0] = 0x0C045E2C;   // mova + post-increment over the literal holding 0C20E1AC
    r[5] = bus::load<uint32_t>(kVertexOut);
    r[5] += static_cast<uint32_t>(-16);
    r[1] = kModelScale;
    fu[0] = bus::load<uint32_t>(r[1]);
    fu[1] = 0x3F800000u;
    f[1] /= f[0];
    r[1] = 0x80;
    r[2] = kLightRecords + r[1];
    load_float(cpu, 8, r[2]);
    load_float(cpu, 9, r[2]);
    load_float(cpu, 10, r[2]);
    f[8] *= f[1];
    f[9] *= f[1];
    f[10] *= f[1];
    r[0] = bus::load<uint32_t>(r[7]);
    r[2] = kSpecularOn;
    r[1] = kSpecularFlag;
    cpu.t = (r[1] & r[0]) == 0;
    if (cpu.t) {
        r[0] = 0;
        bus::store<uint32_t>(r[2], r[0]);
        r[0] = kAmbient;
        fu[15] = bus::load<uint32_t>(r[0]);
        light_vertices<false>(cpu, 0x0C045D38);
        r[0] = kVertexEnd;
        r[5] += 16;
        bus::store<uint32_t>(r[0], r[5]);
        return;
    }
    r[0] = 1;
    bus::store<uint32_t>(r[2], r[0]);
    r[0] = kViewPoint;
    load_float(cpu, 12, r[0]);
    load_float(cpu, 13, r[0]);
    load_float(cpu, 14, r[0]);
    f[12] *= f[1];
    f[13] *= f[1];
    f[14] *= f[1];
    f[12] += f[8];
    f[13] += f[9];
    f[14] += f[10];
    fu[15] = 0;
    op_fipr(&cpu, 3, 3);
    f[15] = reciprocal_sqrt(f[15]);
    f[12] *= f[15];
    f[13] *= f[15];
    f[14] *= f[15];
    r[3] = bus::load<uint32_t>(kUvOut);
    r[0] = kAmbient;
    fu[15] = bus::load<uint32_t>(r[0]);
    r[3] += 4;
    light_vertices<true>(cpu, 0x0C045DB0);
    r[0] = kVertexEnd;
    r[1] = kOutEnd;
    r[5] += 16;
    bus::store<uint32_t>(r[0], r[5]);
    bus::store<uint32_t>(r[1], r[3]);
}

// gfx_mtx_leaf_205 (the vertex hook with several lights; r4 = vertices, r6 = count, r7 = mesh): asks
// engine_loop_state_prologue which lights reach the mesh's bounding sphere (mesh + 16), then for each vertex sums
// the colour (+24) of every such light weighted by its intensity at the vertex - directional lights (kind 2) by the
// normal's cosine, point lights (3) also by distance (range +152, falloff +76/+80/+84), spot lights (4) also by the
// cone (+128 direction, +88 cosine, +156 scale) - onto the ambient colour (0C1AD1B8), and stores the transformed
// vertex (x/w, y/w, 1/w) and the colour clamped to 0..255 as a packed word (twice, from *0C20E1B8 + 8).
// Leaves r8, r9 and r11 changed, as the original does.
void mesh_light_vertices_multi(Sh4Ctx& cpu) {
    vector_unit::require_single_moves("gfx_mtx_leaf_205 entered with FPSCR.SZ=1");
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    uint32_t* const fu = cpu.fr.u;
    push(cpu, r[14]);
    push(cpu, r[13]);
    push(cpu, r[12]);
    push(cpu, r[6]);
    r[14] = r[4];
    r[12] = cpu.pr;
    r[4] = r[7];
    r[3] = kLightSphereMask;
    r[4] += 16;
    jump_to_subroutine(kLightSphereMask, 0x0C045E54);
    vector_unit::require_single_moves("gfx_mtx_leaf_205: engine_loop_state_prologue left FPSCR.SZ=1");
    r[9] = r[0];
    cpu.pr = r[12];
    r[4] = r[14];
    r[6] = pop(cpu);
    r[5] = bus::load<uint32_t>(kVertexOut);
    r[8] = bus::load<uint32_t>(kUvOut);
    r[5] += 12;
    r[8] += 8;
    for (;;) {   // 0C045E68: one vertex
        load_float(cpu, 0, r[4]);
        load_float(cpu, 1, r[4]);
        load_float(cpu, 2, r[4]);
        fu[3] = 0x3F800000u;
        load_float(cpu, 4, r[4]);
        load_float(cpu, 5, r[4]);
        load_float(cpu, 6, r[4]);
        r[0] = kAmbient;
        r[14] = kLightRecords;
        r[0] += 4;
        load_float(cpu, 12, r[0]);
        r[13] = r[9];
        load_float(cpu, 13, r[0]);
        cpu.t = r[13] == 0;
        fu[14] = bus::load<uint32_t>(r[0]);
        // r13 = the mask, shifted as the records are passed; r14 = the record of the bit shifted out last.
        const bool emptyMask = cpu.t;
        cpu.t = r[13] & 1;
        r[13] >>= 1;
        bool atLight = emptyMask ? false : (cpu.t ? true : next_light(cpu));
        while (atLight) {
            // 0C045EA0: light record r14.
            r[0] = load_s16(r[14] + 2);
            r[1] = 0xFFFFFF80u;
            cpu.t = r[0] == 2;
            r[1] = 0x80;
            fu[11] = 0;
            bool lit = false;
            if (cpu.t) {
                // Directional: the normal's cosine with the direction at +128.
                r[1] += r[14];
                load_float(cpu, 8, r[1]);
                load_float(cpu, 9, r[1]);
                load_float(cpu, 10, r[1]);
                op_fipr(&cpu, 1, 2);
                cpu.t = f[11] > f[7];
                lit = !cpu.t;
            } else {
                r[1] += static_cast<uint32_t>(-12);
                fu[3] = 0;
                r[1] += r[14];
                fu[7] = 0;
                load_float(cpu, 8, r[1]);
                load_float(cpu, 9, r[1]);
                load_float(cpu, 10, r[1]);
                f[8] -= f[0];
                r[1] += 24;
                f[9] -= f[1];
                fu[15] = bus::load<uint32_t>(r[1]);
                f[10] -= f[2];
                op_fipr(&cpu, 1, 2);
                cpu.t = f[3] > f[7];
                if (!cpu.t) {
                    op_fipr(&cpu, 2, 2);
                    cpu.t = f[15] > f[11];
                    if (cpu.t) {
                        cpu.t = r[0] == 3;
                        bool inCone = true;
                        if (!cpu.t) {
                            // Spot light: the cone test.
                            fu[15] = fu[0];
                            r[1] += static_cast<uint32_t>(-24);
                            load_float(cpu, 3, r[1]);
                            load_float(cpu, 0, r[1]);
                            cpu.fpul = fu[11];
                            f[3] *= f[8];
                            f[11] = reciprocal_sqrt(f[11]);
                            f[3] = f[0] * f[9] + f[3];
                            fu[0] = bus::load<uint32_t>(r[1]);
                            r[1] += static_cast<uint32_t>(-48);
                            f[3] = f[0] * f[10] + f[3];
                            fu[0] = fu[15];
                            fu[15] = bus::load<uint32_t>(r[1]);
                            fu[3] ^= 0x80000000u;   // fneg
                            r[1] += 68;
                            f[3] *= f[11];
                            f[7] *= f[11];
                            cpu.t = f[15] > f[3];
                            f[3] -= f[15];
                            fu[15] = bus::load<uint32_t>(r[1]);
                            if (cpu.t) {
                                inCone = false;
                            } else {
                                f[3] *= f[15];
                                fu[15] = fu[0];
                                r[1] += static_cast<uint32_t>(-72);
                                fu[0] = cpu.fpul;
                                cpu.fpul = fu[15];
                                f[7] *= f[3];
                            }
                        } else {
                            // Point light.
                            cpu.fpul = fu[0];
                            r[1] += static_cast<uint32_t>(-68);
                            fu[0] = fu[11];
                            f[11] = reciprocal_sqrt(f[11]);
                            f[7] *= f[11];
                        }
                        if (inCone) {
                            // 0C045F2A: distance falloff.
                            fu[3] = bus::load<uint32_t>(r[1]);
                            r[1] += static_cast<uint32_t>(-8);
                            fu[15] = bus::load<uint32_t>(r[1]);
                            r[1] += 4;
                            f[15] = f[0] * f[3] + f[15];
                            fu[3] = bus::load<uint32_t>(r[1]);
                            f[0] *= f[11];
                            f[15] = f[0] * f[3] + f[15];
                            fu[3] = 0x3F800000u;
                            cpu.t = f[15] > f[3];
                            fu[0] = cpu.fpul;
                            if (cpu.t) {
                                f[15] *= f[15];
                                f[15] = reciprocal_sqrt(f[15]);
                                f[7] *= f[15];
                            }
                            lit = true;
                        }
                    }
                }
            }
            if (lit) {
                // 0C045F48: colour += intensity * the light's colour (+24).
                r[0] = r[14];
                fu[15] = fu[0];
                fu[0] = fu[7];
                r[0] += 24;
                load_float(cpu, 8, r[0]);
                load_float(cpu, 9, r[0]);
                load_float(cpu, 10, r[0]);
                f[12] = f[0] * f[8] + f[12];
                f[13] = f[0] * f[9] + f[13];
                f[14] = f[0] * f[10] + f[14];
                fu[0] = fu[15];
            }
            atLight = next_light(cpu);
        }

        // 0C045F80: transform the vertex, clamp and pack the colour.
        op_ftrv(&cpu, 0);
        r[0] = k255Bits;
        cpu.fpul = r[0];
        r[14] = 0xFFFFFFFFu;
        fu[15] = cpu.fpul;
        f[12] *= f[15];
        fu[2] = 0x3F800000u;
        f[13] *= f[15];
        f[2] /= f[3];
        r[0] = r[14] & 0xFF;
        f[14] *= f[15];
        r[14] = 0;
        cpu.fpul = op_ftrc(f[12]);
        r[11] = cpu.fpul;
        cpu.fpul = op_ftrc(f[13]);
        r[12] = cpu.fpul;
        cpu.fpul = op_ftrc(f[14]);
        r[13] = cpu.fpul;
        if (static_cast<int32_t>(r[11]) > static_cast<int32_t>(r[0])) r[11] = r[0];
        if (static_cast<int32_t>(r[11]) < 0) r[11] = 0;
        r[14] |= r[11];
        if (static_cast<int32_t>(r[12]) > static_cast<int32_t>(r[0])) r[12] = r[0];
        push_float(cpu, 2, r[5]);
        if (static_cast<int32_t>(r[12]) < 0) r[12] = 0;
        r[12] <<= 8;
        if (static_cast<int32_t>(r[13]) > static_cast<int32_t>(r[0])) r[13] = r[0];
        f[1] *= f[2];
        if (static_cast<int32_t>(r[13]) < 0) r[13] = 0;
        r[14] <<= 16;
        f[0] *= f[2];
        r[12] |= r[13];
        push_float(cpu, 1, r[5]);
        r[14] |= r[12];
        push_float(cpu, 0, r[5]);
        r[6] -= 1;
        cpu.t = r[6] == 0;
        r[8] -= 4;
        bus::store<uint32_t>(r[8], r[14]);
        r[5] += 28;
        r[8] -= 4;
        bus::store<uint32_t>(r[8], r[14]);
        r[8] += 16;
        if (cpu.t) break;
        loop_back_edge(0x0C045E68);
    }
    r[0] = kVertexEnd;
    r[1] = kOutEnd;
    r[5] += static_cast<uint32_t>(-12);
    bus::store<uint32_t>(r[0], r[5]);
    r[8] += static_cast<uint32_t>(-8);
    bus::store<uint32_t>(r[1], r[8]);
    r[12] = pop(cpu);
    r[13] = pop(cpu);
    r[14] = pop(cpu);
}

// gfx_mtx_leaf_112 (command 2, r4 = command): opens a polygon. Points the store queues at the list (QACR0/1 = the
// list base's top bits), writes the command's four words (+4..+16) as the polygon header and the colour block at
// 0C20F200 after it (with the header's bit 5, a second 32-byte block: the first colour set, then the second) into
// the opaque list at GBR + 72 - or, when the model is drawn faded (0C045CC0), into the translucent list at GBR + 80
// with the list type and blend bits set and the fade word (0C045CC4) as the colours' first words. r12 = the write
// pointer after it, r3_bank = the list pointer's address in the drawing state, r4 += 20.
void mesh_polygon_header(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[0] = kPartial;
    r[1] = bus::load<uint32_t>(r[0]);
    cpu.t = r[1] == 0;
    if (cpu.t) {
        r[1] = kQueueAreas;
        r[0] = bus::load<uint32_t>(kListSlots);
        r[0] = bus::load<uint32_t>(r[0] + 0);
        r[2] = r[0] >> 24;
        bus::store<uint32_t>(r[1], r[2]);
        bus::store<uint32_t>(r[1] + 4, r[2]);
        r[0] = bus::load<uint32_t>(cpu.gbr + kGbrOpaqueList);
        r[1] = bus::load<uint32_t>(r[4] + 4);
        r[2] = bus::load<uint32_t>(r[4] + 8);
        r[3] = bus::load<uint32_t>(r[4] + 12);
        r[5] = bus::load<uint32_t>(r[4] + 16);
        r[12] = kColourBlock;
        bus::store<uint32_t>(r[0] + 0, r[1]);
        bus::store<uint32_t>(r[0] + 4, r[2]);
        r[2] = 32;
        bus::store<uint32_t>(r[0] + 8, r[3]);
        bus::store<uint32_t>(r[0] + 12, r[5]);
        cpu.t = (r[1] & r[2]) == 0;
        r[1] = bus::load<uint32_t>(r[12] + 0);
        r[2] = bus::load<uint32_t>(r[12] + 4);
        r[3] = bus::load<uint32_t>(r[12] + 8);
        r[5] = bus::load<uint32_t>(r[12] + 12);
        if (!cpu.t) {
            mem_pref(r[0]);
            r[0] += 32;
            bus::store<uint32_t>(r[0] + 0, r[1]);
            bus::store<uint32_t>(r[0] + 4, r[2]);
            bus::store<uint32_t>(r[0] + 8, r[3]);
            bus::store<uint32_t>(r[0] + 12, r[5]);
            r[1] = bus::load<uint32_t>(r[12] + 16);
            r[2] = bus::load<uint32_t>(r[12] + 20);
            r[3] = bus::load<uint32_t>(r[12] + 24);
            r[5] = bus::load<uint32_t>(r[12] + 28);
        }
        bus::store<uint32_t>(r[0] + 16, r[1]);
        bus::store<uint32_t>(r[0] + 20, r[2]);
        bus::store<uint32_t>(r[0] + 24, r[3]);
        bus::store<uint32_t>(r[0] + 28, r[5]);
        mem_pref(r[0]);
        r[4] += 20;
        r[12] = r[0];
        r[2] = kOpaqueListWord;
        cpu.rbank[3] = r[2];
        r[12] += 32;
        return;
    }
    // 0C046140: the faded form.
    r[1] = kQueueAreas;
    r[0] = bus::load<uint32_t>(kListSlots);
    r[0] = bus::load<uint32_t>(r[0] + 8);
    r[2] = r[0] >> 24;
    bus::store<uint32_t>(r[1], r[2]);
    bus::store<uint32_t>(r[1] + 4, r[2]);
    r[0] = bus::load<uint32_t>(cpu.gbr + kGbrTranslucentList);
    r[1] = bus::load<uint32_t>(r[4] + 4);
    r[5] = 0x02000000u;   // mov #2, shll16, shll8
    r[1] |= r[5];
    r[2] = bus::load<uint32_t>(r[4] + 8);
    r[3] = bus::load<uint32_t>(r[4] + 12);
    r[5] = 0x03FFFFFFu;
    r[3] &= r[5];
    r[5] = 0x001000C0u;
    r[3] |= r[5];
    r[5] = bus::load<uint32_t>(kBlendMode);
    r[5] = ~r[5];
    r[6] = 0xFFFFFFFCu;   // mov #-4
    r[5] &= r[6];
    r[5] <<= 24;
    r[3] |= r[5];
    r[12] = kColourBlock;
    r[5] = bus::load<uint32_t>(r[4] + 16);
    bus::store<uint32_t>(r[0] + 0, r[1]);
    bus::store<uint32_t>(r[0] + 4, r[2]);
    r[2] = 32;
    bus::store<uint32_t>(r[0] + 8, r[3]);
    bus::store<uint32_t>(r[0] + 12, r[5]);
    cpu.t = (r[1] & r[2]) == 0;
    mem_pref(r[0]);
    if (!cpu.t) {
        r[1] = kFadeWord;
        r[6] = bus::load<uint32_t>(r[1]);
        r[0] += 32;
        r[2] = bus::load<uint32_t>(r[12] + 4);
        r[3] = bus::load<uint32_t>(r[12] + 8);
        r[5] = bus::load<uint32_t>(r[12] + 12);
        bus::store<uint32_t>(r[0] + 0, r[6]);
        bus::store<uint32_t>(r[0] + 4, r[2]);
        bus::store<uint32_t>(r[0] + 8, r[3]);
        bus::store<uint32_t>(r[0] + 12, r[5]);
        r[2] = bus::load<uint32_t>(r[12] + 20);
        r[3] = bus::load<uint32_t>(r[12] + 24);
        r[5] = bus::load<uint32_t>(r[12] + 28);
        bus::store<uint32_t>(r[0] + 16, r[6]);
        bus::store<uint32_t>(r[0] + 20, r[2]);
        bus::store<uint32_t>(r[0] + 24, r[3]);
        bus::store<uint32_t>(r[0] + 28, r[5]);
        mem_pref(r[0]);
    }
    r[4] += 20;
    r[12] = r[0];
    r[2] = kTranslucentListWord;
    cpu.rbank[3] = r[2];
    r[12] += 32;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0457E0, model_mesh_draw, game::gfx::mesh_draw)
VS2_GAME_FUNCTION(0x0C045D00, model_mesh_light_single, game::gfx::mesh_light_vertices_single)
VS2_GAME_FUNCTION(0x0C045E40, model_mesh_light_multi, game::gfx::mesh_light_vertices_multi)
VS2_GAME_FUNCTION(0x0C046040, model_mesh_polygon_header, game::gfx::mesh_polygon_header)
