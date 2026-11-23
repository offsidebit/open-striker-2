// Headings are binary angles: 65536 units per turn, kept in the low 16 bits of a word.
#pragma once
#include <cstdint>

namespace vs2::game::math {

// Distance between two headings the short way round, 0 .. 32768 (half a turn). Only the low 16 bits of each
// heading count, so a sign-extended halfword and a raw word give the same result.
inline uint32_t heading_gap(uint32_t a, uint32_t b) {
    const int32_t difference = static_cast<int16_t>(a - b);
    return static_cast<uint32_t>(difference >= 0 ? difference : -difference);
}

}  // namespace vs2::game::math
