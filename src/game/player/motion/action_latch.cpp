// The per-frame "action latch" of an AI state record (+0x22C). Each frame it is cleared and then set again when the
// player's current action is at a point where the AI may act on it: which test applies depends on the kind of the
// action's object, on the record's phase byte (+0xD0, 0..4) and on how long the record has been in that phase. The
// value the latch had the frame before is kept at +0x22D by the state refresh.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kEntryLookup = refs::kEntryLookup;  // returns the animation key entry for (record, player)

// Fields of the AI state record.
constexpr uint32_t kStatePlayer = 0;          // pointer to the player
constexpr uint32_t kStateIndex = 4;           // word: the player's index
constexpr uint32_t kStateFloat148 = 148;      // float
constexpr uint32_t kStatePhase = 208;         // u8: 0..4
constexpr uint32_t kStatePhaseB = 209;        // u8: a second phase byte (4 counts as settled)
constexpr uint32_t kStatePosA = 524;          // two floats, compared with the pair at kStatePosB
constexpr uint32_t kStatePosB = 532;
constexpr uint32_t kStateHeading = 540;       // s16: heading compared with the player's
constexpr uint32_t kStatePhaseTime = 544;     // float: time spent in the current phase
constexpr uint32_t kStateFloat548 = 548;      // float
constexpr uint32_t kStateWord552 = 552;       // word, compared with kStateWord736
constexpr uint32_t kStateLatch = 556;         // u8: the latch this function computes
constexpr uint32_t kStatePrevLatch = 557;     // s8: the latch of the previous frame
constexpr uint32_t kStateFlag572 = 572;       // u8: cleared while the phase is young
constexpr uint32_t kStateKeyRecord = 628;     // inline record handed to the key lookup
constexpr uint32_t kStateOtherObject = 632;   // pointer to an object whose kind byte is tested
constexpr uint32_t kStateRequest = 676;       // s8: a one-frame request, consumed here
constexpr uint32_t kStateWord736 = 736;       // word
constexpr uint32_t kStateFlag740 = 740;       // s8
constexpr uint32_t kStateFlag741 = 741;       // s8
constexpr uint32_t kStateFlag836 = 836;       // u8

// Fields of the player.
constexpr uint32_t kPlayerHeading = 44;        // word: the player's heading
constexpr uint32_t kPlayerActionIndex = 68;    // s16: the current action, index into MatchContext::object_array
constexpr uint32_t kPlayerX = 1136;            // float
constexpr uint32_t kPlayerActionClock = 1184;  // float: position along the current action
constexpr uint32_t kPlayerActionRate = 1192;   // float: frames of the action per frame
constexpr uint32_t kPlayerOwner = 3328;        // pointer: the player's AI state record
constexpr uint32_t kOwnerWord488 = 488;        // word of that record; 32 is the value tested

// Fields of other records.
constexpr uint32_t kObjectKind = 17;           // u8 of an action object
constexpr uint32_t kKeyEntryFrames = 3;        // u8 of a key entry: frames of the key
constexpr uint32_t kMatchStateIndex = 176;     // word of the match state: a player index
constexpr uint32_t kWorldRecord = 14488;       // pointer in the world record
constexpr uint32_t kWorldRecordFloat = 8;      // float of that record, compared by magnitude

// Object kinds that select the tests below.
constexpr uint8_t kKindA = 1, kKindB = 24, kKindC = 26;  // short-phase actions
constexpr uint8_t kKindKeyed = 2;                        // actions whose keys are looked up
constexpr uint8_t kKindOther = 23;                       // kind of the object at kStateOtherObject that counts

// Action indices whose phase-time is compared with a per-frame table of 8-byte rows (the time at row 0).
constexpr int16_t kActionTableA = 4, kActionTableB = 5, kActionTableC = 10, kActionTableD = 11;
constexpr uint32_t kTimeTableA = 0x0C1945EC, kTimeTableB = 0x0C1946FC;
constexpr uint32_t kTimeTableC = 0x0C1947EC, kTimeTableD = 0x0C194954;
constexpr uint32_t kTimeTableRow = 8;

constexpr float kShortTime = 0x1.999998p-3f;      // 0.2 as the game stores it (0x3E4CCCCC)
constexpr float kMediumTime = 2.5f;
constexpr float kLongTime = 4.5f;
constexpr float kYoungPhase = 0x1.199998p+1f;     // 2.2 as the game stores it (0x400CCCCC)
constexpr float kTableTolerance = 0x1.0cccccp+0f;  // 1.05 (0x3F866666)
constexpr float kTableToleranceB = 0x1.0f5c28p+0f;  // 1.06 (0x3F87AE14)
constexpr float kFarOut = 52.5f;
constexpr int32_t kQuarterTurn = 16383;
constexpr int32_t kOwnerWordValue = 32;

