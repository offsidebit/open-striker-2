// The team's 600-frame period counter and the per-period state it rolls over.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSideTierChanged = 0x0C0ACDF4;  // match_side_tier_changed(side) -> non-zero when changed

// Team record fields.
constexpr uint32_t kSide = 0;                 // s8
constexpr uint32_t kCode = 2;                 // s8; 37 is special
constexpr uint32_t kNewPeriod = 164;          // word: 1 right after a forced roll-over, 0 after a timed one
constexpr uint32_t kRollOverFlag = 168;       // word: 1 after a forced roll-over, cleared otherwise
constexpr uint32_t kPeriodFull = 172;         // word: 1 when the period counter reached exactly 600
constexpr uint32_t kTierChanged = 176;        // word: 1 when the tier byte +284 changed
constexpr uint32_t kRotationPrevious = 180;   // s8
constexpr uint32_t kRotation = 181;           // s8: 0, 1, 2 (wraps at 3)
constexpr uint32_t kRotationSaved = 182;      // s8
constexpr uint32_t kPeriodCounter = 184;      // word: frames in the current period
constexpr uint32_t kFrameCounter = 188;       // word
constexpr uint32_t kTier = 284;               // s8
constexpr uint32_t kModePrevious = 285;       // s8
constexpr uint32_t kMode = 286;               // s8
constexpr uint32_t kModeSaved = 287;          // s8
constexpr uint32_t kModeChoiceB = 288, kModeChoiceA = 289;  // s8
constexpr uint32_t kTierByMode = 328;         // s8 per mode
constexpr int32_t kPeriod = 600;

constexpr uint32_t kTierTable = 0x0C17ADBE;   // three bytes per team code, indexed by the mode
constexpr uint32_t kMaskTable = 0x0C192EDC;   // 44-byte rows; word 0 is a mask tested against the context's +68
constexpr uint32_t kGlobalRecord = 0x0C2E4974;  // pointer to a record whose word +4 is compared with 26

// Context words.
constexpr uint32_t kCtxOptions = 12;  // pointer: per-side 36-byte entries at +36
constexpr uint32_t kCtxState = 8;     // pointer: its first word is a state code
constexpr uint32_t kCtxSideRecords = 92;  // inline array of pointers to records whose first word is a row index
constexpr uint32_t kCtxMask = 68;     // word

uint32_t side_options(ContextPointer context, uint32_t team) {
    const int32_t side = load<int8_t>(team + kSide);
    return load<uint32_t>(context.address + kCtxOptions) + 36 + 36 * static_cast<uint32_t>(side);
}

// Mode choices are fixed when the team's code is 37 or its side's option word +20 is 1.
bool fixed_mode(ContextPointer context, uint32_t team) {
    return load<int8_t>(team + kCode) == 37 || load<uint32_t>(side_options(context, team) + 20) == 1;
}

// The forced roll-over (code at 0C0FFFCC that the original reaches with a branch): advances the rotation (0, 1, 2),
// picks the new mode for it and restarts both counters.
void roll_over(uint32_t team, ContextPointer context) {
    store<uint32_t>(team + kNewPeriod, 1);
    store<int8_t>(team + kRotationSaved, load<int8_t>(team + kRotation));
    const int8_t rotation = static_cast<int8_t>(load<int8_t>(team + kRotation) + 1);
    store<int8_t>(team + kRotation, rotation);
    if (rotation == 3) store<int8_t>(team + kRotation, 0);
    store<int8_t>(team + kModeSaved, load<int8_t>(team + kMode));
    switch (load<int8_t>(team + kRotation)) {
    case 0:
        store<int8_t>(team + kMode, fixed_mode(context, team) ? 0 : load<int8_t>(team + kModeChoiceA));
        break;
    case 1:
        store<int8_t>(team + kMode, fixed_mode(context, team) ? 1 : load<int8_t>(team + kModeChoiceB));
        break;
    case 2:
        if (fixed_mode(context, team)) {
            store<int8_t>(team + kMode, 2);
        } else {
            store<int8_t>(team + kMode, static_cast<int8_t>(load<int8_t>(team + kModeChoiceA) ^ 1));
        }
        break;
    default:
        break;
    }
    store<uint32_t>(team + kFrameCounter, 0);
    store<uint32_t>(team + kPeriodCounter, 0);
    store<uint32_t>(team + kRollOverFlag, 1);
}

}  // namespace

