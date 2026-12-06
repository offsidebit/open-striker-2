// Two library routines that set bits 7..6 of the first word (PCW) of every mesh of a model, and an entry into the
// middle of the first. Nothing calls any of them: their addresses appear only as the base of the vertex-colour
// clipper's ring (0C03FCA0, 0C03FCB8, 0C03FCC8 in the literal pool at 0C0404C8), which uses these bytes as scratch
// memory (shinobi_colour_clip.cpp). They are bound at register level and do what their instructions do, so that the
// backlog of generated code can close; the game never runs them. Their two `mov.w` literals (0C03FD76, 0C03FD78)
// lie inside that ring and are read from memory, as the originals do.
//
// A model is a 24-byte header (word +0 negative = no meshes to change) and meshes from +24: an 80-byte header whose
// word +76 is the size of the body that follows, until a zero word. A mesh whose two bits are both set is left as is.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sdk/shinobi_fpu.h"

namespace vs2::game::sdk {
namespace {

using shinobi::pop_word;
using shinobi::push_word;

constexpr uint32_t kSetBitsLiteral = 0x0C03FD76;     // mov.w: 128
constexpr uint32_t kClearMaskLiteral = 0x0C03FD78;   // mov.w: 192
constexpr uint32_t kFirstMesh = 24, kMeshHeaderBytes = 80, kMeshBodySize = 76;

uint32_t literal_word(uint32_t address) { return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(address))); }

// 0C03FD00: every mesh from r4: unless (word & r5) == r5, word = (word & ~r5) | r6.
void set_mesh_bits(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    uint32_t& mesh = r[4];
    r[1] = ~r[5];
    for (;;) {
        r[7] = mesh;
        r[2] = R32(r[7]) & r[5];
        cpu.t = r[2] == r[5];
        mesh += kMeshHeaderBytes;
        if (!cpu.t) {
            r[2] = R32(r[7]);
            r[2] &= r[1];
            r[2] |= r[6];
            W32(r[7], r[2]);
        }
        r[0] = kMeshBodySize;
        r[3] = R32(r[7] + r[0]);
        mesh += r[3];
        r[7] = R32(mesh);
        cpu.t = r[7] == 0;
        if (cpu.t) return;
        loop_back_edge(0x0C03FD02);
    }
}

// The common prologue: r14 = model (saved); false when the model has no meshes to change (r14 restored).
bool open_model(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    push_word(r[14], r[15]);
    r[14] = r[4];
    r[3] = R32(r[14]);
    cpu.t = static_cast<int32_t>(r[3]) >= 0;
    if (cpu.t) {
        r[1] = R32(r[14] + kFirstMesh);
        cpu.t = r[1] == 0;
        if (!cpu.t) return true;
    }
    r[14] = pop_word(r[15]);
    return false;
}

}  // namespace

// 0C03FCA0: bits 7..6 of every mesh's PCW become 10.
void model_meshes_set_pcw_bit7(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    if (!open_model(cpu)) return;
    r[6] = literal_word(kSetBitsLiteral);
    r[4] = r[14];
    r[4] += kFirstMesh;
    r[5] = r[6];
    r[5] += 64;
    r[14] = pop_word(r[15]);
    set_mesh_bits(cpu);
}

// 0C03FCB8: the middle of the routine above (r5 = r5 + 64, r14 popped from the stack, then the mesh loop).
void model_meshes_set_pcw_bits_tail(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    r[5] += 64;
    r[14] = pop_word(r[15]);
    set_mesh_bits(cpu);
}

// 0C03FCC8 (four nops, then 0C03FCD0): bits 7..6 of every mesh's PCW become 00.
void model_meshes_clear_pcw_bits(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    if (!open_model(cpu)) return;
    r[4] = r[14];
    r[5] = literal_word(kClearMaskLiteral);
    r[4] += kFirstMesh;
    r[6] = 0;
    r[14] = pop_word(r[15]);
    set_mesh_bits(cpu);
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C03FCA0, sdk_libshinobi_leaf_33, game::sdk::model_meshes_set_pcw_bit7)
VS2_GAME_FUNCTION(0x0C03FCB8, sdk_libshinobi_leaf_20, game::sdk::model_meshes_set_pcw_bits_tail)
VS2_GAME_FUNCTION(0x0C03FCC8, sdk_libshinobi_leaf_36, game::sdk::model_meshes_clear_pcw_bits)
