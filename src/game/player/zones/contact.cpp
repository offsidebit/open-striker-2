// Distance and contact queries between the players of a team.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kStepMotion = 0x0C0C97B6;      // player_step_motion(ai, &x, &z)
constexpr uint32_t kFindNearest = 0x0C0E1B1A;     // team_find_nearest_excl1(team, excluded, mode, x, z)
constexpr uint32_t kCollisionRadii = 0x0C06553A;  // player_get_collision_radii(player, &a, &b) -> 1 when in range
constexpr uint32_t kPlayerPosX = 0x470, kPlayerPosZ = 0x478;  // floats in a player record: position

// Length of (dx, dz), taken as 0 when the squared length is below the game's epsilon.
float length_or_zero(float dx, float dz) {
    const float epsilon = float_from_bits(0x33D6BF94);
    float squared = dz * dz;
    squared = dx * dx + squared;
    return epsilon > squared ? 0.0f : std::sqrt(squared);
}

}  // namespace

// True when the position the player's AI steps to is far from both the player's position and the AI's anchor
// (+524/+528) combined (4 or more), and the nearest team-mate (excluding the player) is not within 2 of the stepped
// position. `player` is the second argument; the first is unused.
int32_t player_distance_to_target(uint32_t /*unused*/, uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 28;  // r13, r12, fr15, fr12, pr and 8 bytes of locals
    constexpr uint32_t kAnchorX = 524, kAnchorZ = 528;  // floats in the AI record
    constexpr uint32_t kRecordNumber = 12, kRecordTeam = 14;
    constexpr float kFarSum = 4.0f, kNearMember = 2.0f;
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const uint32_t ai = load<uint32_t>(player + Player::kTeamPointer);
    call_game<void>(kStepMotion, ai, frame[0], frame[4]);
    const float x = load<float>(frame[0]);
    const float z = load<float>(frame[4]);
    const float own = length_or_zero(load<float>(player + kPlayerPosX) - x, load<float>(player + kPlayerPosZ) - z);
    const float anchor = length_or_zero(x - load<float>(ai + kAnchorX), z - load<float>(ai + kAnchorZ));
    if (kFarSum > own + anchor) return 0;
    const int32_t nearest = call_game<int32_t>(kFindNearest, static_cast<int32_t>(load<int8_t>(player + kRecordTeam)),
                                               static_cast<int32_t>(load<int8_t>(player + kRecordNumber)), 1u, x, z);
    const uint32_t member = ctx.player(nearest);
    const float distance = length_or_zero(load<float>(member + kPlayerPosX) - x, load<float>(member + kPlayerPosZ) - z);
    return kNearMember > distance ? 0 : 1;
}

// Finds the team-mate a record's player is in contact with: among the players listed in the record (words +4..+44)
// whose AI state byte (+765) is 5, the first one whose collision radii say "in range" wins; failing that the second
// candidate (+780) wins when in range; otherwise the in-range player with the smallest AI float +148 other than those
// two. Returns the number (+12) of the chosen player.
int32_t player_find_contact_slot(uint32_t record, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 48;  // six saved registers, pr and 20 bytes of locals
    constexpr uint32_t kFirstIndex = 776, kSecondIndex = 780;
    constexpr uint32_t kListStart = 4, kListEnd = 48;
    constexpr uint32_t kStateByte = 765, kState = 5, kRank = 148, kNumber = 12;
    constexpr uint32_t kNone = 0xFFFFFFFE;
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const uint32_t first = ctx.player(static_cast<int32_t>(load<uint32_t>(record + kFirstIndex)));
    bool found = false;
    for (uint32_t entry = record + kListStart; entry < record + kListEnd; entry += 4) {
        const uint32_t ai =
            load<uint32_t>(ctx.player(static_cast<int32_t>(load<uint32_t>(entry))) + Player::kTeamPointer);
        if (load<uint8_t>(ai + kStateByte) == kState) {
            found = true;
            break;
        }
    }
    if (!found) return load<int8_t>(first + kNumber);
    if (call_game<int32_t>(kCollisionRadii, first, frame[0], frame[4]) == 1) return load<int8_t>(first + kNumber);
    const uint32_t second = load<uint32_t>(record + kSecondIndex) == kNone
                                ? 0
                                : ctx.player(static_cast<int32_t>(load<uint32_t>(record + kSecondIndex)));
    if (second != 0 && call_game<int32_t>(kCollisionRadii, second, frame[0], frame[4]) != 0) {
        return load<int8_t>(second + kNumber);
    }
    uint32_t best = first;
    store<uint32_t>(frame[16], load<uint32_t>(first + Player::kTeamPointer));
    store<uint32_t>(frame[12], 0);
    store<uint32_t>(frame[8], second == 0 ? 0u : 1u);
    for (uint32_t entry = record + kListStart; entry < record + kListEnd; entry += 4) {
        const uint32_t candidate = ctx.player(static_cast<int32_t>(load<uint32_t>(entry)));
        const int32_t number = load<int8_t>(candidate + kNumber);
        if (number == load<int8_t>(first + kNumber)) continue;
        if (load<uint32_t>(frame[8]) != 0 && number == load<int8_t>(second + kNumber)) continue;
        const int32_t inRange = call_game<int32_t>(kCollisionRadii, candidate, frame[0], frame[4]);
        if (inRange != 1) continue;
        const uint32_t ai = load<uint32_t>(candidate + Player::kTeamPointer);
        if (load<uint32_t>(frame[12]) != 0) {
            if (!(load<float>(load<uint32_t>(frame[16]) + kRank) > load<float>(ai + kRank))) continue;
        }
        store<uint32_t>(frame[16], ai);
        best = candidate;
        store<uint32_t>(frame[12], static_cast<uint32_t>(inRange));
    }
    return load<int8_t>(best + kNumber);
}

