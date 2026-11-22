// The flag word of an action entry, built for ai_refresh_from_entry. On the way it releases the entry's slot latch
// and, for an eligible entry, sets the player's body-part values for the entry's motion.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kFieldConflict = 0x0C06AD10;   // ai_action_field_conflict(ai, entry) -> 1 on a conflict
constexpr uint32_t kCollectFlags = 0x0C06AB60;    // ai_collect_action_flags(ai, entry, &flags)
constexpr uint32_t kTypeEligible = 0x0C06899A;    // ai_entry_type_eligible(-, motion) -> 1 when eligible
constexpr uint32_t kMarkerFrame = 0x0C06AE04;     // motion_marker_frame(motion) -> float
constexpr uint32_t kSetPartValues = 0x0C0DAE1E;   // player_set_part_values(entry, mask, a, b; c; d on the stack)

// AI record.
constexpr uint32_t kAiMotion = 4;                 // word: the motion record
constexpr uint32_t kAiSlotIndex = 210;            // u16: index into the context's table at +56
constexpr uint32_t kAiFlagB = 220, kAiFlagA = 221;  // u8
constexpr uint32_t kAiPartValue = 248;            // float

// Action entry.
constexpr uint32_t kEntryLatched = 13;            // s8: zero releases the slot latch
constexpr uint32_t kEntrySlot = 14;               // s8: index into the context's slot records at +84
constexpr uint32_t kSlotLatch = 23;               // byte of a slot record

// Motion record.
constexpr uint32_t kMotionKind = 16;              // u8
constexpr uint32_t kMotionRate = 88;              // float
constexpr uint32_t kMotionMarkerLimit = 96;       // float
constexpr uint32_t kMotionClass = 100;            // word
constexpr uint32_t kMotionLength = 116;           // float
constexpr uint8_t kKindCarried = 19;
constexpr uint32_t kClassTwelve = 12;
constexpr float kRateFrames = 16.0f;

constexpr uint32_t kContextSlotTable = 56, kContextSlotRecords = 84;
constexpr uint32_t kSlotTableActive = 17;         // u8 of the slot table entry: 1 sets kFlagSlotActive

// Flag bits.
constexpr uint32_t kFlagSlotActive = 0x1, kFlagA = 0x2, kFlagConflict = 0x4, kFlagPartsSet = 0x8;
constexpr uint32_t kFlagB = 0x100, kFlagCarried = 0x8000;
constexpr uint32_t kMaskClassTwelve = 0x04000000, kMaskOther = 0x02000000;

}  // namespace

// ai_build_entry_flag_word @0C06A9F8: the flags live in the original's frame word, which ai_collect_action_flags
// updates through its pointer.
uint32_t build_entry_flag_word(uint32_t ai, uint32_t entry, ContextPointer context) {
    GuestFrame frame(28);   // two registers, two floats, pr; the flags at frame[0], the part mask at frame[4]
    const uint32_t flags = frame[0];
    store<uint32_t>(flags, 0);
    store<uint32_t>(flags, load<uint8_t>(ai + kAiFlagA) == 1 ? kFlagA : 0);
    store<uint32_t>(flags, load<uint32_t>(flags) | (load<uint8_t>(ai + kAiFlagB) == 1 ? kFlagB : 0));
    const bool conflict = call_game<uint32_t>(kFieldConflict, ai, entry) == 1;
    store<uint32_t>(flags, load<uint32_t>(flags) | (conflict ? kFlagConflict : 0));
    call_game(kCollectFlags, ai, entry, flags);

    if (load<int8_t>(entry + kEntryLatched) == 0) {
        const uint32_t slots = context.address + kContextSlotRecords;
        const uint32_t slot = load<uint32_t>(slots + 4 * load<int8_t>(entry + kEntrySlot));
        store<uint8_t>(slot + kSlotLatch, 0);
        if (load<uint8_t>(load<uint32_t>(ai + kAiMotion) + kMotionKind) == kKindCarried) {
            store<uint32_t>(flags, load<uint32_t>(flags) | kFlagCarried);
        } else {
            store<uint32_t>(flags, load<uint32_t>(flags) & ~kFlagCarried);
        }
    }

    if (call_game<uint32_t>(kTypeEligible, entry, load<uint32_t>(ai + kAiMotion)) == 1) {
        const uint32_t motion = load<uint32_t>(ai + kAiMotion);
        const bool classTwelve = load<uint32_t>(motion + kMotionClass) == kClassTwelve;
        store<uint32_t>(frame[4], classTwelve ? kMaskClassTwelve : kMaskOther);
        float end = load<float>(motion + kMotionLength) - load<float>(motion + kMotionRate) * kRateFrames;
        float marker = call_game<float>(kMarkerFrame, motion);
        if (0.0f > end) end = 0.0f;
        if (marker > load<float>(load<uint32_t>(ai + kAiMotion) + kMotionMarkerLimit)) {
            marker = load<float>(load<uint32_t>(ai + kAiMotion) + kMotionMarkerLimit);
        }
        {
            PushedWords pushed{op_ftrc(marker)};
            const uint32_t length = op_ftrc(load<float>(load<uint32_t>(ai + kAiMotion) + kMotionLength));
            call_game(kSetPartValues, entry, load<uint32_t>(frame[4]), op_ftrc(end), length,
                      load<float>(ai + kAiPartValue));
        }
        store<uint32_t>(flags, load<uint32_t>(flags) | kFlagPartsSet);
    }

    const uint32_t table = load<uint32_t>(context.address + kContextSlotTable);
    const uint32_t tableEntry = load<uint32_t>(table + 4 * load<uint16_t>(ai + kAiSlotIndex));
    if (load<uint8_t>(tableEntry + kSlotTableActive) == 1) {
        store<uint32_t>(flags, load<uint32_t>(flags) | kFlagSlotActive);
    }
    return load<uint32_t>(flags);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06A9F8, ai_build_entry_flag_word, game::player::build_entry_flag_word)
