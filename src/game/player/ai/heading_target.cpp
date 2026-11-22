// Placing the two target points of a player's team record (44 bytes per team: a point at +12/+16 and one at
// +20/+24). Both keep their lateral coordinate within a band around a fixed line on the player's side; the second
// takes its depth from the team scale and the direction that best matches the player's heading, the first may be
// turned around the world object so its direction stays within a limit of the team's reference angle.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextAtan2 = 0x00;      // context word: math_atan2_fixed(x, z) -> angle in 1/65536 turn
constexpr uint32_t kContextWorld = 0x04;      // context word: the world record
constexpr uint32_t kContextTeams = 0x4C;      // context: inline array of team record pointers
constexpr uint32_t kWorldObject = 14488;      // world: pointer to an object with a position
constexpr uint32_t kObjectX = 8, kObjectZ = 16;

constexpr uint32_t kPlayerTeam = 14;          // s8: team index, also the row of the target table
constexpr uint32_t kPlayerHeading = 44;       // word: heading in 1/65536 turn
constexpr uint32_t kPlayerDepth = 1136;       // float
constexpr uint32_t kPlayerLateral = 1144;     // float; its sign picks the side
constexpr uint32_t kTeamScale = 72;           // team: float
constexpr uint32_t kTableWide = 252;          // table base: word, 1 selects the wide band
constexpr uint32_t kTargetSize = 44;          // per-team target records
constexpr uint32_t kTargetDepth = 20, kTargetLateral = 24;  // floats: the second point
constexpr uint32_t kFirstDepth = 12, kFirstLateral = 16;    // floats: the first point

constexpr float kLineOffset = 0x1.e47ae0p+1f;                          // 3.785 (0x40723D70)
constexpr float kWideNear = 0x1.7e28f4p+4f, kWideFar = 0x1.2e47aep+5f;  // 23.885, 37.785
constexpr float kNarrowNear = 0x1.233332p+4f, kNarrowFar = 0x1.e370a4p+4f;  // 18.2, 30.215
constexpr float kDepthBase = 41.5f, kDepthStep = 2.75f;
constexpr int32_t kStepMin = -3, kStepMax = 3;
constexpr int32_t kCandidateCount = 7;
// Depth factor per candidate index (index k stands for the step 3 - k); index 0 is never chosen.
constexpr float kFallbackFactor = 47.0f;
constexpr float kFactorTwo = 44.25f, kFactorFour = 38.75f, kFactorFive = 36.0f, kFactorSix = 33.25f;

constexpr uint32_t kAngleClass = 0x0C1024AC;   // player_angle_near_class(team, angle, default class)
constexpr uint32_t kPolarOffset = 0x0C0E4EF8;  // math_polar_offset16(angle, out x, out z, x, z, radius)
constexpr uint32_t kWorldOwnerTeam = 14504;    // world: word compared with the player's byte +12
constexpr uint32_t kWorldOwnerByte = 15504;    // world: s8; zero (with the owner match) allows the wide band
constexpr uint32_t kPlayerTeamByte = 12;       // s8
constexpr uint32_t kPlayerTeamRecord = 3328;   // word: the player's team record
constexpr uint32_t kTeamAngle = 660;           // team: word, an angle
constexpr uint32_t kTeamReferenceAngles = 80;  // team: word per angle class
constexpr uint32_t kTeamSideFlagPositive = 58, kTeamSideFlagNegative = 59;  // team: s8, 0 or 1
constexpr uint32_t kDefaultClass = 4;
constexpr uint8_t kClassTwo = 2, kClassThree = 3;
constexpr int32_t kAngleLimit = 24575;         // the part of the turn beyond this is taken off
constexpr float kNoDistance = 0x1.ad7f28p-24f; // 1e-7 (0x33D6BF94)

int32_t heading_to(ContextPointer context, float x, float z) { return context_angle(context.address, x, z); }

// The lateral coordinate moved onto the band edge `limit` away from the player, along the direction to the
// player's own position as the original computes it (a zero x difference, so the direction is straight along z).
float onto_band_edge(uint32_t player, float limit, ContextPointer context) {
    const float lateral = load<float>(player + kPlayerLateral);
    const float depth = load<float>(player + kPlayerDepth);
    const int32_t angle = heading_to(context, depth - depth, -lateral + 0.0f);
    const float offset = math::fsca_sin_cos(static_cast<uint32_t>(static_cast<uint16_t>(angle))).cos * limit;
    return load<float>(player + kPlayerLateral) + offset;
}

}  // namespace

