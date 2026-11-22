// A check of the AI step for a player out wide and deep in the field (|x| of at least 21, |z| of at least 20.1). It
// first looks for a team member inside a cone ahead (team_nearest_in_cone) whose own heading and bearing are close
// to the step's heading; failing that, it accepts the position when the lane in front of the goal line is free and
// the step's heading points inward. Either success records an option code (1 = team member, 2 = inward) at +33 of
// the step record and sets its state byte (+3) to 2. The lane runs along z = 0 from x = 52.5 times the team's
// factor at +72 (the goal line's x) to 31.07 times it.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

// Step record (r4).
constexpr uint32_t kStepLevel = 1;     // u8: widens the cone's sideways band
constexpr uint32_t kStepState = 3;     // byte: set to 2 on success
constexpr uint32_t kStepHeading = 12;  // word: 16-bit heading the checks compare with
constexpr uint32_t kStepOption = 33;   // byte: 1 or 2, which check succeeded
constexpr uint8_t kStateOption = 2;
constexpr uint8_t kOptionMember = 1, kOptionInward = 2;

// Player record (r5).
constexpr uint32_t kPlayerSide = 14;  // s8: index of the team in the context
constexpr uint32_t kPlayerAi = 3328;  // word: AI record
constexpr uint32_t kPlayerX = 1136;   // float
constexpr uint32_t kPlayerZ = 1144;   // float
constexpr uint32_t kAiHeading = 124;  // u16 of the AI record

// Team record (context +76 + 4 * side).
constexpr uint32_t kTeamHalfCodeAhead = 60;   // s8 used when x > 0
constexpr uint32_t kTeamHalfCodeBehind = 61;  // s8 used otherwise
constexpr int8_t kHalfCodeBlocked = 3;
constexpr uint32_t kTeamDirection = 72;       // float: a sign factor for x

// Linked record returned by team_nearest_in_cone.
constexpr uint32_t kLinkedIndex = 4;      // word: index into the context's player list (+196)
constexpr uint32_t kLinkedHeading = 124;  // u16

// Match context.
constexpr uint32_t kContextAngle = 0;     // word: the angle function, (dx, dz) -> binary angle
constexpr uint32_t kContextTeams = 76;    // inline team pointers
constexpr uint32_t kContextPlayers = 196; // inline player pointers

constexpr uint32_t kNearestInCone = 0x0C0E4D5C;  // team_nearest_in_cone(asker, side, heading, near, far, band)
constexpr uint32_t kNearestInLane =
    0x0C0E1936;  // player_nearest_in_lane(side, 1, x0, z0, x1, z1, margin, factor): -2 = none

constexpr float kHalfLength = 52.5f;
constexpr float kMinWideZ = 0x1.419998p+4f;    // game value 20.0999985
constexpr float kMinDeepX = 0x1.4FFFFEp+4f;    // game value 20.9999981
constexpr float kFarX = 46.5f;
constexpr float kLevelScale = 0x1.333332p+0f;  // game value 1.19999993
constexpr float kLevelDivisor = 4.0f;
constexpr float kBandFar = 0x1.E66666p+1f;     // game value 3.79999995 (beyond x 46.5)
constexpr float kBandNear = 0x1.199998p+3f;    // game value 8.79999924
constexpr float kConeNear = 0x1.47AE14p-7f;    // game value 0.00999999978
constexpr int32_t kConeHeadingLimitFar = 13653, kConeHeadingLimitNear = 10922;  // 75 and 60 degrees
constexpr int32_t kMemberHeadingLimit = 16383;                                   // 90 degrees
constexpr float kLaneEndX = 0x1.F11EB8p+4f;    // game value 31.0699997
constexpr float kLaneFactor = 32.0f;
constexpr int32_t kNone = -2;
constexpr uint32_t kInwardPositiveZSide0 = 24575, kInwardPositiveZSide1 = 40959;  // 135 and 225 degrees
constexpr uint32_t kInwardNegativeZSide0 = 8191, kInwardNegativeZSide1 = 57343;   // 45 and 315 degrees
constexpr int32_t kInwardHeadingLimit = 8374;  // about 46 degrees
constexpr float kInwardMaxX = 0x1.1FC28Ep+5f;  // game value 35.9699974
constexpr float kInwardMinX = 0x1.211EB8p+4f;  // game value 18.0699997
constexpr float kInwardMinZ = 22.0f;

int32_t magnitude(int32_t value) { return value >= 0 ? value : -value; }

