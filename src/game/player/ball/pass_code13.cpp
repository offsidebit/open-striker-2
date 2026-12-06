// The two situation updates ball_pass_scan runs on a player's ball AI record before it scans the team-mates: the one
// for entries with action code 13, which picks one of twelve preset distance pairs from where the player stands, and
// the one for the special action descriptor 0x0C138244, which sets the near distance from the player's depth.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kDistanceBand = 0x0C1003FC;     // player_distance_band(team, x) -> 0..3
constexpr uint32_t kClassifyAction = 0x0C0B1D92;   // ball_classify_action(teamIndex, angle) -> u8
constexpr uint32_t kAngleInsideArc = 0x0C102404;   // player_angle_inside_arc(team, angle, z, arc)

// Ball AI record.
constexpr uint32_t kAction = 136;                  // word: pointer to the current action descriptor
constexpr uint32_t kNearDistance = 176;            // float
constexpr uint32_t kRadius = 184;                  // float

// Player record.
constexpr uint32_t kTeamIndex = 14;                // s8
constexpr uint32_t kAngle = 44;                    // word
constexpr uint32_t kPositionX = 1136, kPositionZ = 1144;
constexpr uint32_t kAiRecord = 3328;               // word: the player's own ball AI record

// Team record (the match context's team array, by the player's team byte).
constexpr uint32_t kFieldScale = 76;               // float: x scale of the zone limits
constexpr uint32_t kZoneAhead = 60, kZoneBehind = 61;  // s8: zone codes beyond / short of the limit
constexpr uint8_t kZoneCode3 = 3;
constexpr uint32_t kTeamMode = 766;                // u8 of the player's AI record
constexpr uint8_t kTeamMode5 = 5;

// Action descriptors.
constexpr uint32_t kSkipAction = 0x0C1385A4;       // code 13 entries with this descriptor are left alone
constexpr uint32_t kDescriptorBase = 0x0C135AE4;
constexpr uint32_t kDescriptorA = kDescriptorBase + 10560, kDescriptorB = kDescriptorBase + 9312;
constexpr uint32_t kPresetPairs = 0x0C138924;      // twelve (near, radius) float pairs
constexpr uint8_t kClassified2 = 2;

uint32_t team_index(uint32_t player) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kTeamIndex)));
}

uint8_t classify(uint32_t player) {
    return static_cast<uint8_t>(call_game<uint32_t>(kClassifyAction, team_index(player), load<uint32_t>(player + kAngle)));
}

// The team's zone code on the player's side of the limit `scale` * the team's x scale.
int8_t zone_code(uint32_t team, uint32_t player, float scale) {
    const float limit = load<float>(team + kFieldScale) * scale;
    return load<float>(player + kPositionX) > limit ? load<int8_t>(team + kZoneAhead) : load<int8_t>(team + kZoneBehind);
}

}  // namespace

