// The per-frame distance update of a ball AI record's current entry. It stores the heading from the ball to the
// entry and the entry's distance, and switches the record to a close-range action descriptor (96-byte rows of
// the table at 0C135AE4) once the ball is near enough.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kBallEntryHeading = 0x0C0B140C;  // ball_entry_heading(record) -> heading
constexpr uint32_t kBallDistance = 0x0C0B13A8;      // ball_dist_to_point(record) -> float

// Action descriptors, by byte offset into the table.
constexpr uint32_t kActionTable = 0x0C135AE4;
constexpr uint32_t kActionIdle = 2784;
constexpr uint32_t kActionsBeforeClose[] = {0, 96, 576, 672};
constexpr uint32_t kActionClose = 384;
constexpr uint32_t kActionNearA = 7872, kActionNearB = 7968;
constexpr uint32_t kActionNear = 8064;
constexpr uint32_t kActionHeld = 8160;   // caps the entry distance at kNearDistance

// Ball AI record.
constexpr uint32_t kEntryIndex = 132;    // u8: current 44-byte entry (entries start at the record)
constexpr uint32_t kEntrySize = 44;
constexpr uint32_t kAction = 136;        // word: current action descriptor
constexpr uint32_t kHeading = 148;       // word: heading from the ball to the entry
constexpr uint32_t kHoldMode = 304;      // u8
constexpr uint32_t kHoldTimer = 308;     // word
constexpr uint32_t kEntryDistance = 8;   // float in the entry
constexpr uint32_t kEntryCode = 37;      // s8
constexpr uint32_t kEntryPlayer = 39;    // s8: player slot

constexpr uint32_t kContextOptions = 24;  // context word: options record; u8 +10 is the mode
constexpr uint32_t kOptionsMode = 10;
constexpr uint8_t kModeHold = 5;
constexpr uint32_t kContextPlayers = 196;
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kAiStance = 766;      // u8: 3 allows the close-range switch
constexpr uint8_t kStanceClose = 3;

constexpr float kCloseDistance = 0x1.833332p+3f;  // game value 12.0999994 (0x41419999)
constexpr float kNearDistance = 10.0f;

uint32_t action_row(uint32_t offset) { return kActionTable + offset; }

}  // namespace

// ball_entry_distance_action_swap @0C0B1578
void entry_distance_action_swap(uint32_t record, ContextPointer context) {
    const SavedMacl savedMacl;
    GuestFrame frame(28);   // four registers, pr, MACL and the entry player's AI record at frame[0]
    const uint32_t action = load<uint32_t>(record + kAction);
    const uint32_t entry = record + multiply_u16(kEntrySize, load<uint8_t>(record + kEntryIndex));
    if (action == action_row(kActionIdle)) return;
    if (load<uint8_t>(load<uint32_t>(context.address + kContextOptions) + kOptionsMode) == kModeHold &&
        load<int8_t>(entry + kEntryCode) == 0 && load<uint8_t>(record + kHoldMode) == 1 &&
        load<uint32_t>(record + kHoldTimer) == 0) {
        return;
    }

    const uint32_t player = load<uint32_t>(context.address + kContextPlayers + 4 * load<int8_t>(entry + kEntryPlayer));
    store<uint32_t>(frame[0], load<uint32_t>(player + kPlayerAi));
    store<uint32_t>(record + kHeading, call_game<uint32_t>(kBallEntryHeading, record));
    store<float>(entry + kEntryDistance, call_game<float>(kBallDistance, record));

    if (kCloseDistance > load<float>(entry + kEntryDistance) &&
        load<uint8_t>(load<uint32_t>(frame[0]) + kAiStance) == kStanceClose) {
        bool beforeClose = false;
        for (const uint32_t offset : kActionsBeforeClose) beforeClose = beforeClose || action == action_row(offset);
        if (beforeClose) {
            store<uint32_t>(record + kAction, action_row(kActionClose));
            return;
        }
    }
    if (kNearDistance > load<float>(entry + kEntryDistance) &&
        (action == action_row(kActionNearA) || action == action_row(kActionNearB))) {
        store<uint32_t>(record + kAction, action_row(kActionNear));
        return;
    }
    if (load<float>(entry + kEntryDistance) > kNearDistance &&
        load<uint32_t>(record + kAction) == action_row(kActionHeld)) {
        store<float>(entry + kEntryDistance, kNearDistance);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B1578, ball_entry_distance_action_swap, game::player::entry_distance_action_swap)