int32_t side(uint32_t player) { return load<int8_t>(player + kPlayerSide); }

// The 16-bit difference of a heading and the step's heading word.
int32_t heading_difference(uint32_t heading, uint32_t step) {
    return static_cast<int16_t>((heading & 0xFFFF) - load<uint32_t>(step + kStepHeading));
}

}  // namespace

// ai_check_wide_option. Returns 1 when an option was found (and recorded), else 0.
int32_t check_wide_option(uint32_t step, uint32_t player, ContextPointer context) {
    constexpr uint32_t kAiLocal = 0;
    GuestFrame frame(44);  // six saved registers, three saved floats, the return address and the AI record
    const uint32_t team = load<uint32_t>(context.address + kContextTeams + 4 * side(player));
    store<uint32_t>(frame[kAiLocal], load<uint32_t>(player + kPlayerAi));
    const float far = -std::fabs(load<float>(player + kPlayerX)) + kHalfLength;
    if (kMinWideZ > std::fabs(load<float>(player + kPlayerZ))) return 0;
    const uint32_t halfCode = load<float>(player + kPlayerX) > 0.0f ? kTeamHalfCodeAhead : kTeamHalfCodeBehind;
    if (load<int8_t>(team + halfCode) == kHalfCodeBlocked) return 0;
    if (kMinDeepX > std::fabs(load<float>(player + kPlayerX))) return 0;

    // A team member in the cone ahead.
    const bool beyond = std::fabs(load<float>(player + kPlayerX)) > kFarX;
    const int32_t coneLimit = beyond ? kConeHeadingLimitFar : kConeHeadingLimitNear;
    const float levelOffset = -(static_cast<float>(load<uint8_t>(step + kStepLevel)) * kLevelScale) / kLevelDivisor;
    const float band = levelOffset + (beyond ? kBandFar : kBandNear);
    const uint32_t linked = call_game<uint32_t>(kNearestInCone, player, side(player),
                                                load<uint32_t>(step + kStepHeading), kConeNear, far, band);
    if (linked != 0) {
        const uint32_t memberIndex = load<uint32_t>(linked + kLinkedIndex);
        const uint32_t member = load<uint32_t>(context.address + kContextPlayers + 4 * memberIndex);
        const int32_t memberHeading = heading_difference(load<uint16_t>(linked + kLinkedHeading), step);
        const float dz = load<float>(member + kPlayerZ) - load<float>(player + kPlayerZ);
        const float dx = load<float>(member + kPlayerX) - load<float>(player + kPlayerX);
        const uint32_t angleFunction = load<uint32_t>(context.address + kContextAngle);
        const int32_t angle = static_cast<int16_t>(call_game<int32_t>(angleFunction, dx, dz));
        const int32_t bearing = heading_difference(static_cast<uint32_t>(angle), step);
        if (magnitude(memberHeading) < kMemberHeadingLimit && magnitude(bearing) < coneLimit) {
            store<uint8_t>(step + kStepOption, kOptionMember);
            store<uint8_t>(step + kStepState, kStateOption);
            return 1;
        }
    }

    // The lane in front of the goal line, and an inward heading.
    const float direction = load<float>(team + kTeamDirection);
    const int32_t nearest = call_game<int32_t>(kNearestInLane, side(player), 1, direction * kHalfLength, 0.0f,
                                               direction * kLaneEndX, 0.0f, 0.0f, kLaneFactor);
    const uint32_t aiHeading = load<uint16_t>(load<uint32_t>(frame[kAiLocal]) + kAiHeading);
    uint32_t inward;
    if (load<float>(player + kPlayerZ) > 0.0f) {
        inward = side(player) == 0 ? kInwardPositiveZSide0 : kInwardPositiveZSide1;
    } else {
        inward = side(player) == 0 ? kInwardNegativeZSide0 : kInwardNegativeZSide1;
    }
    const int32_t turn = static_cast<int16_t>(aiHeading - inward);
    if (nearest == kNone) return 0;
    if (magnitude(turn) >= kInwardHeadingLimit) return 0;
    if (!(kInwardMaxX > std::fabs(load<float>(player + kPlayerX)))) return 0;
    if (!(std::fabs(load<float>(player + kPlayerX)) > kInwardMinX)) return 0;
    if (!(std::fabs(load<float>(player + kPlayerZ)) > kInwardMinZ)) return 0;
    store<uint8_t>(step + kStepOption, kOptionInward);
    store<uint8_t>(step + kStepState, kStateOption);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07F390, ai_check_wide_option, game::player::check_wide_option)