// Picks preset k (0..11) of the (near distance, radius) pairs at 0x0C138924 from the player's distance band, zone
// codes, depth and action descriptor, and stores near = (preset.near - cut) * scale and radius = (preset.radius - cut)
// * scale, where cut is 0.08 or 0.1 of the player's |z| for presets 5 and 6 when classified 2 (else 0) and scale is
// 1.0 (classified 2) or 1.1, times 0.75 when the AI record's mode byte +766 is 5. Records whose descriptor is
// 0x0C1385A4, and situations that match no preset, are left alone.
void ball_pass_code13_update(uint32_t ai, uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 44;  // six registers, fr14/fr15, pr and two local words
    constexpr uint32_t kLocalBand = 0, kLocalAi = 4;
    constexpr int8_t kNoPreset = -1;
    const float kNearZ = float_from_bits(0x41700000);        // 15.0
    const float kZoneScaleA = float_from_bits(0x417BFFFF);   // 15.749999
    const float kZoneScaleB = float_from_bits(0x421047AE);   // 36.07
    const float kZoneScaleC = float_from_bits(0x41D20000);   // 26.25
    const float kArc = float_from_bits(0xC1B40000);          // -22.5
    const float kInsideZ = float_from_bits(0x41200000);      // 10.0
    const float kCutNear = float_from_bits(0x3DA3D70A);      // 0.08
    const float kCutFar = float_from_bits(0x3DCCCCCC);       // 0.1, one ulp below 0.1f
    const float kOtherScale = float_from_bits(0x3F8CCCCC);   // 1.1, one ulp below 1.1f
    const float kMode5Scale = float_from_bits(0x3F400000);   // 0.75
    const float kOne = 1.0f;

    if (load<uint32_t>(ai + kAction) == kSkipAction) return;
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    int8_t preset = kNoPreset;
    float cut = 0.0f;
    store<uint32_t>(frame[kLocalAi], load<uint32_t>(player + kAiRecord));
    const uint32_t team = ctx.team(load<int8_t>(player + kTeamIndex));
    store<uint8_t>(frame[kLocalBand],
                   static_cast<uint8_t>(call_game<uint32_t>(kDistanceBand, team, load<float>(player + kPositionX))));
    const uint32_t action = ai + kAction;

    if (classify(player) == 0 && kNearZ > std::fabs(load<float>(player + kPositionZ))) {
        preset = load<uint32_t>(action) == kDescriptorA ? 0 : 1;
    } else if (load<uint8_t>(frame[kLocalBand]) == 2) {
        if (zone_code(team, player, kZoneScaleA) == kZoneCode3) {
            preset = load<uint32_t>(action) == kDescriptorA ? 2 : 3;
        } else if (load<uint32_t>(action) == kDescriptorA) {
            preset = 4;
        } else if (call_game<uint32_t>(kAngleInsideArc, team, load<uint32_t>(player + kAngle),
                                       load<float>(player + kPositionZ), kArc) == 0) {
            preset = 7;
        } else if (kInsideZ > std::fabs(load<float>(player + kPositionZ))) {
            preset = 5;
            if (classify(player) == kClassified2) cut = std::fabs(load<float>(player + kPositionZ)) * kCutNear;
        } else {
            preset = 6;
            if (classify(player) == kClassified2) cut = std::fabs(load<float>(player + kPositionZ)) * kCutFar;
        }
    } else if (load<uint32_t>(action) == kDescriptorA) {
        if (zone_code(team, player, kZoneScaleB) == kZoneCode3) preset = 8;
        else preset = zone_code(team, player, kZoneScaleC) == kZoneCode3 ? 9 : 10;
    } else if (load<uint32_t>(action) == kDescriptorB) {
        preset = 11;
    }

    float scale = classify(player) == kClassified2 ? kOne : kOtherScale;
    if (preset == kNoPreset) return;
    scale *= load<uint8_t>(load<uint32_t>(frame[kLocalAi]) + kTeamMode) == kTeamMode5 ? kMode5Scale : kOne;
    const uint32_t pair = kPresetPairs + 8 * static_cast<uint32_t>(static_cast<int32_t>(preset));
    store<float>(ai + kNearDistance, scale * (load<float>(pair) - cut));
    store<float>(ai + kRadius, scale * (load<float>(pair + 4) - cut));
}

// For the special action descriptor: near distance = 0.5 * |z| + 23.
void ball_pass_special_action_update(uint32_t ai, uint32_t player) {
    const float kHalf = float_from_bits(0x3F000000), kBase = float_from_bits(0x41B80000);  // 0.5, 23.0
    store<float>(ai + kNearDistance, kHalf * std::fabs(load<float>(player + kPositionZ)) + kBase);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B5750, ball_pass_code13_update, game::player::ball_pass_code13_update)
VS2_GAME_FUNCTION(0x0C0B599A, ball_pass_special_action_update, game::player::ball_pass_special_action_update)
