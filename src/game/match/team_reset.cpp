// The reset chain of a team record (the controller's +0x4C records): each
// stage stores its block of fields and then continues into the next stage as
// a tail call - team_init_side into team_reset_counters into team_reset_markers into
// team_setup_formation (the kit colours). In the original the first three simply fall
// through into the next function's code once their frame is popped.
//
// Most fields are only known by their reset values; they are named by offset.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kTeamIndex = 0;             // s8: the team's side, also its slot in the match record
constexpr uint32_t kResetCounters = 0x0C0FD752; // team_reset_counters(team)
constexpr uint32_t kResetFlags = 0x0C0FD7CE;   // team_reset_markers(team)
constexpr uint32_t kSetKitColors = 0x0C0FDD30; // team_setup_formation(team)

}  // namespace

// team_init_side: sets the team record up to play on `side` (0 or 1): the side
// and the other side's index, the team's eleven player numbers (side * 11 +
// 0..10), the side-dependent flags, signs and headings (degrees at +104..+116,
// also as 16-bit angles at +96..+102 and widened to words at +80..+92), the x
// of the two goal lines (+744, +752: the signs at +76 and +72 times 52.5,
// half the pitch length), a few unset markers, the team's event state
// (player_handle_team_event_latch with event 0) - and continues with team_reset_counters.
// MACL is pushed on entry and popped before the jump.
void init_team_side(uint32_t team, uint32_t side, ContextPointer context) {
    constexpr uint32_t kHandleEvent = 0x0C0FD994;     // player_handle_team_event_latch(team, event)
    constexpr uint32_t kOtherSide = 1;                // u8
    constexpr uint32_t kActive = 120;                 // s32, as team_reset_counters sets it
    constexpr uint32_t kSlotByte24 = 0x18;
    constexpr uint32_t kPlayerNumbers = 4;            // eleven s32
    constexpr int16_t kPlayersPerSide = 11;
    constexpr uint32_t kHeadings = 104, kAngles = 96, kAngleWords = 80;   // four of each
    constexpr float kDegreesToAngle = 0x1.6c16cp+7f;  // 182.044434 = 65536 / 360
    constexpr float kHalfPitchLength = 52.5f;
    constexpr uint32_t kGoalLineA = 744, kGoalLineB = 752;   // x then a zeroed float
    constexpr int32_t kUnset = -2;
    constexpr uint8_t kSlotFixed = 1;

    {
        const SavedMacl savedMacl;
        // Saved r13, pr and macl.
        GuestFrame frame(12);
        store<uint8_t>(team + kTeamIndex, static_cast<uint8_t>(side));
        store<uint8_t>(team + kOtherSide, static_cast<uint8_t>((load<int8_t>(team + kTeamIndex) + 1) & 1));
        const int8_t index = load<int8_t>(team + kTeamIndex);
        const uint32_t slot = MatchRecord(context).slot_at(static_cast<uint32_t>(static_cast<int32_t>(index)));
        store<int32_t>(team + kActive, load<uint8_t>(slot + kSlotByte24) == kSlotFixed ? 0 : 1);
        for (int32_t i = 0; i < kPlayersPerSide; ++i) {
            const int32_t first = multiply_s16(static_cast<uint32_t>(kPlayersPerSide),
                                               static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(team))));
            store<int32_t>(team + kPlayerNumbers + 4 * static_cast<uint32_t>(i), first + i);
        }

        const bool second = load<int8_t>(team + kTeamIndex) != 0;
        store<uint8_t>(team + 48, second ? 1 : 0);
        store<float>(team + 52, second ? -1.0f : 1.0f);
        store<int16_t>(team + 56, second ? 32767 : 0);
        store<uint8_t>(team + 58, second ? 0 : 1);
        store<uint8_t>(team + 59, second ? 1 : 0);
        store<uint8_t>(team + 60, second ? 3 : 2);
        store<uint8_t>(team + 61, second ? 2 : 3);
        store<float>(team + 64, second ? 1.0f : -1.0f);
        store<float>(team + 68, second ? -1.0f : 1.0f);
        store<float>(team + 72, second ? -1.0f : 1.0f);
        store<float>(team + 76, second ? 1.0f : -1.0f);
        store<float>(team + kHeadings + 0, second ? 0.0f : 180.0f);
        store<float>(team + kHeadings + 4, second ? 180.0f : 0.0f);
        store<float>(team + kHeadings + 8, second ? 270.0f : 90.0f);
        store<float>(team + kHeadings + 12, second ? 90.0f : 270.0f);
        for (uint32_t i = 0; i < 4; ++i) {
            const uint32_t angle = op_ftrc(load<float>(team + kHeadings + 4 * i) * kDegreesToAngle);
            store<uint16_t>(team + kAngles + 2 * i, static_cast<uint16_t>(angle));
        }
        for (uint32_t i = 0; i < 4; ++i) {
            store<uint32_t>(team + kAngleWords + 4 * i, load<uint16_t>(team + kAngles + 2 * i));
        }
        store<float>(team + kGoalLineA, load<float>(team + 76) * kHalfPitchLength);
        store<float>(team + kGoalLineA + 4, 0.0f);
        store<float>(team + kGoalLineB, load<float>(team + 72) * kHalfPitchLength);
        store<float>(team + kGoalLineB + 4, 0.0f);
        store<int32_t>(team + 796, kUnset);
        store<int32_t>(team + 792, kUnset);
        store<uint8_t>(team + 284, 0);
        store<uint8_t>(team + 328, 0);
        call_game(kHandleEvent, team, 0);
        store<int32_t>(team + 948, 0);
    }
    tail_call_game(kResetCounters, team);
}

