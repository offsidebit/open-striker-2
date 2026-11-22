// Checks on 16-bit angles of player records: angle classes, extrapolation, the team side code from angle changes, the
// biased angle and the fast-turn test.
#include <cstdint>
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTeamPointer = 0xD00;  // pointer to the team record, in the record the caller passes

// The angle |a| of a 16-bit angle difference, as the game computes it.
uint32_t angle_magnitude(int32_t difference) {
    const int32_t wrapped = static_cast<int16_t>(difference);
    return static_cast<uint16_t>(wrapped >= 0 ? wrapped : -wrapped);
}

}  // namespace

// Class of the angle `angle` against the record's angles: `matched` when it equals one of the two at +0x60/+0x62,
// else 3 when it lies within 16383 (a quarter turn) of the one at +0x5C, else 2.
int32_t player_angle_near_class(uint32_t record, uint32_t angle, int32_t matched) {
    constexpr uint32_t kAngleA = 0x60, kAngleB = 0x62;  // u16
    constexpr uint32_t kReference = 0x5C;               // s16
    constexpr uint32_t kQuarterTurn = 16383;
    const uint32_t value = angle & 0xFFFF;
    if (value == load<uint16_t>(record + kAngleA) || value == load<uint16_t>(record + kAngleB)) return matched;
    const int32_t difference = static_cast<int32_t>(static_cast<uint32_t>(load<int16_t>(record + kReference)) - angle);
    return angle_magnitude(difference) >= kQuarterTurn ? 2 : 3;
}

// Extrapolates the 16-bit value +0x3E by twice its change from +0x3C (+0x3E + 2 * (+0x3C - +0x3E)), unless the change
// points the other way than the product of the floats +0x1C and +0x20 (a positive product wants a non-negative
// change, any other a negative one): then +0x3C itself.
int32_t player_clamp_angle_idx(uint32_t record) {
    constexpr uint32_t kCurrent = 0x3C, kPrevious = 0x3E;  // s16
    constexpr uint32_t kFactorA = 0x1C, kFactorB = 0x20;   // floats
    const int32_t previous = load<int16_t>(record + kPrevious);
    const int32_t change = static_cast<int16_t>(load<int16_t>(record + kCurrent) - previous);
    const float product = load<float>(record + kFactorA) * load<float>(record + kFactorB);
    const int32_t extrapolated = previous + change + change;
    const bool agrees = product > 0.0f ? change >= 0 : change < 0;
    return agrees ? extrapolated : load<int16_t>(record + kCurrent);
}

// Updates the team's side code (+0x31C) from where its reference player (+0x318) stands along x relative to the
// team's origin (+0x58): the record's byte +0x19 beyond +2184, +0x1A below -2184, +0x18 in between. A change stores
// the previous code in the record's +0x0B.
void player_action_range_check(uint32_t record, ContextPointer context) {
    constexpr uint32_t kRecordTeam = 0x08;  // u8
    constexpr uint32_t kRecordChanged = 0x0B;
    constexpr uint32_t kRecordCodeWithin = 0x18, kRecordCodeBeyond = 0x19, kRecordCodeBelow = 0x1A;  // s8
    constexpr uint32_t kTeamReference = 0x318;  // word: player number
    constexpr uint32_t kTeamSideCode = 0x31C;   // word
    constexpr uint32_t kTeamOrigin = 0x58;      // s16
    constexpr uint32_t kPlayerX = 0x2C;         // word in the player record
    constexpr int32_t kRange = 2184;
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(static_cast<int32_t>(load<uint8_t>(record + kRecordTeam)));
    const uint32_t reference = ctx.player(static_cast<int32_t>(load<uint32_t>(team + kTeamReference)));
    const int32_t offset = static_cast<int16_t>(load<uint32_t>(reference + kPlayerX) -
                                                static_cast<uint32_t>(load<int16_t>(team + kTeamOrigin)));
    const uint32_t previous = load<uint32_t>(team + kTeamSideCode);
    uint32_t codeField = kRecordCodeWithin;
    if (offset > kRange)
        codeField = kRecordCodeBeyond;
    else if (offset < -kRange)
        codeField = kRecordCodeBelow;
    store<uint32_t>(team + kTeamSideCode,
                    static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + codeField))));
    if (load<uint32_t>(team + kTeamSideCode) != previous)
        store<uint8_t>(record + kRecordChanged, static_cast<uint8_t>(previous));
}

// When the 16-bit change from +0x3E to +0x3C is at least 1820, takes the record's code for that direction (+0x50 for
// a non-negative change, +0x51 for a negative one) as the team's side code (+0x31C), keeping the previous code in the
// record's +0x0B, unless it is already the current one.
void player_angle_abs_diff(uint32_t record, ContextPointer context) {
    constexpr uint32_t kCurrent = 0x3C, kPrevious = 0x3E;  // s16
    constexpr uint32_t kRecordTeam = 0x08;                  // u8
    constexpr uint32_t kRecordChanged = 0x0B;
    constexpr uint32_t kCodeForward = 0x50, kCodeBackward = 0x51;  // u8
    constexpr uint32_t kTeamSideCode = 0x31C;
    constexpr uint32_t kMinimumTurn = 1820;
    const MatchContext ctx(context);
    const int32_t change = static_cast<int16_t>(load<int16_t>(record + kCurrent) - load<int16_t>(record + kPrevious));
    if (angle_magnitude(change) < kMinimumTurn) return;
    const uint32_t current =
        load<uint32_t>(ctx.team(static_cast<int32_t>(load<uint8_t>(record + kRecordTeam))) + kTeamSideCode);
    const uint32_t code = load<uint8_t>(record + (change >= 0 ? kCodeForward : kCodeBackward));
    if (code == current) return;
    store<uint8_t>(record + kRecordChanged, static_cast<uint8_t>(current));
    store<uint32_t>(ctx.team(static_cast<int32_t>(load<uint8_t>(record + kRecordTeam))) + kTeamSideCode, code);
}

// The 16-bit value (word at +0x84 plus a half turn).
uint32_t angle16_biased(uint32_t record) {
    constexpr uint32_t kHalfTurn = 0x8000;
    return (load<uint32_t>(record + 0x84) + kHalfTurn) & 0xFFFF;
}

// True when the signed half-word at +0x7C of the team record (pointer at +0xD00) is at least 0x3FFF in magnitude.
bool turning_fast(uint32_t record) {
    constexpr uint32_t kTurnRateOffset = 0x7C;
    constexpr int32_t kFastTurn = 0x3FFF;
    const uint32_t team = load<uint32_t>(record + kTeamPointer);
    const int32_t rate = load<int16_t>(team + kTurnRateOffset);
    const int32_t magnitude = (rate >= 0 ? rate : -rate) & 0xFFFF;
    return magnitude >= kFastTurn;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C1024AC, player_angle_near_class, game::player::player_angle_near_class)
VS2_GAME_FUNCTION(0x0C0F23BA, player_clamp_angle_idx, game::player::player_clamp_angle_idx)
VS2_GAME_FUNCTION(0x0C0F1404, player_action_range_check, game::player::player_action_range_check)
VS2_GAME_FUNCTION(0x0C0F0FF4, player_angle_abs_diff, game::player::player_angle_abs_diff)
VS2_GAME_FUNCTION(0x0C0E4EEC, player_get_angle16_biased, game::player::angle16_biased)
VS2_GAME_FUNCTION(0x0C0E50C4, player_is_turning_fast, game::player::turning_fast)
