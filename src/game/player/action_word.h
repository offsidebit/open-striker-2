// The 16-bit action word of the player code: a 10-bit object index at the top, a 5-bit mode and a side bit (bit 0 of
// the low byte). The field descriptors are those the compiler's bitfield helpers take: the bit offset from the top in
// the high byte, the width in the low byte.
#pragma once
#include <cstdint>

#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::player {

constexpr uint32_t kActionIndexField = 0x000A;
constexpr uint32_t kActionModeField = 0x0A05;
constexpr uint32_t kActionSideField = 0x0F01;

// The object index of the action word at `action`.
inline uint32_t action_index(uint32_t action) { return bitfield_extract_s16(action, kActionIndexField); }

// Copies an action word field by field (index, mode, side), as the original does with bfswu.
inline void copy_action_word(uint32_t to, uint32_t from) {
    bitfield_store_u16(to, kActionIndexField, bitfield_extract_s16(from, kActionIndexField));
    bitfield_store_u16(to, kActionModeField, bitfield_extract_s16(from, kActionModeField));
    bitfield_store_u16(to, kActionSideField, static_cast<uint32_t>(load<int8_t>(from)) & 1);
}

}  // namespace vs2::game::player