void set_latch(uint32_t state) { store<uint8_t>(state + kStateLatch, 1); }

// The action clock rounded up to a whole frame, the way the game does it: truncate, and when that loses a fraction
// truncate the clock plus one instead.
uint32_t action_frame(uint32_t player) {
    const float clock = load<float>(player + kPlayerActionClock);
    const float fraction = clock - static_cast<float>(static_cast<int32_t>(op_ftrc(clock)));
    if (fraction == 0.0f) return op_ftrc(load<float>(player + kPlayerActionClock));
    return op_ftrc(load<float>(player + kPlayerActionClock) + 1.0f);
}

// Whether the other object is of the counted kind and the record's flags agree with it.
bool other_object_counts(uint32_t state) {
    return load<uint8_t>(state + kStateFlag836) == 1 &&
           load<uint8_t>(load<uint32_t>(state + kStateOtherObject) + kObjectKind) == kKindOther;
}

// Whether the latch was set last frame and still holds: the other object counts and the two words agree.
bool latch_still_holds(uint32_t state) {
    return load<int8_t>(state + kStatePrevLatch) == 1 && other_object_counts(state) &&
           load<uint32_t>(state + kStateWord552) == load<uint32_t>(state + kStateWord736);
}

// Whether the current animation key runs out within this frame: its frame count is more than the clock less one
// frame's progress.
bool key_ends_now(uint32_t state, uint32_t player) {
    const uint32_t entry = call_game<uint32_t>(kEntryLookup, state + kStateKeyRecord, player);
    const float remaining = load<float>(player + kPlayerActionClock) - load<float>(player + kPlayerActionRate);
    return static_cast<float>(static_cast<int32_t>(load<uint8_t>(entry + kKeyEntryFrames))) > remaining;
}

bool position_moved(uint32_t state) {
    return !(load<float>(state + kStatePosA) == load<float>(state + kStatePosB)) ||
           !(load<float>(state + kStatePosA + 4) == load<float>(state + kStatePosB + 4));
}

// The table actions: the heading must be within a quarter turn of the player's (or the latch held last frame), and
// the phase time within `tolerance` of the table's time for the current action frame.
void check_action_table(uint32_t state, uint32_t player, uint32_t table, float tolerance) {
    const int32_t delta =
        static_cast<int16_t>(load<int16_t>(state + kStateHeading) - load<uint32_t>(player + kPlayerHeading));
    const int32_t magnitude = static_cast<uint16_t>(delta >= 0 ? delta : -delta);
    if (magnitude >= kQuarterTurn && load<int8_t>(state + kStatePrevLatch) != 1) return;

    const float error =
        load<float>(state + kStatePhaseTime) - load<float>(table + kTimeTableRow * action_frame(player));
    float distance;
    if (0.0f > error) {
        distance = -load<float>(state + kStatePhaseTime) + load<float>(table + kTimeTableRow * action_frame(player));
    } else {
        distance = load<float>(state + kStatePhaseTime) - load<float>(table + kTimeTableRow * action_frame(player));
    }
    if (tolerance > distance) set_latch(state);
}

// Phases 1..3 latch once the phase is younger than the medium time; phase 4 uses the long time.
void check_phase_time(uint32_t state, float phaseTime) {
    switch (load<uint8_t>(state + kStatePhase)) {
    case 4:
        if (kLongTime > phaseTime) set_latch(state);
        break;
    case 3:
    case 2:
    case 1:
        if (kMediumTime > phaseTime) set_latch(state);
        break;
    default:
        break;
    }
}

// Phase 4 of an action of any other kind: like the keyed kind's phase 4 below, but a latch that still holds keeps
// it, and instead of the +548 test it latches when the second phase byte is anything but 4.
void check_other_phase4(uint32_t state, uint32_t player, float phaseTime) {
    if (latch_still_holds(state)) {
        set_latch(state);
        return;
    }
    if (!(kLongTime > phaseTime)) return;
    if (key_ends_now(state, player)) {
        set_latch(state);
        return;
    }
    if (position_moved(state) || load<uint8_t>(state + kStatePhaseB) != 4) {
        set_latch(state);
        return;
    }
    if (other_object_counts(state) && load<int8_t>(state + kStateFlag740) == 1) {
        set_latch(state);
        return;
    }
    if (load<int8_t>(state + kStateRequest) == 1) set_latch(state);
}

