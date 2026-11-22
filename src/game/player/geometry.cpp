// Position and speed class helpers of the player code: ball distance, velocity copies and the speed band of a player
//.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {

// True (1) unless the point (+28, +32) is far enough from the ball to count as "away": a point within 1 unit of the
// ball, or a ball that has lost its owner (word +14756 of the world is not -2 and the match mode byte is not 2), is
// treated as near; otherwise the result depends on which of the two ball holders is moving faster (|+8|) and on the
// clock counter (+32), above -120 giving 0.
int32_t ball_dist_from_point(uint32_t point, ContextPointer context) {
    constexpr uint32_t kPointX = 28, kPointZ = 32;     // floats
    constexpr uint32_t kWorldBall = 14488, kWorldHolder = 14492, kWorldOwnerWord = 14756, kWorldPossession = 14524;
    constexpr uint32_t kBallX = 8, kBallZ = 16;        // floats in the ball record
    constexpr uint32_t kClockCounter = 32;
    constexpr int32_t kClockLimit = -120;
    const float epsilon = float_from_bits(0x33D6BF94);
    const float kNear = 1.0f;
    const MatchContext ctx(context);
    const uint32_t world = ctx.world();
    const uint32_t ball = load<uint32_t>(world + kWorldBall);
    const float dz = load<float>(point + kPointZ) - load<float>(ball + kBallZ);
    const float dx = load<float>(point + kPointX) - load<float>(ball + kBallX);
    float squared = dx * dx;
    squared = dz * dz + squared;
    const float distance = epsilon > squared ? 0.0f : std::sqrt(squared);
    constexpr uint32_t kNoOwner = 0xFFFFFFFE;
    if (load<uint32_t>(world + kWorldOwnerWord) != kNoOwner) return 1;
    if (load<int8_t>(world) == 2) return 1;
    if (distance > kNear) {
        if (load<uint32_t>(world + kWorldPossession) == 0) return 1;
        if (distance > kNear) {
            const float first = std::fabs(load<float>(load<uint32_t>(world + kWorldBall) + kBallX));
            const float second = std::fabs(load<float>(load<uint32_t>(world + kWorldHolder) + kBallX));
            if (!(first > second)) return 1;
        }
    }
    const int32_t counter = static_cast<int32_t>(load<uint32_t>(context_word(context, kCtxClock) + kClockCounter));
    return counter > kClockLimit ? 0 : 1;
}

// Copies the two velocity pairs of slot `slot` of the record (+148 and +192 tables) into the AI record of the
// team-mate listed as entry `entry` of the record's team (+456/+460 and +464/+468); returns that team-mate's number.
int32_t player_copy_vel_from_track(uint32_t record, uint32_t slot, uint32_t entry, ContextPointer context) {
    constexpr uint32_t kTeamByte = 9, kEntryBytes = 347, kEntryPlayers = 4;
    constexpr uint32_t kTableA = 148, kTableB = 192;
    constexpr uint32_t kAiA = 464, kAiB = 468, kAiA2 = 456, kAiB2 = 460;
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(load<uint8_t>(record + kTeamByte));
    const int32_t index = load<int8_t>(team + kEntryBytes + entry);
    const uint32_t number = load<uint32_t>(team + kEntryPlayers + 4 * static_cast<uint32_t>(index));
    const uint32_t ai = load<uint32_t>(ctx.player(static_cast<int32_t>(number)) + Player::kTeamPointer);
    store<float>(ai + kAiA, load<float>(record + kTableA + 4 * slot));
    store<float>(ai + kAiB, load<float>(record + kTableB + 4 * slot));
    store<float>(ai + kAiA2, load<float>(record + kTableA + 4 * slot));
    store<float>(ai + kAiB2, load<float>(record + kTableB + 4 * slot));
    return static_cast<int32_t>(number);
}

