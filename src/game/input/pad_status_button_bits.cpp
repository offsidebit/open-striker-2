// The button word of a pad status block, rebuilt from the status word's bit fields.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::input {

// pad_parse_status_button_bits: bits 18..31 of `status` moved down to bits 8..21, then 0xF0 added when bit 17 is
// set and 0x0F when bit 16 is set.
uint32_t pad_status_button_bits(uint32_t status) {
    constexpr uint32_t kFieldMask = 0x003FFF00;
    constexpr uint32_t kHighNibbleBit = 0x00020000, kLowNibbleBit = 0x00010000;
    constexpr uint32_t kHighNibble = 0xF0, kLowNibble = 0x0F;
    uint32_t buttons = (status >> 10) & kFieldMask;
    if (status & kHighNibbleBit) buttons |= kHighNibble;
    if (status & kLowNibbleBit) buttons |= kLowNibble;
    return buttons;
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C032098, pad_parse_status_button_bits, game::input::pad_status_button_bits)
