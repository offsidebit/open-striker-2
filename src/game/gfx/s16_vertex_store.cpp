// Vertex writers of the model emitter gfx_model_emit_block_strip (0C0484A0) and the s16 transform run
// (0C048840): hand-written SH-4 leaves with a private register protocol - r8 the packed source vertex (s16 fields),
// r12 the store-queue write pointer (advanced by one 32-byte TA vertex), r6 the vertex's parameter word, fr3 (or
// fr15) the scale for the s16 coordinates, and the transformed position already in three float registers. The
// emitter calls the stores through a three-entry table in MACH (0C048674: plain, 0C048680: with the packed colour's
// high byte scaled by the brightness word at 0C045CC8), so they are rewritten at register level: the same register
// results (r0..r3, r8, r12, FPUL, fr0/fr1, MACL), the same stores.
//
// The float moves are written as the instructions are: with FPSCR.SZ = 1 an even register number moves the pair
// frN/frN+1 and an odd one the back-bank pair XD (dpair), as in the emulated instruction.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kBrightness = 0x0C045CC8;   // word: low 16 bits scale the colour's high byte (/256)
constexpr uint32_t kVertexBytes = 44;          // r12 is advanced past the vertex's last word, then filled backwards
constexpr uint32_t kFirstFloat = 16, kSecondFloat = 20;

bool pair_moves(const Sh4Ctx& cpu) { return (cpu.fpscr & FPSCR_SZ) != 0; }

// mov.w @rN+,rM
uint32_t load_s16_post(uint32_t& pointer) {
    const uint32_t value = static_cast<uint32_t>(static_cast<int32_t>(bus::load<int16_t>(pointer)));
    pointer += 2;
    return value;
}

// lds rN,fpul ; float fpul,frM
float to_float(Sh4Ctx& cpu, uint32_t value) {
    cpu.fpul = value;
    return static_cast<float>(static_cast<int32_t>(cpu.fpul));
}

// fmov.s FRn,@address (or DRn / XDn with SZ = 1)
void store_float(Sh4Ctx& cpu, int n, uint32_t address) {
    if (pair_moves(cpu)) {
        const uint32_t* const p = dpair(&cpu, n);
        bus::store<uint32_t>(address, p[0]);
        bus::store<uint32_t>(address + 4, p[1]);
    } else {
        bus::store<uint32_t>(address, cpu.fr.u[n]);
    }
}
// fmov.s FRn,@-rM
void push_float(Sh4Ctx& cpu, int n, uint32_t& pointer) {
    pointer -= pair_moves(cpu) ? 8 : 4;
    store_float(cpu, n, pointer);
}
// fmov.s @rM,FRn / fmov.s @rM+,FRn
void load_float(Sh4Ctx& cpu, int n, uint32_t address) {
    if (pair_moves(cpu)) {
        uint32_t* const p = dpair(&cpu, n);
        p[0] = bus::load<uint32_t>(address);
        p[1] = bus::load<uint32_t>(address + 4);
    } else {
        cpu.fr.u[n] = bus::load<uint32_t>(address);
    }
}
void load_float_post(Sh4Ctx& cpu, int n, uint32_t& pointer) {
    load_float(cpu, n, pointer);
    pointer += pair_moves(cpu) ? 8 : 4;
}
// fmov FRm,FRn
void move_float(Sh4Ctx& cpu, int from, int to) {
    if (pair_moves(cpu)) {
        const uint32_t* const s = dpair(&cpu, from);
        const uint32_t a = s[0], b = s[1];
        uint32_t* const t = dpair(&cpu, to);
        t[0] = a;
        t[1] = b;
    } else {
        cpu.fr.u[to] = cpu.fr.u[from];
    }
}
// mov.l rN,@-rM
void push_word(uint32_t value, uint32_t& pointer) {
    pointer -= 4;
    bus::store<uint32_t>(pointer, value);
}

// The colour word's high byte times the brightness: extu.w r0,r3 ; shlr8 r3 ; mulu.w r1,r3 ; sts macl,r3 ;
// shlr8 r3 ; shll8 r3 ; and #0xff,r0 ; or r3,r0 (r1 = the brightness word).
void scale_colour(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[1] = bus::load<uint32_t>(kBrightness);
    r[3] = (r[0] & 0xFFFF) >> 8;
    cpu.macl = (r[3] & 0xFFFF) * (r[1] & 0xFFFF);
    r[3] = cpu.macl >> 8 << 8;
    r[0] &= 255;
    r[0] |= r[3];
}

