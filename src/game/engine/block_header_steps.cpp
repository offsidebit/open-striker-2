// Command handlers of the matrix leaf routines' command stream (near gfx_mtx_leaf_127/121): each is entered
// with the stream pointer in r4 and returns it advanced past the command, a private register protocol, so all are
// rewritten at register level.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kHeaderWord = 0x0C045E3C;   // word in the code area: the header's clamped value times 4

}  // namespace

// util_skip_4_bytes: a four-byte command with no effect; r4 += 4.
void skip_4_bytes(Sh4Ctx& cpu) { cpu.r[4] += 4; }

// util_skip_2_bytes: a two-byte command with no effect; r4 += 2.
void skip_2_bytes(Sh4Ctx& cpu) { cpu.r[4] += 2; }

// util_read_u16_skip_fdiv: the four-byte command whose signed halfword at r4 + 2 is a divisor: fr3 = 1 / value
// (fr0 = the value as a float, FPUL and r0 the halfword), r4 += 4.
void read_reciprocal(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    float* const f = cpu.fr.f;
    r[0] = static_cast<uint32_t>(static_cast<int32_t>(bus::load<int16_t>(r[4] + 2)));
    r[4] += 4;
    cpu.fpul = r[0];
    f[0] = static_cast<float>(static_cast<int32_t>(cpu.fpul));
    f[3] = 1.0f;
    f[3] /= f[0];
}

// util_read_block_header: reads the signed halfword at r4 + 2, clamps it (values from 17 on become 10, 9..16
// become 9, smaller ones stay), stores it times 4 at 0C045E3C and advances r4 by 4. Leaves the original's r0 (the
// stored word), r1 (the word's address) and T (its last cmp/ge).
void read_block_header(Sh4Ctx& cpu) {
    uint32_t* const r = cpu.r;
    int32_t value = bus::load<int16_t>(r[4] + 2);
    if (value >= 17) {
        cpu.t = 1;
        value = 10;
    } else {
        cpu.t = value >= 9;
        if (cpu.t) value = 9;
    }
    r[0] = static_cast<uint32_t>(value) << 2;
    r[1] = kHeaderWord;
    bus::store<uint32_t>(kHeaderWord, r[0]);
    r[4] += 4;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C045C64, util_skip_4_bytes, game::engine::skip_4_bytes)
VS2_GAME_FUNCTION(0x0C045C68, util_read_block_header, game::engine::read_block_header)
VS2_GAME_FUNCTION(0x0C045C60, util_skip_2_bytes, game::engine::skip_2_bytes)
VS2_GAME_FUNCTION(0x0C045C94, util_read_u16_skip_fdiv, game::engine::read_reciprocal)
