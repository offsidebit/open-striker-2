// The action word of the player code and the pair its choice starts from. Both are kept in the original's 16-bit
// layout, because player records and the program's preset tables hold them too.
#pragma once
#include <cstdint>

#include "guest.h"

namespace vs2::game::player {

inline uint32_t widen_byte(int8_t value) { return static_cast<uint32_t>(static_cast<int32_t>(value)); }

// What a player is told to do: an object (the action, 10 bits at the top), a mode (5 bits) and a side bit.
struct ActionWord {
    uint16_t bits = 0;

    uint32_t index() const { return bits >> 6; }
    uint32_t mode() const { return (bits >> 1) & 0x1F; }
    uint32_t side() const { return bits & 1; }
    void set_index(uint32_t index) { bits = static_cast<uint16_t>((bits & 0x003F) | (index << 6)); }
    void set_mode(uint32_t mode) { bits = static_cast<uint16_t>((bits & 0xFFC1) | ((mode & 0x1F) << 1)); }
    void set_side(uint32_t side) { bits = static_cast<uint16_t>((bits & 0xFFFE) | (side & 1)); }
};

// The action word stored at an address: a preset of the program or an entry of a table.
inline ActionWord action_word_at(uint32_t address) { return {load<uint16_t>(address)}; }

// The pair that picks an action from a table: a zone code (the direction, 0 to 8) and which half of the table.
struct ActionChoice {
    int8_t zone = 0;
    int8_t half = 0;
};

}  // namespace vs2::game::player