// The tail all writers share: three float registers from `top` down (the position, pushed backwards from the end
// of the vertex), the parameter word r6, then the two scaled coordinates at +16 and +20.
void store_position_and_coordinates(Sh4Ctx& cpu, int top, uint32_t word12, uint32_t rewind, bool coordinatesInOrder) {
    uint32_t* const r = cpu.r;
    store_float(cpu, top, r[12]);
    cpu.fr.f[1] *= cpu.fr.f[3];
    bus::store<uint32_t>(r[12] + 12, word12);
    cpu.fr.f[0] *= cpu.fr.f[3];
    push_float(cpu, top - 1, r[12]);
    r[8] -= rewind;
    push_float(cpu, top - 2, r[12]);
    push_word(r[6], r[12]);
    if (coordinatesInOrder) {   // fr0 at +16, then fr1 at +20: r0 ends 20
        r[0] = kFirstFloat;
        store_float(cpu, 0, r[12] + r[0]);
        r[0] = kSecondFloat;
        store_float(cpu, 1, r[12] + r[0]);
    } else {                    // fr1 at +20, then fr0 at +16: r0 ends 16
        r[0] = kSecondFloat;
        store_float(cpu, 1, r[12] + r[0]);
        r[0] = kFirstFloat;
        store_float(cpu, 0, r[12] + r[0]);
    }
}

// The swapped writers at +12 / +22: x, y, the colour word pair (u, packed colour) with its halves swapped and the
// colour's high byte scaled; the position in fr(top-2)..fr(top).
void store_swapped(Sh4Ctx& cpu, uint32_t offset, int top) {
    uint32_t* const r = cpu.r;
    mem_pref(r[12]);
    r[8] += offset;
    r[3] = load_s16_post(r[8]);
    r[1] = load_s16_post(r[8]);
    r[2] = load_s16_post(r[8]);
    r[2] = r[2] >> 16 | r[2] << 16;   // swap.w
    r[12] += kVertexBytes;
    cpu.fpul = r[1];
    r[0] = load_s16_post(r[8]);
    cpu.fr.f[1] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    cpu.fpul = r[3];
    scale_colour(cpu);
    r[2] = r[2] >> 16 | r[0] << 16;   // xtrct r0,r2
    cpu.fr.f[0] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    store_position_and_coordinates(cpu, top, r[2], offset + 8, false);
}

}  // namespace

// engine_store_s16_vertex_at22 @0C048706 (entry 2 of the plain table): the vertex at r8 + 22 - x, y, then the two
// halfwords at +4 and +6 packed into one word - with the position in fr12..fr14; r8 is left 8 bytes on.
void store_s16_vertex_at22(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    mem_pref(r[12]);
    r[8] += 22;
    r[3] = load_s16_post(r[8]);
    r[1] = load_s16_post(r[8]);
    r[0] = load_s16_post(r[8]);
    r[12] += kVertexBytes;
    cpu.fpul = r[1];
    r[0] <<= 16;
    r[2] = load_s16_post(r[8]);
    cpu.fr.f[1] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    cpu.fpul = r[3];
    r[0] = r[0] >> 16 | r[2] << 16;   // xtrct r2,r0
    cpu.fr.f[0] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    store_position_and_coordinates(cpu, 14, r[0], 30, false);
}

// engine_store_s16_vertex_swapped_at6 @0C048740 (entry 0 of the colour table): the vertex at r8 + 2 - x, y, and
// the word pair at +4 (the s16 at +6 with its halves swapped, then the colour at +8 with its high byte scaled) -
// with the position in fr4..fr6; r8 is left unchanged and no store-queue block is flushed first.
void store_s16_vertex_swapped_at6(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[0] = static_cast<uint32_t>(static_cast<int32_t>(bus::load<int16_t>(r[8] + 6)));
    r[8] += 2;
    r[3] = load_s16_post(r[8]);
    r[2] = r[0] >> 16 | r[0] << 16;   // swap.w r0,r2
    r[1] = load_s16_post(r[8]);
    r[12] += 12;
    r[0] = static_cast<uint32_t>(static_cast<int32_t>(bus::load<int16_t>(r[8] + 2)));
    r[8] -= 6;
    cpu.fr.f[0] = to_float(cpu, r[3]);
    cpu.fpul = r[1];
    scale_colour(cpu);
    r[2] = r[2] >> 16 | r[0] << 16;   // xtrct r0,r2
    cpu.fr.f[1] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    // fr6 at +0, fr0 scaled, the word at +12, fr1 scaled, fr5 and fr4 pushed, r6, fr0 at +16, fr1 at +20.
    store_float(cpu, 6, r[12]);
    cpu.fr.f[0] *= cpu.fr.f[3];
    bus::store<uint32_t>(r[12] + 12, r[2]);
    cpu.fr.f[1] *= cpu.fr.f[3];
    push_float(cpu, 5, r[12]);
    r[0] = kFirstFloat;
    push_float(cpu, 4, r[12]);
    push_word(r[6], r[12]);
    store_float(cpu, 0, r[12] + r[0]);
    r[0] = kSecondFloat;
    store_float(cpu, 1, r[12] + r[0]);
}

