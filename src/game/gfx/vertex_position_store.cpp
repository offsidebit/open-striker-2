// Position store of the model vertex emitter: the emitter keeps the vertex position it just computed in three
// float registers and calls this to write it into the 32-byte vertex records it is building.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kOddVertexZ = 12;     // z of the vertex 4..12 bytes into the block (odd counter)
constexpr uint32_t kEvenVertexZ = 36;    // z of the vertex 28..36 bytes into the block (even counter)
constexpr uint32_t kCoordinateBytes = 4;

}  // namespace

// Writes the position (x, y, z) held in fr13, fr14 and fr15 - the emitter's working registers, not arguments -
// to the vertex at `block`: z at +12 / +36, y and x in the words before it, +12 when the emitter's vertex
// counter (r0 on entry, also not an argument) is odd and +36 when it is even. The z, y, x order of the stores is
// the original's.
void vertex_position_store(uint32_t /*unused*/, uint32_t /*unused*/, uint32_t block) {
    const uint32_t counter = g_cpu.r[0];
    const float x = g_cpu.fr.f[13], y = g_cpu.fr.f[14], z = g_cpu.fr.f[15];
    const uint32_t zOffset = (counter & 1) == 0 ? kEvenVertexZ : kOddVertexZ;
    store<float>(block + zOffset, z);
    store<float>(block + zOffset - kCoordinateBytes, y);
    store<float>(block + zOffset - 2 * kCoordinateBytes, x);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C03C30C, vertex_position_store, game::gfx::vertex_position_store)
