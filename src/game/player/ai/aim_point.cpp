// The aim point of a team action record: a point ahead of the team's named player, kept inside the team's pitch
// limits, plus the refresh of the record's two choice bytes.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// Team record: limit factors indexed by four bytes, scaled to the pitch's half length / half width.
constexpr uint32_t kTeamLimits = 0x40;                       // floats, indexed by the bytes below
constexpr uint32_t kTeamZAbove = 0x3A, kTeamZBelow = 0x3B;   // u8 indices for positive / other z
constexpr uint32_t kTeamXAbove = 0x3C, kTeamXBelow = 0x3D;   // u8 indices for positive / other x
constexpr float kHalfLength = 52.0f;
constexpr float kHalfWidth = 33.0f;

// Clamps one coordinate the game's way: the limit is picked by the coordinate's sign, and the coordinate is replaced
// by it when the byte picked by comparing with the limit (read signed) equals the byte the sign picked (unsigned) -
// for ordinary tables, when the coordinate is beyond its limit.
float clamp_coordinate(float value, uint32_t team, uint32_t above, uint32_t below, float scale) {
    const uint8_t index = load<uint8_t>(team + (value > 0.0f ? above : below));
    const uint32_t factor = team + kTeamLimits + 4 * static_cast<uint32_t>(index);
    const float limit = load<float>(factor) * scale;
    const int32_t check = load<int8_t>(team + (value > limit ? above : below));
    if (check != static_cast<int32_t>(index)) return value;
    return load<float>(factor) * scale;
}

}  // namespace

// The record's team index is its u8 +0x08. The point 21 units from the team's named player (team +0x318) along the
// record's angle (+0x3C) is clamped (x by 52, z by 33 times the team's limit factors) and stored at +0x10/+0x14. Then
// player_pick_first_candidate and player_action_find_target give new values for the bytes +0x0D and +0x0E; a changed byte moves its
// old value to +0x0C or +0x0F. Returns player_action_find_target's result (one caller passes it on).
int32_t team_update_aim_point(uint32_t record, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 24;  // r11..r13, pr and the two output floats
    constexpr uint32_t kRecordTeam = 0x08;      // u8
    constexpr uint32_t kRecordAngle = 0x3C;     // s16
    constexpr uint32_t kRecordPointX = 0x10, kRecordPointZ = 0x14;
    constexpr uint32_t kRecordFirstOld = 0x0C, kRecordFirst = 0x0D;    // s8
    constexpr uint32_t kRecordSecond = 0x0E, kRecordSecondOld = 0x0F;  // s8
    constexpr uint32_t kTeamNamed = 0x318;
    constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;
    constexpr float kReach = 21.0f;
    constexpr uint32_t kPolarOffset = 0x0C0E4EF8;   // math_polar_offset16(angle, &x, &z, base x, base z, radius)
    constexpr uint32_t kFirstChoice = 0x0C0F1194;   // player_pick_first_candidate(record) -> value
    constexpr uint32_t kFindTarget = 0x0C0F1260;    // player_action_find_target(record) -> index

    const GuestFrame frame(kFrameBytes);
    const MatchContext match(context);
    const uint32_t team = match.team(load<uint8_t>(record + kRecordTeam));
    const uint32_t named = match.player(static_cast<int32_t>(load<uint32_t>(team + kTeamNamed)));
    const uint32_t pointX = frame[0], pointZ = frame[4];
    call_game<void>(kPolarOffset, static_cast<uint32_t>(load<uint16_t>(record + kRecordAngle)), pointX, pointZ,
                    load<float>(named + kPlayerX), load<float>(named + kPlayerZ), kReach);
    store<float>(pointX, clamp_coordinate(load<float>(pointX), team, kTeamXAbove, kTeamXBelow, kHalfLength));
    store<float>(pointZ, clamp_coordinate(load<float>(pointZ), team, kTeamZAbove, kTeamZBelow, kHalfWidth));
    store<float>(record + kRecordPointX, load<float>(pointX));
    store<float>(record + kRecordPointZ, load<float>(pointZ));

    const int32_t first = load<int8_t>(record + kRecordFirst);
    const int32_t newFirst = call_game<int32_t>(kFirstChoice, record);
    if (newFirst != first) {
        store<int8_t>(record + kRecordFirstOld, static_cast<int8_t>(first));
        store<int8_t>(record + kRecordFirst, static_cast<int8_t>(newFirst));
    }
    const int32_t second = load<int8_t>(record + kRecordSecond);
    const int32_t newSecond = call_game<int32_t>(kFindTarget, record);
    if (newSecond != second) {
        store<int8_t>(record + kRecordSecondOld, static_cast<int8_t>(second));
        store<int8_t>(record + kRecordSecond, static_cast<int8_t>(newSecond));
    }
    return newSecond;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F1054, team_update_aim_point, game::player::team_update_aim_point)
