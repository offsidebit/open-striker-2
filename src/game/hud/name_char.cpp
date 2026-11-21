// hud_set_name_char: one character of a HUD name table.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sh4ctx.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kSlotBytes = 30;                // table: one byte per slot from +30
constexpr uint32_t kFirstChars = 0x0C17AEE0;       // u32 per slot: the character
constexpr uint32_t kAlternateChars = 0x0C17AEE8;   // u32 per slot: the character used when the pair collides
constexpr uint32_t kPushBytes = 0x0C076600;        // snd_queue_push_bytes(queue, count, value)
constexpr uint32_t kMaskBase = 0xFFFFFF85;         // -123: ORed with the slot * 16, then inverted

}  // namespace

// hud_set_name_char @0C107966: stores the slot's character at table[30 + slot]; when the first two slot
// bytes (+30, +31) are then equal it stores the slot's alternate character instead. Then queues a byte
// for the sound code: queue = the slot (as a signed byte), one byte, value ~(-123 | slot * 16).
void set_name_char(uint32_t table, uint32_t slot) {
    const uint32_t index = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(slot)));
    store<uint8_t>(table + kSlotBytes + index, static_cast<uint8_t>(load<uint32_t>(kFirstChars + 4 * index)));
    if (load<int8_t>(table + kSlotBytes) == load<int8_t>(table + kSlotBytes + 1)) {
        store<uint8_t>(table + kSlotBytes + index, static_cast<uint8_t>(load<uint32_t>(kAlternateChars + 4 * index)));
    }
    tail_call_game(kPushBytes, index, 1u, ~(kMaskBase | (slot << 4)));
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C107966, hud_set_name_char, game::hud::set_name_char)
