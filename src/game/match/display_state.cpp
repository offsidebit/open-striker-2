// The display state byte at 0C35DEB7 (its readers pick a banner/pose by it)
// and the random variant byte 0C35DEC1 that comes with some states.
//
// match_pick_display_state derives the state from the match end code (u8 at +156 of the
// context's +8 record), the result kind (+4 of that record) and, for some
// kinds, from bytes of the records at context +0x10 / +0x14 and +0x04. The
// meaning of the individual codes is not established; the values are the
// original's.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kDisplayState = 0x0C35DEB7;    // u8
constexpr uint32_t kVariant = 0x0C35DEC1;         // u8, random 0..3 or 0..1
constexpr uint32_t kRepeatCount = 0x0C35DEC2;     // s8, counted up in end code 1
constexpr uint32_t kRandomAbs = 0x0C10AA1C;       // rand_float_abs()

// Sets the state and draws the variant: (random * 100) / `divisor`, truncated.
void set_state_with_variant(uint8_t state, float divisor) {
    constexpr float kPercent = 100.0f;
    store<uint8_t>(kDisplayState, state);
    const float random = call_game<float>(kRandomAbs) * kPercent;
    store<uint8_t>(kVariant, static_cast<uint8_t>(op_ftrc(random / divisor)));
}

void set_state(uint8_t state) { store<uint8_t>(kDisplayState, state); }

}  // namespace

void pick_display_state(ContextPointer context) {
    constexpr uint32_t kResultRecord = 0x08, kEndCode = 156, kResultKind = 4;
    constexpr uint8_t kIdle = 15;
    GuestFrame frame(8);    // fr15 and pr
    const uint32_t result = load<uint32_t>(context.address + kResultRecord);
    switch (load<uint8_t>(result + kEndCode)) {
        case 0: {
            const uint8_t current = load<uint8_t>(kDisplayState);
            switch (load<uint32_t>(load<uint32_t>(context.address + kResultRecord) + kResultKind)) {
                case 0:
                    if (current != kIdle) set_state_with_variant(kIdle, 25.0f);
                    break;
                case 1: set_state(14); break;
                case 2: set_state(13); break;
                case 4: set_state(11); break;
                case 10: set_state(5); break;
                case 3: set_state(0); break;
                case 5:
                case 6:
                case 7: {
                    const uint8_t code = load<uint8_t>(load<uint32_t>(context.address + 0x14) + 125);
                    if (code == 0 || code == 2 || code == 3) {
                        set_state(10);
                    } else if (code == 4 || code == 8) {
                        set_state(2);
                    } else if (current != 6) {
                        set_state_with_variant(6, 50.0f);
                    }
                    break;
                }
                case 8:
                case 9:
                    switch (load<uint8_t>(load<uint32_t>(context.address + 0x10) + 88)) {
                        case 7: set_state(2); break;
                        case 8: set_state(7); break;
                        case 9: set_state(1); break;
                        default: set_state(8); break;
                    }
                    break;
                default: break;
            }
            break;
        }
        case 2: set_state_with_variant(9, 50.0f); break;
        case 3:
        case 5:
        case 7: set_state(3); break;
        case 6: set_state(5); break;
        case 4: set_state(4); break;
        case 1: {
            // Counts the frames in this end code; after 15 the state follows the
            // byte at the start of the context's +4 record.
            constexpr uint8_t kRepeatLimit = 15;
            const int8_t count = load<int8_t>(kRepeatCount);
            store<int8_t>(kRepeatCount, static_cast<int8_t>(count + 1));
            if (static_cast<uint8_t>(count) < kRepeatLimit) {
                set_state(12);
                break;
            }
            switch (load<int8_t>(load<uint32_t>(context.address + 0x04))) {
                case 1: set_state(6); break;
                case 2: set_state(13); break;
                case 3: set_state(0); break;
                default: set_state(kIdle); break;
            }
            break;
        }
        default: break;
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C10BE36, match_pick_display_state, game::match::pick_display_state)
