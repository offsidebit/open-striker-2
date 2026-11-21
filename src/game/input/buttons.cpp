// Button tests on the current control record (the object the caller keeps as its current object).
//
// The record packs two pads into each word: pad 0 in the low halfword, pad 1 in the high halfword. Word +68
// holds button bits, word +60 bits that block buttons. A pad number above 1 tests both pads.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kButtons = 68;   // word: button bits of both pads
constexpr uint32_t kBlockers = 60;  // word: blocking bits of both pads
constexpr uint32_t kPadShift = 16;  // pad 1's bits are 16 above pad 0's

// 1 when `button` is set for one pad (or for either, as 0/1 ORed together, when `pad` > 1) and none of
// `blockers` is set for that pad.
int32_t test_button(ContextPointer control, uint32_t pad, uint32_t button, uint32_t blockers) {
    if (pad > 1) {
        const uint32_t buttons = load<uint32_t>(control.address + kButtons);
        const int32_t low =
            (buttons & button) != 0 && (load<uint32_t>(control.address + kBlockers) & blockers) == 0 ? 1 : 0;
        const int32_t high = ((button << kPadShift) & buttons) != 0 &&
                                     (load<uint32_t>(control.address + kBlockers) & (blockers << kPadShift)) == 0
                                 ? 1
                                 : 0;
        return low | high;
    }
    const uint32_t shift = pad << 4;  // 0 or 16
    if ((load<uint32_t>(control.address + kButtons) & (button << shift)) == 0) return 0;
    return (load<uint32_t>(control.address + kBlockers) & (blockers << shift)) == 0 ? 1 : 0;
}

}  // namespace

// Button bit 2 of `pad`, blocked by bits 0x0703.
int32_t button_4_free(ContextPointer control, uint32_t pad) { return test_button(control, pad, 4, 0x0703); }

// Button bit 1 of `pad`, blocked by bits 0x0705.
int32_t button_2_free(ContextPointer control, uint32_t pad) { return test_button(control, pad, 2, 0x0705); }

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C1157E0, input_button_4_free, game::input::button_4_free)
VS2_GAME_FUNCTION(0x0C115842, input_button_2_free, game::input::button_2_free)