// Classifies the speed of a player into a band (1..6) stored at +88 of the record: players listed in a short id table
// are 10; otherwise the band comes from the speed (+72 for two object kinds, +68 for the rest) against fixed
// thresholds, and the team's flags (+740 & 12) decide whether the top band is 6.
void player_check_kick_id_table(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr uint32_t kPlayerId = 68, kKindByte = 17, kSpeedA = 72, kSpeedB = 68, kBand = 88, kTeamFlags = 740;
    constexpr uint32_t kPlayerTeam = 14;
    constexpr uint16_t kSpecialIds[] = {177, 178, 175, 176, 454};
    const float kSlow = float_from_bits(0x42700000), kFast = float_from_bits(0x42A00000);  // 60.0, 80.0
    const float kSteps[] = {float_from_bits(0x41700000), float_from_bits(0x41C80000), float_from_bits(0x42000000)};
    const MatchContext ctx(context);
    const uint16_t id = static_cast<uint16_t>(load<int16_t>(player + kPlayerId));
    const uint32_t kind = load<uint8_t>(load<uint32_t>(ctx.object_array() + 4 * static_cast<uint32_t>(id)) + kKindByte);
    for (const uint16_t special : kSpecialIds) {
        if (id == special) {
            store<uint8_t>(record + kBand, 10);
            return;
        }
    }
    uint32_t band;
    if (kind == 62 || kind == 61) {
        if (load<float>(record + kSpeedA) > kSlow) {
            band = load<float>(record + kSpeedA) > kFast ? 6 : 5;
        } else {
            band = 4;
        }
    } else if (!(load<float>(record + kSpeedB) > kSteps[0])) {
        band = 1;
    } else if (!(load<float>(record + kSpeedB) > kSteps[1])) {
        band = 2;
    } else if (!(load<float>(record + kSpeedB) > kSteps[2])) {
        band = 3;
    } else {
        const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeam));
        if ((load<uint32_t>(team + kTeamFlags) & 0xC) == 0) {
            band = 6;
        } else if (!(load<float>(record + kSpeedB) > kSlow)) {
            band = 4;
        } else {
            band = load<float>(record + kSpeedB) > kFast ? 6 : 5;
        }
    }
    store<uint8_t>(record + kBand, static_cast<uint8_t>(band));
}

// Limits how fast the group of players moves: the smallest scaled speed (+464 of the AI record times the group's +52
// factor) over the players listed in the second record (+8..+44) is found, then every player of the first record
// (+4..+44) whose scaled speed is larger than minus that value has its speed set to it.
void player_calc_speed_scale(uint32_t record, ContextPointer context) {
    constexpr uint32_t kScale = 52, kSpeed = 464;
    constexpr uint32_t kFirstOfGroup = 8, kFirstOfBase = 4, kListEnd = 48;
    const MatchContext ctx(context);
    const uint32_t base = load<uint32_t>(record);
    const uint32_t group = load<uint32_t>(record + 4);
    auto speed_of = [&](uint32_t index) {
        return load<float>(load<uint32_t>(ctx.player(static_cast<int32_t>(index)) + Player::kTeamPointer) + kSpeed);
    };
    float minimum = load<float>(group + kScale) * speed_of(load<uint32_t>(group + kFirstOfGroup));
    uint32_t entry = group + kFirstOfGroup;
    do {
        const float candidate = load<float>(group + kScale) * speed_of(load<uint32_t>(entry));
        entry += 4;
        if (minimum > candidate) minimum = load<float>(group + kScale) * speed_of(load<uint32_t>(entry - 4));
    } while (entry < group + kListEnd);
    const float limit = -minimum;
    entry = base + kFirstOfBase;
    do {
        const uint32_t ai =
            load<uint32_t>(ctx.player(static_cast<int32_t>(load<uint32_t>(entry))) + Player::kTeamPointer);
        const float scaled = load<float>(base + kScale) * load<float>(ai + kSpeed);
        entry += 4;
        if (scaled > limit) store<float>(ai + kSpeed, load<float>(base + kScale) * limit);
    } while (entry < base + kListEnd);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F1B50, ball_dist_from_point, game::player::ball_dist_from_point)
VS2_GAME_FUNCTION(0x0C0F43B6, player_copy_vel_from_track, game::player::player_copy_vel_from_track)
VS2_GAME_FUNCTION(0x0C0F76DA, player_check_kick_id_table, game::player::player_check_kick_id_table)
VS2_GAME_FUNCTION(0x0C0F0760, player_calc_speed_scale, game::player::player_calc_speed_scale)
