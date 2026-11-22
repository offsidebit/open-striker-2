// Choice of a player's action byte for an event, and the action-table row it selects.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTestFlags18 = 0x0C0E4C66;     // player_test_flags_0x18(owner) -> nonzero when set
constexpr uint32_t kOwnerCheck = 0x0C067F9C;      // ai_type_range_flag(owner) -> nonzero
constexpr uint32_t kClearLatchWord = 0x0C0EF106;  // player_action_latch_word_clear()
constexpr uint32_t kDefaultAction = 0x0C0EE1E4;   // player_default_action(player) -> action byte
constexpr uint32_t kField78Inactive = 0x0C0E52A4;  // player_get_field78_inactive(owner) -> s8
constexpr uint32_t kField78Active = 0x0C0E52C2;    // player_get_field78_active(owner) -> s8
constexpr uint32_t kTrackPoint = 0x0C071E08;       // match_track_point(world, entry, out x/z) -> 0 when none

// Latch bits shared by all players (byte at 0x0C2CB0E2): action 9 and action 77 are handed out once until cleared.
constexpr uint32_t kActionLatch = 0x0C2CB0E2;
constexpr uint8_t kLatchAction9 = 0x80, kLatchAction77 = 0x01;

// Fields of the record the action is chosen for.
constexpr uint32_t kAnimId = 0x44;          // word: animation id, -1 for none
constexpr uint32_t kAction = 0xC7;          // byte: the chosen action
constexpr uint32_t kBusy = 0xD0;            // s8: nonzero skips the animation rule
constexpr uint32_t kKind = 0x75;            // u8: 3 and 5 select the latched actions
constexpr uint32_t kFlagA = 0x7F, kFlagB = 0x80;  // s8: either at 1 enables the latched actions
constexpr uint32_t kCtxAnimTable = 0x38;    // match context word: animation descriptors by id
constexpr uint32_t kDescClass = 0x11;       // u8 in a descriptor: 8 and 10 are the classes the rule applies to

// Actions with a meaning in this routine.
constexpr uint8_t kActionEventA = 32, kActionEventB = 33;  // events of type 2 and 3
constexpr uint8_t kActionLatched9 = 9, kActionLatched77 = 77, kActionFallback = 8;

// Whether the latched action 9 (kind 3) is available.
bool latch_9_free(uint32_t record) {
    return load<uint8_t>(record + kKind) == 3 && load<uint8_t>(record + kAction) != kActionLatched9 &&
           (load<uint8_t>(kActionLatch) & kLatchAction9) == 0;
}

// Whether the latched action 77 (kind 5) is available.
bool latch_77_free(uint32_t record) {
    return load<uint8_t>(record + kKind) == 5 && load<uint8_t>(record + kAction) != kActionLatched77 &&
           (load<uint8_t>(kActionLatch) & kLatchAction77) == 0;
}

void take_latch(uint32_t record, uint8_t bit, uint8_t action) {
    store<int8_t>(kActionLatch, static_cast<int8_t>(load<int8_t>(kActionLatch) | bit));
    store<uint8_t>(record + kAction, action);
}

}  // namespace

