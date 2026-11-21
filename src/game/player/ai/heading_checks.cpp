// Heading-window checks: is a player's 16-bit heading inside one of the angle windows chosen by the owner's flags?
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kOwnerOffset = 0xD00;           // word of a player: the record it points to (3328)
constexpr uint32_t kSlotRecordIndex = 14;          // signed byte of a player: index into the context's slot records
constexpr uint32_t kPlayerSpeed = 1144;            // float of a player: signed speed
constexpr uint32_t kContextSlotRecords = 76;       // in the context: words indexed by slot
constexpr uint32_t kRecordBaseHeading = 52;        // word of the first argument: heading it is facing
constexpr uint32_t kSlotHeadingOffset = 56;        // halfword of a slot record: heading correction
constexpr uint32_t kSlotForwardWindow = 58;        // byte of a slot record: window selector when speed is positive
constexpr uint32_t kSlotBackwardWindow = 59;       // byte of a slot record: window selector otherwise
constexpr uint32_t kOwnerFlags = 180;              // word of the owner record: flag bits
constexpr uint32_t kFlagQuarterWindows = 0x10;     // owner flag: use the first set of windows
constexpr uint32_t kFlagHalfWindows = 0x02;        // owner flag: use the second set of windows
constexpr uint32_t kAngleNearClassFunction = 0x0C1024AC;  // player_angle_near_class(slot record, heading, 2)
constexpr uint32_t kNearClass = 2;                 // class result that passes

// Heading limits, in 1/65536 turns.
constexpr int32_t kEighth = 8191;
constexpr int32_t kThreeEighthsMinusOne = 24575;
constexpr int32_t kQuarterMinusOne = 16383;
constexpr int32_t kHalfMinusOne = 32767;
constexpr int32_t kThreeQuartersMinusOne = 49151;

}  // namespace

// Tests the corrected heading of `first` (its word at +0x34 plus the slot record's halfword at +0x38, taken as 16
// bits) against angle windows that depend on the owner flags, on the sign of the speed and on the slot record's
// window selector. With neither flag set, asks the angle classifier about the uncorrected heading instead.
// Returns 1 inside the window, else 0.
int32_t heading_window_check(uint32_t first, uint32_t second, ContextPointer context) {
    GuestFrame frame(16);  // two saved registers, return address and one local word
    const uint32_t owner = load<uint32_t>(second + kOwnerOffset);
    const int32_t slot = load<int8_t>(second + kSlotRecordIndex);
    const uint32_t slotRecord = load<uint32_t>(context.address + kContextSlotRecords + 4 * static_cast<uint32_t>(slot));
    const uint32_t baseHeading = load<uint32_t>(first + kRecordBaseHeading);
    const uint32_t heading =
        (baseHeading + static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(slotRecord + kSlotHeadingOffset)))) &
        0xFFFF;
    const auto windowSelector = [&]() {
        const uint32_t selector = load<float>(second + kPlayerSpeed) > 0.0f ? kSlotForwardWindow : kSlotBackwardWindow;
        return load<int8_t>(slotRecord + selector);
    };
    const int32_t value = static_cast<int32_t>(heading);

    if ((load<uint32_t>(owner + kOwnerFlags) & kFlagQuarterWindows) != 0) {
        if (windowSelector() == 0) return (value <= kEighth || value >= kThreeQuartersMinusOne) ? 1 : 0;
        return (value >= kThreeEighthsMinusOne && value <= kThreeQuartersMinusOne) ? 1 : 0;
    }
    if ((load<uint32_t>(owner + kOwnerFlags) & kFlagHalfWindows) != 0) {
        if (windowSelector() == 0) return (value >= 0 && value <= kQuarterMinusOne) ? 1 : 0;
        return (value >= kQuarterMinusOne && value <= kHalfMinusOne) ? 1 : 0;
    }
    const uint32_t cls = call_game<uint32_t>(kAngleNearClassFunction, slotRecord, baseHeading, 2u);
    return cls == kNearClass ? 1 : 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C062E94, ai_heading_window_check, game::player::heading_window_check)