// Whether pair entry `index` of the record, naming player `slot`, is a valid hit: the slot must equal the entry's
// slot (+48 table), and the team's 16-bit angle (+88) must differ from the entry's stored angle (+72 table) by more
// than 14563 (a bit over 80 degrees) with the team's flag (+60 or +61, by whether the referenced player's position
// float +1136 exceeds the entry's float in the +56 table) equal to 2; a smaller difference additionally needs the
// match owner or the half-time states 6, 7, 0 with the touching team (+14516).
int32_t player_compare_slot_angle(uint32_t record, uint32_t slot, uint32_t index, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 8;  // r13 and pr
    constexpr uint32_t kSlots = 48, kAngles = 72, kFloats = 56;
    constexpr uint32_t kTeamAngle = 88, kTeamFlagA = 60, kTeamFlagB = 61, kTeamReference = 632, kTeamByte = 14;
    constexpr uint32_t kPosition = 1136, kWorldLastTouch = 14516;
    constexpr int32_t kAngleLimit = 14563;
    constexpr uint32_t kCheckMatchOwner = 0x0C0E4BD8;  // player_check_match_owner() -> 1 when it holds
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const uint32_t player = ctx.player(static_cast<int32_t>(slot));
    const uint32_t team = ctx.team(load<int8_t>(player + kTeamByte));
    if (load<uint32_t>(record + kSlots + 4 * index) != slot) return 0;
    int32_t difference =
        static_cast<int16_t>(load<int16_t>(team + kTeamAngle) - load<uint32_t>(record + kAngles + 4 * index));
    if (difference < 0) difference = -difference;
    const bool wide = static_cast<int32_t>(static_cast<uint16_t>(difference)) > kAngleLimit;
    const uint32_t reference = ctx.player(static_cast<int32_t>(load<uint32_t>(team + kTeamReference)));
    const bool ahead = load<float>(reference + kPosition) > load<float>(record + kFloats + 4 * index);
    const int32_t flag = load<int8_t>(team + (ahead ? kTeamFlagA : kTeamFlagB));
    if (wide) return flag == 2 ? 1 : 0;
    if (flag != 2) return 0;
    if (call_game<int32_t>(kCheckMatchOwner) == 1) return 1;
    const uint32_t state = load<uint32_t>(ctx.state() + 4);
    if (state == 6 || state == 7 || state == 0) {
        return load<uint32_t>(ctx.world() + kWorldLastTouch) ==
                       static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record)))
                   ? 1
                   : 0;
    }
    return 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C104AEE, player_distance_to_target, game::player::player_distance_to_target)
VS2_GAME_FUNCTION(0x0C1025B4, player_find_contact_slot, game::player::player_find_contact_slot)
VS2_GAME_FUNCTION(0x0C107100, player_compare_slot_angle, game::player::player_compare_slot_angle)
