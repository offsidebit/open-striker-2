// Search of the listed lanes for a team-mate to play to. `ai` (r4) is the AI record that receives the choice,
// `player` (r5) the player record (slot +13, team slot +14, position +1136/+1144) and `lanes` (r7) the table of
// 24-byte lane entries; the context (r14) is the match context.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/context.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kMemberWithinRadius = 0x0C07E58C;  // ai_team15_member_within_radius(player, radius) -> non-zero
constexpr uint32_t kAngleBiased = 0x0C0E4EEC;         // player_get_angle16_biased(team) -> angle

// The list of lane indices to try: two bytes per entry (the lane index first), ended by 200.
constexpr uint32_t kLaneList = 0x0C2C0308;
constexpr uint32_t kLaneListStride = 2;
constexpr uint8_t kLaneListEnd = 200;

// Lane entry (24 bytes).
constexpr uint32_t kLaneStride = 24;
constexpr uint32_t kLaneAngleSideA = 0;     // word: direction angle for team slot 0
constexpr uint32_t kLaneAngleSideB = 4;     // word: direction angle for the other team slot
constexpr uint32_t kLaneNear = 8;           // float: distance band, lower end
constexpr uint32_t kLaneFar = 12;           // float: distance band, upper end
constexpr uint32_t kLaneToleranceNear = 16; // float: allowed miss at the near end
constexpr uint32_t kLaneToleranceFar = 20;  // float: allowed miss at the far end

// AI record.
constexpr uint32_t kAiMateSlot = 2;         // byte: the chosen mate's slot
constexpr uint32_t kAiRadiusA = 1;          // byte: summed with +46 into the radius of the marking check
constexpr uint32_t kAiAngle = 28;           // word: the chosen mate's team angle
constexpr uint32_t kAiRadiusB = 46;         // s8

// Player records and the context.
constexpr uint32_t kPlayerSlot = 12;        // s8
constexpr uint32_t kPlayerOwnSlot = 13;     // s8: the player's own index in the context's player table
constexpr uint32_t kPlayerTeamSlot = 14;    // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kCtxControllers = 76;    // inline array of controller records by team slot
constexpr uint32_t kControllerFirst = 8;    // word: first player index of the team
constexpr uint32_t kControllerLast = 44;    // word: last player index of the team

constexpr float kMinDistanceSquared = 0x1.ad7f28p-24f;   // game value 9.99999941e-08

float distance(float dx, float dz) {
    const float dzSquared = dz * dz;
    const float squared = dx * dx + dzSquared;
    return kMinDistanceSquared > squared ? 0.0f : std::sqrt(squared);
}

}  // namespace

// ai_find_lane_mate @0C07E326: for each listed lane, looks for a team-mate (other than the player) whose distance
// lies strictly inside the lane's band and who stands close enough to the point at that distance along the lane's
// direction - the allowed miss grows linearly from the near to the far tolerance across the band - and who is not
// marked (ai_team15_member_within_radius with the AI's radius bytes). Stores his slot (+2) and his team's biased
// angle (+28) and returns 1; returns 0 when no lane has one.
int32_t find_lane_mate(uint32_t ai, uint32_t player, uint32_t /*unused*/, uint32_t lanes, ContextPointer context) {
    // r8..r13, fr12..fr15, pr and 24 bytes of locals.
    GuestFrame frame(68);
    const uint32_t ctx = context.address;
    const uint32_t controller =
        load<uint32_t>(ctx + kCtxControllers + 4 * static_cast<uint32_t>(load<int8_t>(player + kPlayerTeamSlot)));

    // The list is walked by a byte counter (for the end test) and a pointer (for the lane index) side by side.
    uint8_t listIndex = 0;
    for (uint32_t listEntry = kLaneList; load<uint8_t>(kLaneList + kLaneListStride * listIndex) != kLaneListEnd;
         listEntry += kLaneListStride, ++listIndex) {
        const uint32_t lane = lanes + kLaneStride * load<uint8_t>(listEntry);
        const float bandNear = load<float>(lane + kLaneNear);
        const float bandFar = load<float>(lane + kLaneFar);
        const float toleranceNear = load<float>(lane + kLaneToleranceNear);
        const float toleranceSlope =
            (load<float>(lane + kLaneToleranceFar) - toleranceNear) / (bandFar - bandNear);
        const uint32_t angle = load<int8_t>(player + kPlayerTeamSlot) == 0 ? load<uint32_t>(lane + kLaneAngleSideA)
                                                                           : load<uint32_t>(lane + kLaneAngleSideB);
        const math::SineCosine direction = math::fsca_sin_cos(angle);

        for (int32_t index = load<int32_t>(controller + kControllerFirst);
             !(index > load<int32_t>(controller + kControllerLast)); ++index) {
            if (index == load<int8_t>(player + kPlayerOwnSlot)) continue;
            const uint32_t mate = load<uint32_t>(ctx + kCtxPlayers + 4 * static_cast<uint32_t>(index));
            const uint32_t mateTeam = load<uint32_t>(mate + Player::kTeamPointer);
            const float playerX = load<float>(player + kPlayerX), playerZ = load<float>(player + kPlayerZ);
            const float mateX = load<float>(mate + kPlayerX), mateZ = load<float>(mate + kPlayerZ);

            const float reach = distance(playerX - mateX, playerZ - mateZ);
            if (!(reach > bandNear) || !(bandFar > reach)) continue;
            // The point at the mate's distance along the lane, and how far the mate is from it.
            const float pointX = reach * direction.sin + playerX;
            const float pointZ = reach * direction.cos + playerZ;
            const float miss = distance(pointX - mateX, pointZ - mateZ);
            const float tolerance = toleranceSlope * (reach - bandNear) + toleranceNear;
            if (miss > tolerance) continue;

            const uint32_t radiusSum = static_cast<uint32_t>(load<uint8_t>(ai + kAiRadiusA)) +
                                       static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(ai + kAiRadiusB)));
            const float radius = static_cast<float>(static_cast<int32_t>(radiusSum)) * 1.0f;
            if (call_game<int32_t>(kMemberWithinRadius, mate, radius) != 0) continue;
            store<uint32_t>(ai + kAiAngle, call_game<uint32_t>(kAngleBiased, mateTeam) & 0xFFFF);
            store<uint8_t>(ai + kAiMateSlot, static_cast<uint8_t>(load<int8_t>(mate + kPlayerSlot)));
            return 1;
        }
    }
    return 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07E326, ai_find_lane_mate, game::player::find_lane_mate)