void decide_latch(uint32_t state, uint32_t player, uint32_t object, float phaseTime) {
    const uint8_t kind = load<uint8_t>(object + kObjectKind);
    if (kind == kKindA || kind == kKindC || kind == kKindB) {
        switch (load<uint8_t>(state + kStatePhase)) {
        case 4:
            if (kShortTime > phaseTime) set_latch(state);
            if (kMediumTime > phaseTime) store<uint8_t>(state + kStatePhase, 3);
            break;
        case 3:
        case 2:
            if (kShortTime > phaseTime) set_latch(state);
            break;
        case 1:
            if (kMediumTime > phaseTime) set_latch(state);
            break;
        default:
            break;
        }
        return;
    }

    if (kind != kKindKeyed) {
        switch (load<uint8_t>(state + kStatePhase)) {
        case 4:
            check_other_phase4(state, player, phaseTime);
            break;
        case 3:
        case 2:
        case 1:
            if (kMediumTime > phaseTime) set_latch(state);
            break;
        default:
            break;
        }
        return;
    }

    const uint8_t phase = load<uint8_t>(state + kStatePhase);
    if (phase == 4) {
        if (!(kLongTime > phaseTime)) return;
        if (key_ends_now(state, player) || position_moved(state) ||
            load<float>(state + kStateFloat548) > kLongTime ||
            (other_object_counts(state) && load<int8_t>(state + kStateFlag740) == 1) ||
            load<int8_t>(state + kStateRequest) == 1) {
            set_latch(state);
        }
        return;
    }
    if (phase == 0) return;

    if (latch_still_holds(state)) {
        set_latch(state);
        return;
    }
    switch (load<int16_t>(player + kPlayerActionIndex)) {
    case kActionTableA:
        check_action_table(state, player, kTimeTableA, kTableTolerance);
        break;
    case kActionTableB:
        check_action_table(state, player, kTimeTableB, kTableToleranceB);
        break;
    case kActionTableC:
        check_action_table(state, player, kTimeTableC, kTableTolerance);
        break;
    case kActionTableD:
        check_action_table(state, player, kTimeTableD, kTableTolerance);
        break;
    default:
        check_phase_time(state, phaseTime);
        break;
    }
}

}  // namespace

// player_update_action_latch(state): recomputes the action latch of an AI state record (see the top of the file),
// then applies an override that does not depend on the action: for the player the match state names (+176), when
// the word +488 of its player's AI record is 32 and the float +8 of the world's record +14488 is beyond 52.5 either
// way, the latch is set exactly when +148 is under 2.5 and the player's x is beyond 52.5 either way. Finally the
// one-frame request is consumed and +572 is cleared while the phase is younger than 2.2.
void update_action_latch(uint32_t state, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 24;  // pr and five words of locals
    GuestFrame frame(kFrameBytes);
    const MatchContext match(context);

    const uint32_t player = load<uint32_t>(state + kStatePlayer);
    const uint32_t object = load<uint32_t>(match.object_array() + 4 * load<int16_t>(player + kPlayerActionIndex));
    const float phaseTime = load<float>(state + kStatePhaseTime);
    store<uint8_t>(state + kStateLatch, 0);
    if (load<uint8_t>(state + kStatePhase) == 2 && load<int8_t>(state + kStateFlag740) == 0 &&
        load<int8_t>(state + kStateFlag741) == 0) {
        store<uint8_t>(state + kStatePhase, 3);
    }

    decide_latch(state, player, object, phaseTime);

    if (load<uint32_t>(state + kStateIndex) == load<uint32_t>(match.state() + kMatchStateIndex) &&
        load<int32_t>(load<uint32_t>(player + kPlayerOwner) + kOwnerWord488) == kOwnerWordValue &&
        std::fabs(load<float>(load<uint32_t>(match.world() + kWorldRecord) + kWorldRecordFloat)) > kFarOut) {
        const bool latch = kMediumTime > load<float>(state + kStateFloat148) &&
                           std::fabs(load<float>(player + kPlayerX)) > kFarOut;
        store<uint8_t>(state + kStateLatch, latch ? 1 : 0);
    }
    if (load<int8_t>(state + kStateRequest) == 1) store<uint8_t>(state + kStateRequest, 0);
    if (kYoungPhase > load<float>(state + kStatePhaseTime)) store<uint8_t>(state + kStateFlag572, 0);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E77E4, player_update_action_latch, game::player::update_action_latch)
