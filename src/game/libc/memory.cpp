// Memory functions of the C library linked into the game (Renesas SH C
// runtime), rewritten by hand. Bindings: see src/game/abi.h.
#include "abi.h"

namespace vs2::game::libc {

// Fills `count` bytes at `dst` with `value`; returns `dst`.
uint32_t memset(uint32_t dst, uint8_t value, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) W8(dst + i, value);
    return dst;
}

}  // namespace vs2::game::libc

VS2_GAME_FUNCTION(0x0C03CE68, mem_set_bytes, game::libc::memset)