// Chooses the action byte (+0xC7) of `record` for an event of `type` (0C0EDFDE) and returns the row of the action
// table (the word behind `source` +4) for it. Types 2 and 3 select 32 and 33. Otherwise the actions 89, 22, 21 and 20
// are kept; the latched actions 9 and 77 are handed to a record of kind 3 / 5 when the owner's flags or check allow
// and the record's animation is of class 8 or 10, or when the record's flags +0x7F/+0x80 allow; in the second case a
// record that finds neither latch free gets 8 (and the latch word is cleared); everything else asks sub_0c0ee1e4. Rows
// are 60 bytes: actions 5, 7, 8 use row 1, 9 row 2, 77 row 3, 33 row 4, 32 row 5, 89/22/21 row
// 6, 20 row 7, all others row 0.
uint32_t choose_action_row(uint32_t record, uint32_t owner, uint32_t source, uint32_t type, ContextPointer context) {
    constexpr int32_t kNoAnim = -1;
    constexpr uint32_t kSourceTable = 4;   // word in `source`: pointer to the action table pointer
    constexpr uint32_t kRowBytes = 60;
    constexpr uint32_t kSavedBytes = 20;   // four saved registers and the return address

    const int32_t anim = static_cast<int32_t>(load<uint32_t>(record + kAnimId));
    const uint32_t descriptor =
        anim == kNoAnim
            ? source
            : load<uint32_t>(load<uint32_t>(context.address + kCtxAnimTable) + 4 * static_cast<uint32_t>(anim));
    const uint32_t table = load<uint32_t>(load<uint32_t>(source + kSourceTable));
    const uint8_t previous = load<uint8_t>(record + kAction);
    const uint8_t eventType = static_cast<uint8_t>(type);

    const GuestFrame frame(kSavedBytes);
    if (eventType == 2) {
        store<uint8_t>(record + kAction, kActionEventA);
    } else if (eventType == 3) {
        store<uint8_t>(record + kAction, kActionEventB);
    } else if (previous == 89 || previous == 22 || previous == 21 || previous == 20) {
        // kept
    } else {
        enum class Choice { kLatch9, kLatch77, kFallback, kDefault } choice;
        const bool ownerAllows =
            call_game<uint32_t>(kTestFlags18, owner) != 0 || call_game<uint32_t>(kOwnerCheck, owner) != 0;
        const bool animRule =
            ownerAllows && load<int8_t>(record + kBusy) == 0 &&
            static_cast<int32_t>(load<uint32_t>(record + kAnimId)) != kNoAnim &&
            (load<uint8_t>(descriptor + kDescClass) == 10 || load<uint8_t>(descriptor + kDescClass) == 8);
        if (animRule) {
            if (latch_9_free(record)) {
                choice = Choice::kLatch9;
            } else if (latch_77_free(record)) {
                choice = Choice::kLatch77;
            } else {
                choice = Choice::kDefault;
            }
        } else if (load<int8_t>(record + kFlagA) != 1 && load<int8_t>(record + kFlagB) != 1) {
            choice = Choice::kDefault;
        } else if (latch_9_free(record)) {
            choice = Choice::kLatch9;
        } else if (latch_77_free(record)) {
            choice = Choice::kLatch77;
        } else {
            choice = Choice::kFallback;
        }

        switch (choice) {
            case Choice::kLatch9: take_latch(record, kLatchAction9, kActionLatched9); break;
            case Choice::kLatch77: take_latch(record, kLatchAction77, kActionLatched77); break;
            case Choice::kFallback:
                call_game<void>(kClearLatchWord);
                store<uint8_t>(record + kAction, kActionFallback);
                break;
            case Choice::kDefault:
                store<uint8_t>(record + kAction, static_cast<uint8_t>(call_game<uint32_t>(kDefaultAction, owner)));
                break;
        }
    }

    uint32_t row;
    switch (load<uint8_t>(record + kAction)) {
        case 5:
        case 7:
        case 8: row = 1; break;
        case 9: row = 2; break;
        case 77: row = 3; break;
        case 33: row = 4; break;
        case 32: row = 5; break;
        case 89:
        case 22:
        case 21: row = 6; break;
        case 20: row = 7; break;
        default: row = 0; break;
    }
    return table + row * kRowBytes;
}