// engine_store_s16_vertex_swapped_at12 @0C04878C (entry 1 of the colour table): the swapped vertex at r8 + 12 with
// the position in fr8..fr10; r8 is left 8 bytes on.
void store_s16_vertex_swapped_at12(Sh4Ctx& cpu) { store_swapped(cpu, 12, 10); }

// engine_store_s16_vertex_swapped_at22 @0C0487D8 (entry 2 of the colour table): the same at r8 + 22 with the
// position in fr12..fr14.
void store_s16_vertex_swapped_at22(Sh4Ctx& cpu) { store_swapped(cpu, 22, 14); }

// engine_load_s16_vec3_to_fr @0C048A00 (r2 = two s16 coordinates, r5 = three position words, fr15 = their scale):
// writes a vertex at r12 + 12 backwards - the three words from r5 (moved as pairs, FPSCR.SZ flipped around them),
// the address r12 itself as the parameter word, then the first coordinate times fr15 at +16. fr14 gets fr15, fr4 /
// fr5 the two scaled coordinates (fr5 is not stored).
void store_s16_coordinates_vertex(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    move_float(cpu, 15, 14);
    r[0] = load_s16_post(r[2]);
    r[12] += 12;
    load_float_post(cpu, 0, r[5]);
    cpu.fpscr ^= FPSCR_SZ;   // fschg
    r[1] = static_cast<uint32_t>(static_cast<int32_t>(bus::load<int16_t>(r[2])));
    load_float(cpu, 2, r[5]);
    cpu.fr.f[4] = to_float(cpu, r[0]);
    cpu.fr.f[5] = to_float(cpu, r[1]);
    store_float(cpu, 2, r[12]);
    r[0] = kFirstFloat;
    push_float(cpu, 1, r[12]);
    cpu.fr.f[4] *= cpu.fr.f[15];
    push_float(cpu, 0, r[12]);
    cpu.fr.f[5] *= cpu.fr.f[15];
    cpu.fpscr ^= FPSCR_SZ;   // fschg
    push_word(r[12], r[12]); // mov.l r12,@-r12 stores the address before the decrement
    store_float(cpu, 4, r[12] + r[0]);
}

// engine_dispatch_mode_bits @0C048C68: packs bits 0x2A of r4 into a byte offset (bit 1 -> 4, bit 3 -> 16 | 2 ...,
// masked to 0..28) and jumps (braf) into the branch table at 0C048C7A.
ExitsThroughPc dispatch_transform_mode(Sh4Ctx& cpu) {
    constexpr uint32_t kBranchTable = 0x0C048C7A;
    uint32_t* const r = cpu.r;
    r[0] = r[4] & 0x2A;
    r[1] = r[0] >> 2;
    r[0] += r[0];
    r[0] |= r[1];
    r[0] &= 0x1C;
    jump_game(kBranchTable + r[0]);
    return {};
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C048706, engine_store_s16_vertex_at22, game::gfx::store_s16_vertex_at22)
VS2_GAME_FUNCTION(0x0C048740, engine_store_s16_vertex_swapped_at6, game::gfx::store_s16_vertex_swapped_at6)
VS2_GAME_FUNCTION(0x0C04878C, engine_store_s16_vertex_swapped_at12, game::gfx::store_s16_vertex_swapped_at12)
VS2_GAME_FUNCTION(0x0C0487D8, engine_store_s16_vertex_swapped_at22, game::gfx::store_s16_vertex_swapped_at22)
VS2_GAME_FUNCTION(0x0C048A00, engine_store_s16_coordinates_vertex, game::gfx::store_s16_coordinates_vertex)
VS2_GAME_FUNCTION(0x0C048C68, engine_dispatch_mode_bits, game::gfx::dispatch_transform_mode)
