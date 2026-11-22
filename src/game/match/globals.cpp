// Small setters of match-state globals.
//
// The globals are only known by the functions that write them; the names
// below say what the code does with them, not what they mean in the game.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {

// match_clear_slot_flag: clears word `slot` of the flag table at 0C25B744.
void clear_slot_flag(uint32_t slot) {
    constexpr uint32_t kSlotFlags = 0x0C25B744;
    store<uint32_t>(kSlotFlags + 4 * slot, 0);
}

// match_clear_ball_state: zeroes five words of ball state and sets the word
// at 0C2E675C to 1. 0C2E677C is also the flag camera::pick_parameter tests.
void clear_ball_state() {
    constexpr uint32_t kClearedWords[] = {0x0C2E677C, 0x0C2E676C, 0x0C2E6768, 0x0C2E6770, 0x0C2E6774};
    constexpr uint32_t kSetWord = 0x0C2E675C;
    for (const uint32_t address : kClearedWords) store<uint32_t>(address, 0);
    store<uint32_t>(kSetWord, 1);
}

// match_set_state_bytes: stores a mode byte and three parameter bytes.
//
// Mode 1 given while the stored mode already is 1 raises the "repeated" byte
// (it is cleared otherwise). Mode 2 is not stored: it resets the stored mode to
// 0 and raises a separate byte instead. The three parameters are stored as
// they come.
void set_state_bytes(uint32_t mode, uint32_t value1, uint32_t value2, uint32_t value3) {
    constexpr uint32_t kMode = 0x0C2E4718;        // int8
    constexpr uint32_t kRepeated = 0x0C2E4719;    // 1 when mode 1 was set twice in a row
    constexpr uint32_t kValue1 = 0x0C2E471A, kValue2 = 0x0C2E471B, kValue3 = 0x0C2E471C;
    constexpr uint32_t kMode2 = 0x0C2E471D;       // 1 when mode 2 was requested
    constexpr int8_t kModeRepeatable = 1, kModeSpecial = 2;

    // Only the low byte of the mode counts.
    const int8_t newMode = static_cast<int8_t>(mode);
    const bool repeated = load<int8_t>(kMode) == kModeRepeatable && newMode == kModeRepeatable;
    store<uint8_t>(kRepeated, repeated ? 1 : 0);
    if (newMode == kModeSpecial) {
        store<uint8_t>(kMode, 0);
        store<uint8_t>(kMode2, 1);
    } else {
        store<uint8_t>(kMode, static_cast<uint8_t>(mode));
        store<uint8_t>(kMode2, 0);
    }
    store<uint8_t>(kValue1, static_cast<uint8_t>(value1));
    store<uint8_t>(kValue2, static_cast<uint8_t>(value2));
    store<uint8_t>(kValue3, static_cast<uint8_t>(value3));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0A496A, match_clear_slot_flag, game::match::clear_slot_flag)
VS2_GAME_FUNCTION(0x0C0B59CC, match_clear_ball_state, game::match::clear_ball_state)
VS2_GAME_FUNCTION(0x0C0C85FA, match_set_state_bytes, game::match::set_state_bytes)