// team_reset_counters: marks the team active (+120) unless its slot's byte +24 is 1,
// clears its counters around +912..+957, resets its players' state
// (player_reset_state_600) and continues with team_reset_markers.
void reset_team_counters(uint32_t team, ContextPointer context) {
    constexpr uint32_t kResetPlayers = 0x0C0FFF7C;    // player_reset_state_600(team)
    constexpr uint32_t kActive = 120;                 // s32
    constexpr uint32_t kSlotByte24 = 0x18;
    {
        GuestFrame frame(8);    // r13 and pr
        const int8_t index = load<int8_t>(team + kTeamIndex);
        const uint32_t slot = MatchRecord(context).slot_at(static_cast<uint32_t>(static_cast<int32_t>(index)));
        store<int32_t>(team + kActive, load<uint8_t>(slot + kSlotByte24) == 1 ? 0 : 1);
        store<uint8_t>(team + 956, 0);
        store<int32_t>(team + 912, 0);
        store<int32_t>(team + 928, 0);
        store<int32_t>(team + 924, 0);
        store<uint8_t>(team + 957, 0);
        store<int32_t>(team + 936, 0);
        store<int32_t>(team + 932, 0);
        store<int32_t>(team + 944, 0);
        store<int32_t>(team + 940, 0);
        call_game(kResetPlayers, team);
    }
    tail_call_game(kResetFlags, team);
}

// team_reset_markers: +192 tells whether the team is not the one named by the s32
// at +44 of the controller's +8 record (+193 is its negation); copies the
// team's anchor words (+4..+12, +36..+44) into several marker blocks with
// zeroed float triples, sets the unset markers (-2) of +240..+283, +800,
// +804, +888..+908 and +952, sets the float pair at +696/+700 (0.4 and 0 when
// +192 equals the team's index byte - the original compares the two - else
// 0.3 and 6), clears the players' flags (player_clear_flags_0x2d0) and
// continues with team_setup_formation.
void reset_team_markers(uint32_t team, ContextPointer context) {
    constexpr uint32_t kClearPlayerFlags = 0x0C0FFB1E;    // player_clear_flags_0x2d0(team)
    constexpr uint32_t kOtherTeam = 192, kNamedTeam = 193;  // u8
    constexpr int32_t kUnset = -2;
    constexpr uint32_t kMarkerWords = 240, kMarkerWordsEnd = 284;
    constexpr uint32_t kPairFirst = 696, kPairSecond = 700;
    constexpr float kNamedFirst = 0x1.999998p-2f;    // 0.4 as the game stores it (0x3ECCCCCC)
    constexpr float kOtherFirst = 0x1.333332p-2f;    // 0.3 as the game stores it (0x3E999999)
    constexpr float kOtherSecond = 6.0f;
    {
        GuestFrame frame(8);    // r13 and pr
        const uint32_t named = load<uint32_t>(load<uint32_t>(context.address + 8) + 44);
        const int32_t index = load<int8_t>(team + kTeamIndex);
        store<uint8_t>(team + kOtherTeam, static_cast<uint32_t>(index) == named ? 0 : 1);
        store<uint8_t>(team + kNamedTeam, load<int8_t>(team + kOtherTeam) == 0 ? 1 : 0);

        const auto copy = [team](uint32_t to, uint32_t from) {
            store<uint32_t>(team + to, load<uint32_t>(team + from));
        };
        const auto zero_triple = [team](uint32_t at) {
            store<float>(team + at + 8, 0.0f);
            store<float>(team + at + 4, 0.0f);
            store<float>(team + at, 0.0f);
        };
        copy(812, 44);
        copy(776, 44);
        store<int32_t>(team + 780, kUnset);
        store<int32_t>(team + 784, 0);
        copy(824, 44);
        copy(828, 40);
        copy(832, 36);
        zero_triple(836);
        copy(848, 4);
        copy(852, 8);
        copy(856, 12);
        zero_triple(860);
        copy(872, 848);
        zero_triple(876);
        store<int32_t>(team + 952, kUnset);
        store<int32_t>(team + 808, 0);
        store<int32_t>(team + 804, kUnset);
        store<int32_t>(team + 800, kUnset);
        store<uint8_t>(team + 731, 0);
        store<uint8_t>(team + 728, 0);
        store<int32_t>(team + 740, 1);
        store<int32_t>(team + 736, 1);
        store<uint8_t>(team + 920, 3);
        store<int32_t>(team + 916, 0);
        for (uint32_t at = team + kMarkerWords; at < team + kMarkerWordsEnd; at += 4) store<int32_t>(at, kUnset);
        for (uint32_t i = 0; i < 12; i += 4) {
            store<int32_t>(team + 888 + i, kUnset);
            store<int32_t>(team + 900 + i, kUnset);
        }
        if (load<int8_t>(team + kOtherTeam) == load<int8_t>(team + kTeamIndex)) {
            store<float>(team + kPairFirst, kNamedFirst);
            store<float>(team + kPairSecond, 0.0f);
        } else {
            store<float>(team + kPairFirst, kOtherFirst);
            store<float>(team + kPairSecond, kOtherSecond);
        }
        call_game(kClearPlayerFlags, team);
    }
    tail_call_game(kSetKitColors, team);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0FD752, team_reset_counters, game::match::reset_team_counters)
VS2_GAME_FUNCTION(0x0C0FD7CE, team_reset_markers, game::match::reset_team_markers)
VS2_GAME_FUNCTION(0x0C0FD538, team_init_side, game::match::init_team_side)
