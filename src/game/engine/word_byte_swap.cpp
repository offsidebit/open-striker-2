// Byte-order swap of a buffer of 32-bit words in place (the maple receive code turns the big-endian words of a
// device answer around with it: input/maple_receive.cpp, input/maple_unit_state.cpp).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {

// util_swap_bytes_loop: reverses the four bytes of each of `count` words at `words`. A count of 0 runs 2^32 times
// like the original's dt loop. Returns 0.
uint32_t swap_word_bytes(uint32_t words, uint32_t count) {
    for (;;) {
        const uint32_t word = load<uint32_t>(words);
        store<uint32_t>(words, word >> 24 | (word >> 8 & 0xFF00) | (word << 8 & 0xFF0000) | word << 24);
        words += 4;
        if (--count == 0) break;
        loop_back_edge(0x0C05AB68);
    }
    g_cpu.t = 1;   // dt reached zero
    return 0;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C05AB68, util_swap_bytes_loop, game::engine::swap_word_bytes)
