// Declarations shared between the engine rewrites.
#pragma once
#include <cstdint>
#include <cstring>

namespace vs2::game::engine {

// Forward byte copy; does nothing for counts <= 0.
void copy_bytes(uint32_t source, uint32_t destination, int32_t count);

// A single-precision constant given by its exact bit pattern (the game's decimal constants
// are not always the nearest float to the number they look like).
inline float float_from_bits(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

}  // namespace vs2::game::engine