// Counts the frame (+188) and the period (+184). When the period reaches 600 it rolls the per-period bytes over
// (+180 <- +181, +285 <- +286, +287 <- +286), notes whether it ended exactly at 600 (+172) and updates the tier byte
// +284 from the current mode (flagging a change in +176). Then, when the side's tier changed - or, for sides whose
// option byte +24 is 1, when the context mask matches the side's mask-table row, the match state is not 1 and the
// global record's word +4 is below 26 - the rotation is forced forward; otherwise +168 is cleared.
void player_tick_timer_600(uint32_t team, ContextPointer context) {
    const SavedMacl savedMacl;  // the original saves MACL around its call and its mul.l
    {
        constexpr uint32_t kFrameBytes = 16;  // r12, r13, pr and macl
        const GuestFrame frame(kFrameBytes);
        store<uint32_t>(team + kFrameCounter, load<uint32_t>(team + kFrameCounter) + 1);
        const int32_t period = static_cast<int32_t>(load<uint32_t>(team + kPeriodCounter) + 1);
        store<int32_t>(team + kPeriodCounter, period);
        if (period >= kPeriod) {
            store<uint32_t>(team + kNewPeriod, 0);
            store<uint32_t>(team + kFrameCounter, 0);
            store<int8_t>(team + kRotationPrevious, load<int8_t>(team + kRotation));
            store<uint32_t>(team + kPeriodFull,
                            static_cast<int32_t>(load<uint32_t>(team + kPeriodCounter)) == kPeriod ? 1u : 0u);
            store<int8_t>(team + kModePrevious, load<int8_t>(team + kMode));
            store<int8_t>(team + kModeSaved, load<int8_t>(team + kMode));

            int32_t tier;
            if (fixed_mode(context, team)) {
                tier = load<int8_t>(team + kTierByMode + static_cast<uint32_t>(load<int8_t>(team + kModePrevious)));
            } else {
                const int32_t code = load<int8_t>(team + kCode);
                const int32_t mode = load<int8_t>(team + kModePrevious);
                tier = load<uint8_t>(kTierTable + 3 * static_cast<uint32_t>(code) + static_cast<uint32_t>(mode));
            }
            if (load<int8_t>(team + kTier) != tier) {
                store<int8_t>(team + kTier, static_cast<int8_t>(tier));
                store<uint32_t>(team + kTierChanged, 1);
            }
        } else {
            store<uint32_t>(team + kPeriodFull, 0);
            store<uint32_t>(team + kTierChanged, 0);
        }

        bool force = call_game<int32_t>(kSideTierChanged, static_cast<int32_t>(load<int8_t>(team + kSide))) != 0;
        if (!force && load<uint8_t>(side_options(context, team) + 24) == 1) {
            const int32_t side = load<int8_t>(team + kSide);
            const uint32_t sideSlot = context.address + kCtxSideRecords + 4 * static_cast<uint32_t>(side);
            const uint32_t sideRecord = load<uint32_t>(sideSlot);
            const uint32_t row = load<uint32_t>(sideRecord);
            const uint32_t mask = load<uint32_t>(kMaskTable + row * 44);
            force = (load<uint32_t>(context.address + kCtxMask) & mask) != 0 &&
                    load<uint32_t>(load<uint32_t>(context.address + kCtxState)) != 1 &&
                    static_cast<int32_t>(load<uint32_t>(load<uint32_t>(kGlobalRecord) + 4)) < 26;
        }
        if (!force) {
            store<uint32_t>(team + kRollOverFlag, 0);
            return;
        }
    }
    roll_over(team, context);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C1000B2, player_tick_timer_600, game::player::player_tick_timer_600)
