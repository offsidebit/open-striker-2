// Decides how far a player may turn towards a target and reports the stage reached.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kOwnerOffset = 0xD00;              // word of a player: the record it points to (3328)
constexpr uint32_t kSlotByte = 14;                    // signed byte of the second player: its slot
constexpr uint32_t kPartnerSlotByte = 15;             // signed byte of the second player: partner slot
constexpr uint32_t kContextSlotRecords = 76;          // in the context: words indexed by slot
constexpr uint32_t kContextIndexRecords = 196;        // in the context: words indexed by a slot record's index
constexpr uint32_t kSlotRecordIndex = 776;            // word of a slot record: index into the second table
constexpr uint32_t kSlotRecordValue = 88;             // word of a slot record: copied into the first record
constexpr uint32_t kOwnerHeading = 132;               // halfword of an owner record: heading (also a word, see below)
constexpr uint32_t kPartnerHeading = 124;             // halfword of the partner's owner record: heading
constexpr uint32_t kFirstValue = 4;                   // word of the first record: value, also written at the end
constexpr uint32_t kFirstLevel = 0;                   // byte of the first record: level 0..2 picks the ratio
constexpr uint32_t kNoStage = 19;                     // stage value meaning "nothing happened"
constexpr uint32_t kStageAccept = 6;                  // stage value when the turn is allowed
constexpr float kAnglesPerDegree = 0x1.6C16C0p+7f;    // game value 182.044434 (65536 / 360)
constexpr float kRatioLevel0 = 0x1.4p+0f;             // 1.25
constexpr float kRatioLevel1 = 0x1.333332p+0f;        // game value 1.19999993
constexpr float kRatioLevel2 = 0x1.266666p+0f;        // game value 1.14999998
constexpr float kRatioOther = 0x1.199998p+0f;         // game value 1.0999999
constexpr float kDegreesKind1 = 135.0f;
constexpr float kDegreesKind2 = 112.5f;
constexpr uint32_t kRefreshFunction = 0x0C0E7654;     // (record, stage)
constexpr uint32_t kStageFunction = 0x0C07BF82;       // (first, second, &stage): non-zero when it decided the stage
constexpr uint32_t kFallbackFunction = 0x0C07C004;    // (second): value to store when the stage function decided
constexpr uint32_t kKindFunction = 0x0C07C254;        // (first, second): kind 0..3, low byte

}  // namespace

// Turn gate between two players: refreshes the second player's owner record, then either lets the stage function
// decide (storing the fallback value) or, from the kind the kind function reports and the heading difference
// between the owner and the partner's owner, accepts the turn (stage 6) or not (stage 0). The first record's
// word at +4 receives the slot record's value first and the owner's heading word at the end (only for stages
// below 19).
void turn_gate(uint32_t first, uint32_t second, ContextPointer context) {
    GuestFrame frame(20);  // three saved registers, return address and one local word
    const uint32_t ctx = context.address;
    const uint32_t owner = load<uint32_t>(second + kOwnerOffset);
    const int32_t slot = load<int8_t>(second + kSlotByte);
    const uint32_t slotRecord = load<uint32_t>(ctx + kContextSlotRecords + 4 * static_cast<uint32_t>(slot));
    store<uint8_t>(frame[0], static_cast<uint8_t>(kNoStage));
    store<uint32_t>(first + kFirstValue, load<uint32_t>(slotRecord + kSlotRecordValue));
    call_game<void>(kRefreshFunction, owner, 0);

    uint32_t value;
    if (call_game<uint32_t>(kStageFunction, first, second, frame[0]) != 0) {
        value = call_game<uint32_t>(kFallbackFunction, second);
    } else {
        const uint32_t kind = call_game<uint32_t>(kKindFunction, first, second) & 0xFF;
        if (kind != 0) {
            const int32_t partnerSlot = load<int8_t>(second + kPartnerSlotByte);
            const uint32_t partnerSlotRecord =
                load<uint32_t>(ctx + kContextSlotRecords + 4 * static_cast<uint32_t>(partnerSlot));
            const uint32_t index = load<uint32_t>(partnerSlotRecord + kSlotRecordIndex);
            const uint32_t partnerRecord = load<uint32_t>(ctx + kContextIndexRecords + 4 * index);
            const uint32_t partnerOwner = load<uint32_t>(partnerRecord + kOwnerOffset);
            const int32_t difference = static_cast<int16_t>(
                load<int16_t>(owner + kOwnerHeading) - load<int16_t>(partnerOwner + kPartnerHeading));
            const int32_t magnitude = difference >= 0 ? difference : -difference;
            const int32_t angle = static_cast<int32_t>(static_cast<uint32_t>(magnitude) & 0xFFFF);

            float ratio;
            switch (load<uint8_t>(first + kFirstLevel)) {
                case 0: ratio = kRatioLevel0; break;
                case 1: ratio = kRatioLevel1; break;
                case 2: ratio = kRatioLevel2; break;
                default: ratio = kRatioOther; break;
            }
            float degrees;
            if (kind == 1) {
                degrees = kDegreesKind1;
            } else if (kind == 2) {
                degrees = kDegreesKind2;
            } else {
                degrees = 0.0f;
            }
            bool accept = true;
            if (kind != 3) {
                const int32_t limit = static_cast<int32_t>(op_ftrc(degrees * ratio * kAnglesPerDegree));
                accept = angle > limit;
            }
            store<uint8_t>(frame[0], static_cast<uint8_t>(accept ? kStageAccept : 0));
            value = load<uint32_t>(owner + kOwnerHeading);
        } else {
            store<uint8_t>(frame[0], 0);
            value = load<uint32_t>(owner + kOwnerHeading);
        }
    }
    if (load<uint8_t>(frame[0]) < kNoStage) {
        store<uint32_t>(first + kFirstValue, value & 0xFFFF);
        call_game<void>(kRefreshFunction, owner, static_cast<int32_t>(load<int8_t>(frame[0])));
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07BE44, ai_turn_gate, game::player::turn_gate)
