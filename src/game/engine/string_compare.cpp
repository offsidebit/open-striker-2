// strcmp of the C library linked into the game.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {

// Compares two NUL-terminated strings and returns the difference of the first pair of
// characters (signed) that differ, or that ends the first string; 0 when they are equal.
// The original compares a word at a time when both strings are word aligned and then finds
// the deciding byte in the word that differs or holds the second string's terminator; that
// is the same byte as in a plain byte loop, so the result is the same.
int32_t strcmp(uint32_t first, uint32_t second) {
    for (;;) {
        const int32_t a = load<int8_t>(first++);
        const int32_t b = load<int8_t>(second++);
        if (a == 0 || a != b) return a - b;
    }
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C03CD00, strcmp, game::engine::strcmp)