// The action a player falls back to (player_default_action @0C0EE1E4): 33 (the event action) or 2, decided by the
// move state of the player's AI record:
//  * 7 - 33 when the target is very near (closer than 0.5 for the team's first player, 1 for the others);
//    otherwise, with the world's flag set, the tracked point getting closer and a field +0x78 of 9 on either side:
//    33 under 2, and between 2 and 5 when the current action (code 0 or 382..386: pair value below 64; kind 1 or
//    26: below 54) allows it;
//  * 6 - 33 when the target is nearer than 1; otherwise, with the target heading within a quarter turn of the
//    reference angle, 33 when the target's sideways offset (distance times the sine of its heading off the tracked
//    point's) is at most 1, or between 1 and 2 when the match state's flags (+152, +156) are 1 and the reference
//    record's +20 is above 11.11;
//  * 5 - with the tracked point getting closer and its heading more than about 0.44 turn off the reference angle,
//    33 when the track entry 30 ahead exists and lies more than its distance minus 2 from the reference point.
int32_t player_default_action(uint32_t player, ContextPointer context) {
    constexpr uint32_t kSavedBytes = 40;  // two registers, fr13, fr14, pr and 20 bytes of locals
    constexpr uint32_t kLocalTrackPoint = 12;  // two floats: x, z
    constexpr int32_t kActionPlain = 2;
    constexpr uint32_t kPlayerOwner = 3328;     // pointer: the player's AI state record
    constexpr uint32_t kPlayerTeamPosition = 13;  // s8: index within the team, 0 for its first player
    constexpr uint32_t kOwnerTrackedDistance = 148, kOwnerPrevTrackedDistance = 152;  // floats
    constexpr uint32_t kOwnerTrackedHeading = 132;    // s16
    constexpr uint32_t kOwnerPairValue = 172;      // word
    constexpr uint32_t kOwnerTargetHeading = 540;  // s16
    constexpr uint32_t kOwnerTargetDistance = 544;  // float
    constexpr uint32_t kOwnerAction = 628;         // pointer: the current action record (code +0, kind u8 +17)
    constexpr uint32_t kOwnerMoveState = 964;      // u8
    constexpr uint32_t kWorldReference = 14488;    // pointer: reference record (s16 angle +6, x +8, z +16, +20)
    constexpr uint32_t kWorldFlag = 14680;         // s8
    constexpr uint32_t kStateFlagWord = 152, kStateFlagByte = 156;
    constexpr int32_t kTrackAhead = 30;
    constexpr uint16_t kQuarterTurn = 16383, kWideGap = 28671;
    constexpr int8_t kField78Marked = 9;
    const float kCoincidentSquared = float_from_bits(0x33D6BF94);  // 1e-7
    constexpr float kReferenceHigh = 0x1.638e36p+3f;              // 11.1111097 (0x4131C71B)

    const GuestFrame frame(kSavedBytes);
    const MatchContext ctx(context);
    const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
    const auto target_distance = [&] { return load<float>(owner + kOwnerTargetDistance); };
    const auto tracked_closing = [&] {
        return load<float>(owner + kOwnerPrevTrackedDistance) > load<float>(owner + kOwnerTrackedDistance);
    };
    const auto reference = [&] { return load<uint32_t>(ctx.world() + kWorldReference); };
    // |a - b| as the game takes it: the difference as a signed halfword, its magnitude as an unsigned one.
    const auto angle_gap = [](int32_t a, int32_t b) {
        const int32_t difference = static_cast<int16_t>(a - b);
        return static_cast<uint16_t>(difference >= 0 ? difference : -difference);
    };

    switch (load<uint8_t>(owner + kOwnerMoveState)) {
        case 7: {
            if (load<int8_t>(player + kPlayerTeamPosition) == 0 && 0.5f > target_distance()) return kActionEventB;
            if (load<int8_t>(player + kPlayerTeamPosition) != 0 && 1.0f > target_distance()) return kActionEventB;
            if (load<int8_t>(ctx.world() + kWorldFlag) != 1) return kActionPlain;
            if (!tracked_closing()) return kActionPlain;
            if (static_cast<int8_t>(call_game<int32_t>(kField78Inactive, owner)) != kField78Marked &&
                static_cast<int8_t>(call_game<int32_t>(kField78Active, owner)) != kField78Marked) {
                return kActionPlain;
            }
            if (1.0f + 1.0f > target_distance()) return kActionEventB;
            if (!(5.0f > target_distance())) return kActionPlain;
            const uint32_t action = load<uint32_t>(owner + kOwnerAction);
            const int32_t code = static_cast<int32_t>(load<uint32_t>(action) & 0xFFFF);
            const uint8_t kind = load<uint8_t>(action + 17);
            const int32_t pairValue = load<int32_t>(owner + kOwnerPairValue);
            if (code == 0 || (code >= 382 && code <= 386)) return pairValue >= 64 ? kActionPlain : kActionEventB;
            if (kind == 1 || kind == 26) return pairValue >= 54 ? kActionPlain : kActionEventB;
            return kActionPlain;
        }
        case 6: {
            if (1.0f > target_distance()) return kActionEventB;
            const uint32_t ref = reference();
            if (angle_gap(load<int16_t>(owner + kOwnerTargetHeading), load<int16_t>(ref + 6)) >= kQuarterTurn) {
                return kActionPlain;
            }
            const float distance = target_distance();
            const uint16_t offTracked =
                angle_gap(load<int16_t>(owner + kOwnerTargetHeading), load<int16_t>(owner + kOwnerTrackedHeading));
            const float sideways = math::fsca_sin_cos(offTracked).sin * distance;
            if (!(sideways > 1.0f)) return kActionEventB;
            if (sideways > 1.0f + 1.0f) return kActionPlain;
            if (load<uint32_t>(ctx.state() + kStateFlagWord) != 1) return kActionPlain;
            if (load<uint8_t>(ctx.state() + kStateFlagByte) != 1) return kActionPlain;
            return load<float>(reference() + 20) > kReferenceHigh ? kActionEventB : kActionPlain;
        }
        case 5: {
            if (!tracked_closing()) return kActionPlain;
            if (!(angle_gap(load<int16_t>(reference() + 6), load<int16_t>(owner + kOwnerTrackedHeading)) > kWideGap)) {
                return kActionPlain;
            }
            if (call_game<int32_t>(kTrackPoint, ctx.world(), kTrackAhead, frame[kLocalTrackPoint]) == 0) {
                return kActionPlain;
            }
            const uint32_t ref = reference();
            const float dx = load<float>(ref + 8) - load<float>(frame[kLocalTrackPoint]);
            const float dz = load<float>(ref + 16) - load<float>(frame[kLocalTrackPoint + 4]);
            const float dzSquared = dz * dz;
            const float squared = dx * dx + dzSquared;
            const float distance = kCoincidentSquared > squared ? 0.0f : std::sqrt(squared);
            return distance + 3.0f > load<float>(owner + kOwnerTrackedDistance) + 1.0f ? kActionEventB : kActionPlain;
        }
        default: return kActionPlain;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0EDFDE, player_choose_action_row, game::player::choose_action_row)
VS2_GAME_FUNCTION(0x0C0EE1E4, player_default_action, game::player::player_default_action)