// ai_place_heading_target @0C0AE7F8: sets the target record of the player's team (`targets` + 44 * team):
//  * +24: the line at +-3.785 on the player's side (mirrored in the wide band); when the player is within the near
//    distance of it or beyond the far one (23.885 / 37.785 wide, 18.2 / 30.215 narrow) the player's lateral
//    position moved by that distance instead, otherwise the line itself;
//  * +20: the team scale times 41.5 + 2.75 * step for the step in -3..2 whose direction from the world object to
//    (scale * (41.5 + 2.75 * step), +24) is closest to the player's heading (the first such on ties).
void place_heading_target(uint32_t targets, uint32_t player, ContextPointer context) {
    // Six saved registers, fr13..fr15, pr, macl and 44 bytes of locals (seven angle differences among them).
    const GuestFrame frame(88);
    const int32_t team = load<int8_t>(player + kPlayerTeam);
    const uint32_t target = targets + kTargetSize * static_cast<uint32_t>(team);
    const uint32_t teamRecord = load<uint32_t>(context.address + kContextTeams + 4 * static_cast<uint32_t>(team));
    const float side = load<float>(player + kPlayerLateral) > 0.0f ? 1.0f : -1.0f;
    const uint32_t heading = load<uint32_t>(player + kPlayerHeading);

    float line = side * kLineOffset;
    float nearLimit, farLimit;
    if (load<uint32_t>(targets + kTableWide) == 1) {
        line = -line;
        nearLimit = kWideNear;
        farLimit = kWideFar;
    } else {
        nearLimit = kNarrowNear;
        farLimit = kNarrowFar;
    }
    const float distance = std::fabs(load<float>(player + kPlayerLateral) - line);
    if (nearLimit > distance) {
        store<float>(target + kTargetLateral, onto_band_edge(player, nearLimit, context));
    } else if (distance > farLimit) {
        store<float>(target + kTargetLateral, onto_band_edge(player, farLimit, context));
    } else {
        store<float>(target + kTargetLateral, line);
    }

    uint16_t difference[kCandidateCount] = {};
    for (int32_t step = kStepMin; step <= kStepMax; ++step) {
        const float scale = load<float>(teamRecord + kTeamScale);
        const uint32_t object = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldObject);
        const float depth = scale * (kDepthStep * static_cast<float>(step) + kDepthBase);
        const float dz = load<float>(target + kTargetLateral) - load<float>(object + kObjectZ);
        const float dx = depth - load<float>(object + kObjectX);
        const uint32_t angle = static_cast<uint16_t>(heading_to(context, dx, dz));
        const int16_t turn = static_cast<int16_t>(angle - heading);
        difference[kStepMax - step] = static_cast<uint16_t>(turn >= 0 ? turn : -turn);
    }
    int32_t best = 1;
    for (int32_t candidate = 2; candidate < kCandidateCount; ++candidate) {
        if (!(difference[candidate] >= difference[best])) best = candidate;
    }

    const float scale = load<float>(teamRecord + kTeamScale);
    float depth;
    switch (best) {
        case 2: depth = scale * kFactorTwo; break;
        case 3: depth = scale * kDepthBase; break;
        case 4: depth = scale * kFactorFour; break;
        case 5: depth = scale * kFactorFive; break;
        case 6: depth = scale * kFactorSix; break;
        default: depth = scale * kFallbackFactor; break;
    }
    store<float>(target + kTargetDepth, depth);
}

