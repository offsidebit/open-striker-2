// Small leaf helpers: a BCD byte to binary, the byte-swapped halfword accessors the memory card driver installs
// for byte-reversed mode (vmu_set_mode_handlers; util_read_u16_offset / util_write_u16_offset are the plain ones),
// and the do-nothing hook the main loop hands to game_main_init.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kHighDigitMask = 0xF0, kLowDigitMask = 0x0F;

// swap.b: the two low bytes of a word exchanged (the high halfword is dropped by every user here).
uint16_t swap_bytes(uint32_t value) { return static_cast<uint16_t>(((value & 0xFF) << 8) | ((value >> 8) & 0xFF)); }

}  // namespace

// engine_nibble_index_from_byte @0C02FE98: the packed BCD byte `value` as a number, 10 * high digit + low digit
// (0..99 for valid BCD). The byte is sign-extended first; the masks keep only its two digits.
uint32_t bcd_byte_to_binary(uint32_t value) {
    const int32_t byte = static_cast<int8_t>(value);
    const int32_t high = (byte & static_cast<int32_t>(kHighDigitMask)) >> 4;
    return static_cast<uint32_t>(high * 10 + (byte & static_cast<int32_t>(kLowDigitMask)));
}

// engine_read_u16_swapped @0C052628: the halfword at base + offset with its two bytes exchanged.
uint32_t read_u16_swapped(uint32_t base, uint32_t offset) {
    return swap_bytes(static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(base + offset))));
}

// engine_swap_low_bytes_add @0C05263A: stores `value` at base + offset as a halfword with its two bytes exchanged.
void write_u16_swapped(uint32_t base, uint32_t offset, uint32_t value) { store<uint16_t>(base + offset, swap_bytes(value)); }

// engine_return_zero @0C10D1DE: returns 0 (the hook game_main_loop passes to game_main_init).
uint32_t null_hook() { return 0; }

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C02FE98, engine_nibble_index_from_byte, game::engine::bcd_byte_to_binary)
VS2_GAME_FUNCTION(0x0C052628, engine_read_u16_swapped, game::engine::read_u16_swapped)
VS2_GAME_FUNCTION(0x0C05263A, engine_swap_low_bytes_add, game::engine::write_u16_swapped)
VS2_GAME_FUNCTION(0x0C10D1DE, engine_return_zero, game::engine::null_hook)
