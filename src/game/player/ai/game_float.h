// A float given by its raw bit pattern (the AI helpers write the game's constants that way).
#pragma once
#include <cstdint>
#include <cstring>

namespace vs2::game::player {

inline float game_float(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

}  // namespace vs2::game::player