// ai_place_first_target @0C0AE4E2: sets the first target point of the player's team (`targets` + 44 * team, the team byte
// taken unsigned here):
//  * +16 as the lateral coordinate of place_heading_target, except that the wide band also needs the world's owner
//    word to equal the player's byte +12 and the world's byte +15504 to be zero ("owner case");
//  * outside the owner case the point may then be turned around the world object: with the team's angle class
//    (player_angle_near_class, default 4) and the direction from the object to the point, when the class and the
//    team's side flag (+58 or +59 by the player's side) agree with the sense of the team angle against the class's
//    reference angle (class 2: flag 0 and positive, or flag 1 and negative; class 3: flag 1 and positive, or flag 0
//    and negative), the part of |team angle - direction| beyond 24575 is turned toward the team angle, keeping the
//    point's distance from the object.
void place_first_target(uint32_t targets, uint32_t player, ContextPointer context) {
    // Six saved registers, fr13..fr15, pr, macl and 48 bytes of locals (the polar offset writes two of them).
    const GuestFrame frame(92);
    constexpr uint32_t kOutX = 4, kOutZ = 8;
    const uint32_t target = targets + kTargetSize * (static_cast<uint32_t>(load<int8_t>(player + kPlayerTeam)) & 0xFF);
    const float side = load<float>(player + kPlayerLateral) > 0.0f ? 1.0f : -1.0f;
    const uint32_t world = load<uint32_t>(context.address + kContextWorld);
    bool ownerCase = false;
    if (load<uint32_t>(world + kWorldOwnerTeam) ==
        static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerTeamByte)))) {
        ownerCase = load<int8_t>(world + kWorldOwnerByte) == 0;
    }

    float line = side * kLineOffset;
    float nearLimit, farLimit;
    if (load<uint32_t>(targets + kTableWide) == 1 && ownerCase) {
        line = -line;
        nearLimit = kWideNear;
        farLimit = kWideFar;
    } else {
        nearLimit = kNarrowNear;
        farLimit = kNarrowFar;
    }
    const float distance = std::fabs(load<float>(player + kPlayerLateral) - line);
    if (nearLimit > distance) {
        store<float>(target + kFirstLateral, onto_band_edge(player, nearLimit, context));
    } else if (distance > farLimit) {
        store<float>(target + kFirstLateral, onto_band_edge(player, farLimit, context));
    } else {
        store<float>(target + kFirstLateral, line);
    }
    if (ownerCase) return;

    // The context's team record for the player's team index; the angle itself comes from the player's own team link.
    const uint32_t team =
        load<uint32_t>(context.address + kContextTeams + 4 * static_cast<uint32_t>(load<int8_t>(player + kPlayerTeam)));
    const uint32_t teamAngle = load<uint32_t>(load<uint32_t>(player + kPlayerTeamRecord) + kTeamAngle);
    const uint8_t angleClass = static_cast<uint8_t>(call_game<uint32_t>(kAngleClass, team, teamAngle, kDefaultClass));
    const uint32_t reference = load<uint32_t>(team + kTeamReferenceAngles + 4 * static_cast<uint32_t>(angleClass));
    const uint32_t directionFunction = load<uint32_t>(context.address + kContextAtan2);
    const uint32_t object = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldObject);
    const float dz = load<float>(target + kFirstLateral) - load<float>(object + kObjectZ);
    const float dx = load<float>(target + kFirstDepth) - load<float>(object + kObjectX);
    const uint32_t direction = static_cast<uint16_t>(call_game<int32_t>(directionFunction, dx, dz));
    const int32_t sense = static_cast<int16_t>(teamAngle - reference) >= 0 ? 1 : -1;
    const int8_t flag = load<float>(player + kPlayerLateral) > 0.0f ? load<int8_t>(team + kTeamSideFlagPositive)
                                                                    : load<int8_t>(team + kTeamSideFlagNegative);
    const uint8_t sideFlag = static_cast<uint8_t>(flag);

    bool turn = false;
    if (angleClass == kClassTwo) {
        turn = (sideFlag == 0 && sense > 0) || (sideFlag == 1 && !(sense >= 0));
    }
    if (!turn) {
        if (angleClass != kClassThree) return;
        turn = (sideFlag == 1 && sense > 0) || (sideFlag == 0 && !(sense >= 0));
        if (!turn) return;
    }

    const int16_t gap = static_cast<int16_t>(teamAngle - direction);
    const uint32_t size = static_cast<uint32_t>(gap >= 0 ? gap : -gap) & 0xFFFF;
    const uint32_t excess = size - static_cast<uint32_t>(kAngleLimit);
    if (!(static_cast<int32_t>(excess) > 0)) return;

    const uint32_t center = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldObject);
    const float offsetX = load<float>(center + kObjectX) - load<float>(target + kFirstDepth);
    const float offsetZ = load<float>(center + kObjectZ) - load<float>(target + kFirstLateral);
    const float squared = offsetX * offsetX + offsetZ * offsetZ;
    const float radius = kNoDistance > squared ? 0.0f : std::sqrt(squared);
    // An unsigned 16-bit product, so a negative sense subtracts the excess.
    const uint32_t angle = ((excess & 0xFFFF) * (static_cast<uint32_t>(sense) & 0xFFFF) + direction) & 0xFFFF;
    const uint32_t origin = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldObject);
    call_game<void>(kPolarOffset, angle, frame[kOutX], frame[kOutZ], load<float>(origin + kObjectX),
                    load<float>(origin + kObjectZ), radius);
    store<float>(target + kFirstDepth, load<float>(frame[kOutX]));
    store<float>(target + kFirstLateral, load<float>(frame[kOutZ]));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0AE4E2, ai_place_first_target, game::player::place_first_target)
VS2_GAME_FUNCTION(0x0C0AE7F8, ai_place_heading_target, game::player::place_heading_target)
