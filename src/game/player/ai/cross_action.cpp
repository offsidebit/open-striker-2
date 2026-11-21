// AI "cross" evaluation, run by the action variant that follows a cross: decides whether the player crosses. Nothing
// happens while the ball is out of play or the team record's +148 value exceeds 2. The kind byte of the player's
// side record for the half the player is in (beyond or within a fraction of 36.07 in x) then chooses between a cross
// along one of two turn headings and the generic lane action. The checks look for members of the side named by the
// player's byte +15 inside cones (team_any_in_cone) or within a radius of the player.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

// AI step record.
constexpr uint32_t kStepPhase = 0x00;       // byte: 4 once a cross is chosen
constexpr uint32_t kStepLevel = 0x01;       // byte: widens and lengthens the cones
constexpr uint32_t kStepTimer = 0x02;       // byte: set to -2
constexpr uint32_t kStepStage = 0x03;       // byte: set to 2
constexpr uint32_t kStepHeading = 12;       // word: heading the player currently aims along
constexpr uint32_t kStepActionHeading = 28; // word: heading of the chosen cross
constexpr uint32_t kStepCommitted = 36;     // word: set to 1

// Player record.
constexpr uint32_t kPlayerSide = 14;        // signed byte: index of the player's own side record
constexpr uint32_t kPlayerCheckedSide = 15; // signed byte: side whose members the cone checks look for
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;  // floats
constexpr uint32_t kPlayerTeam = 0xD00;     // word: the team record the player points to
constexpr uint32_t kTeamValue = 148;        // float of the team record: above 2 no cross is considered
constexpr uint32_t kTeamFlags = 180;        // word of the team record
constexpr uint32_t kTeamFlagNoConeCheck = 0x20;

// Context (r14) and the records it leads to.
constexpr uint32_t kContextWorld = 4;       // world record
constexpr uint32_t kContextSides = 76;      // side records by side index
constexpr uint32_t kContextPlayers = 196;   // player records by player index
constexpr uint32_t kWorldBall = 14488;      // word of the world record: record with the ball's x (+8) and z (+16)
constexpr uint32_t kWorldConeOverride = 14680;  // signed byte of the world record
constexpr uint32_t kBallX = 8, kBallZ = 16;
constexpr uint32_t kSideReferencePlayer = 776;  // word of a side record: index of the player the distance is from
constexpr uint32_t kSideDepthScale = 76;    // float of a side record: fraction of 36.07 that splits the halves
constexpr uint32_t kSideKindBeyond = 60;    // signed byte of a side record: kind beyond that x
constexpr uint32_t kSideKindWithin = 61;    // signed byte of a side record: kind within it
constexpr int8_t kKindCross = 3;

constexpr uint32_t kAnyInCone = 0x0C0E4C8A;      // team_any_in_cone(asker, side, heading, inner, outer, width)
constexpr uint32_t kTurnHeadings = 0x0C07F6A8;   // ai_choose_turn_headings(step, player, &headings[2])
constexpr uint32_t kMemberWithinRadius = 0x0C07E58C;  // ai_team15_member_within_radius(player, radius)
constexpr uint32_t kFillLaneAction = 0x0C07DD00;  // ai_fill_lane_action_record(step, player, option, flag)

constexpr float kTinySquare = 0x1.ad7f28p-24f;  // game value 9.99999941e-08 (0x33D6BF94)

}  // namespace

// ai_evaluate_cross_action: returns 1 when the step record now holds an action (a cross: phase 4, the heading at +28
// and the other fields set; or what ai_fill_lane_action_record filled in), else 0.
//
// With kind 3 the cone ahead of the current heading (unless the world's override byte is 1 or the team flag 0x20 is
// set) must hold a member, or the lane action is tried instead - and only within 8.5 of the side's reference player.
// The cross then takes the first of the two turn headings whose cone is empty (the cone checks are skipped while the
// override byte is set), or the current heading when both are occupied. Any other kind picks a lane option: 0 when
// the near cone holds a member or one is within the step's radius, 1 when the far cone does, otherwise none.
int32_t evaluate_cross(uint32_t step, uint32_t player, ContextPointer context) {
    constexpr float kMaxTeamValue = 2.0f;
    constexpr float kGoalMouthZ = 0x1.e47ae0p+1f;   // game value 3.78499985 (0x40723D70)
    constexpr float kEndLineX = 0x1.a6833ap+5f;     // game value 52.8140755 (0x4253419D)
    constexpr float kTouchLineZ = 0x1.12833ap+5f;   // game value 34.3140755 (0x4209419D)
    constexpr float kHalfLengthX = 36.07f;
    constexpr float kLevelDivisor = 4.0f;
    constexpr float kCrossRange = 8.5f;

    // Saved r9..r13, four floats and the return address, plus 12 bytes of locals (the two turn headings at +4).
    GuestFrame frame(5 * 4 + 4 * 4 + 4 + 12);
    constexpr uint32_t kHeadingsLocal = 4;

    const uint32_t ctx = context.address;
    const auto side_record = [&](uint32_t indexOffset) {
        return load<uint32_t>(ctx + kContextSides + 4 * signed_index(load<int8_t>(player + indexOffset)));
    };
    const auto any_in_cone = [&](uint32_t heading, float inner, float outer, float width) {
        const uint32_t side = signed_index(load<int8_t>(player + kPlayerCheckedSide));
        return call_game<int32_t>(kAnyInCone, player, side, heading, inner, outer, width) != 0;
    };
    const auto current_heading = [&] { return load<uint32_t>(step + kStepHeading); };
    const auto world_override = [&] {
        return load<int8_t>(load<uint32_t>(ctx + kContextWorld) + kWorldConeOverride);
    };

    const uint32_t entryHeading = load<uint32_t>(step + kStepHeading);  // kept when both turn headings are occupied
    const uint32_t ownSide = side_record(kPlayerSide);
    const uint32_t team = load<uint32_t>(player + kPlayerTeam);
    const uint32_t referenceIndex = load<uint32_t>(side_record(kPlayerCheckedSide) + kSideReferencePlayer);
    const uint32_t reference = load<uint32_t>(ctx + kContextPlayers + 4 * referenceIndex);
    const float dx = load<float>(player + kPlayerX) - load<float>(reference + kPlayerX);
    const float dz = load<float>(player + kPlayerZ) - load<float>(reference + kPlayerZ);
    const float square = dx * dx + dz * dz;
    const float distance = kTinySquare > square ? 0.0f : std::sqrt(square);

    if (load<float>(team + kTeamValue) > kMaxTeamValue) return 0;
    // Out of play: outside the goal mouth and beyond an end line or a touch line.
    const auto ball = [&](uint32_t axis) {
        return std::fabs(load<float>(load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldBall) + axis));
    };
    if (ball(kBallZ) > kGoalMouthZ) {
        if (ball(kBallX) > kEndLineX) return 0;
        if (ball(kBallZ) > kTouchLineZ) return 0;
    }

    const bool beyond = load<float>(player + kPlayerX) > load<float>(ownSide + kSideDepthScale) * kHalfLengthX;
    const int8_t kind = load<int8_t>(ownSide + (beyond ? kSideKindBeyond : kSideKindWithin));
    const float level = static_cast<float>(load<uint8_t>(step + kStepLevel));

    if (kind == kKindCross) {
        constexpr float kAheadOuter = 7.5f, kAheadWidth = 5.0f;
        constexpr float kWideZ = 31.0f;
        constexpr float kWideOuter = 0x1.333332p+0f;  // game value 1.19999993 (0x3F999999)
        constexpr float kWideWidth = 0x1.999998p-1f;  // game value 0.799999952 (0x3F4CCCCC)
        constexpr float kOuter = 3.0f, kWidth = 2.0f;
        const float aheadOuter = level * 0.5f / kLevelDivisor + kAheadOuter;
        const float aheadWidth = kAheadWidth - level / kLevelDivisor;
        if (world_override() != 1 && (load<uint32_t>(team + kTeamFlags) & kTeamFlagNoConeCheck) == 0 &&
            !any_in_cone(current_heading(), 0.0f, aheadOuter, aheadWidth)) {
            if (distance > kCrossRange && (load<uint32_t>(team + kTeamFlags) & kTeamFlagNoConeCheck) == 0) return 0;
            return call_game<int32_t>(kFillLaneAction, step, player, 0u, 0u) != 0 ? 1 : 0;
        }

        const bool wide = std::fabs(load<float>(player + kPlayerZ)) > kWideZ;
        const float outer = wide ? kWideOuter : kOuter;
        const float width = wide ? kWideWidth : kWidth;
        call_game<void>(kTurnHeadings, step, player, frame[kHeadingsLocal]);
        const uint32_t primary = load<uint32_t>(frame[kHeadingsLocal]);
        const uint32_t secondary = load<uint32_t>(frame[kHeadingsLocal + 4]);
        uint32_t heading = entryHeading;
        if (world_override() != 0 || !any_in_cone(primary, 0.0f, outer, width)) {
            heading = primary;
        } else if (!any_in_cone(secondary, 0.0f, outer, width)) {
            heading = secondary;
        }
        store<uint32_t>(step + kStepCommitted, 1);
        store<uint8_t>(step + kStepStage, 2);
        store<uint32_t>(step + kStepActionHeading, heading);
        store<uint8_t>(step + kStepPhase, 4);
        store<int8_t>(step + kStepTimer, -2);
        return 1;
    }

    constexpr uint32_t kOptionNear = 0, kOptionFar = 1, kOptionNone = 5;
    constexpr float kNearInner = 2.0f, kNearOuterBias = 9.0f, kRadiusBias = 1.0f;
    constexpr float kNearWidthBias = 0x1.333332p+2f;  // game value 4.79999971 (0x40999999)
    constexpr float kNearWidthScale = 0x1.333332p+0f; // game value 1.19999993 (0x3F999999)
    constexpr float kFarInner = 8.0f, kFarOuter = 40.0f, kFarWidth = 10.0f;
    const float quarter = level / kLevelDivisor;
    const float nearWidth = kNearWidthBias - level * kNearWidthScale / kLevelDivisor;
    uint32_t option = kOptionNone;
    if (any_in_cone(current_heading(), kNearInner, quarter + kNearOuterBias, nearWidth) ||
        call_game<int32_t>(kMemberWithinRadius, player, quarter + kRadiusBias) != 0) {
        option = kOptionNear;
    } else if (any_in_cone(current_heading(), kFarInner, kFarOuter, kFarWidth)) {
        option = kOptionFar;
    }
    if (option == kOptionNone) return 0;
    return call_game<int32_t>(kFillLaneAction, step, player, option, 0u) != 0 ? 1 : 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07D0E8, ai_evaluate_cross_action, game::player::evaluate_cross)
