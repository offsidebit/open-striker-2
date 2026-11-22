// The 16-bit angle an AI player aims along its side's lane: a degree value blended from the side record's
// per-lane floats, or one of the side's stored angles. Fields of the context (r14) and of the side record are named
// by offset because their purpose has not been established beyond what is used here.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextMatch = 4;       // word: match record
constexpr uint32_t kContextSides = 76;      // words: side records indexed by the player's slot
constexpr uint32_t kContextEntities = 196;  // words: entity records indexed by a match word

constexpr uint32_t kMatchEntityIndex = 14504;  // word: index into the context's entities
constexpr uint32_t kMatchLine = 14488;         // word: record whose float +16 is a line the entity is compared with
constexpr uint32_t kMatchBoundary = 14692;     // float

constexpr uint32_t kPlayerSlot = 14;      // s8
constexpr uint32_t kPlayerZ = 1144;       // float (also the entity's)
constexpr uint32_t kTeamAngle = 124;      // s16 in the team record
constexpr uint32_t kLineValue = 16;       // float

constexpr uint32_t kSideLaneA = 58;       // s8: lane index used when the compared value lies beyond the line
constexpr uint32_t kSideLaneB = 59;       // s8: lane index otherwise
constexpr uint32_t kSideLaneFar = 60;     // s8
constexpr uint32_t kSideLaneNear = 61;    // s8
constexpr uint32_t kSideLanes = 64;       // floats, one per lane
constexpr uint32_t kSideAnchor = 76;      // float
constexpr uint32_t kSideStoredAngle = 88; // word
constexpr uint32_t kSideBase = 112;       // float
constexpr uint32_t kSideFlags = 740;      // word
constexpr uint32_t kSideMode = 731;       // s8

constexpr uint32_t kFlagsPair = 0x60;
constexpr uint32_t kFlagsLane = 0x1;
constexpr uint32_t kFlagsWide = 0x80;
constexpr uint32_t kFlagsNarrow = 0x2;

int32_t signed_byte(uint32_t address) { return load<int8_t>(address); }

}  // namespace

// ai_side_angle @0C07C004: returns the 16-bit angle for `player`'s side. Lane choice comes from comparing the
// entity (a context record selected by the match) with a line stored in the match; the side's flags decide whether
// the angle is a blend of lane values (in degrees, scaled to 65536 per turn) or the stored angle (+88), possibly
// moved by 8191 toward the team's angle (+124).
uint32_t side_angle(uint32_t player, ContextPointer context) {
    constexpr float kLaneScale = 0x1.e47ae0p+1f;       // 3.785 (0x40723D70)
    constexpr float kNarrowScale = 0x1.233332p+3f;     // 9.1 (0x41119999)
    constexpr float kWideScale = 0x1.a40000p+4f;       // 26.25
    constexpr float kBlend = 0x1.680000p+5f;           // 45
    constexpr float kDegreesToAngle = 0x1.6c16c0p+7f;  // 65536 / 360 (0x43360B60)
    constexpr float kNearZ = 0x1.419998p+4f;           // 20.1 (0x41A0CCCC)
    constexpr int32_t kStep = 8191;
    constexpr int32_t kNearSpan = 4095;
    constexpr int32_t kFarSpan = 20479;
    constexpr int32_t kModeTwo = 2, kModeOne = 1, kModeThree = 3;
    constexpr uint32_t kAngleMask = 0xFFFF;

    GuestFrame frame(16);  // two saved registers and two local words
    const uint32_t match = load<uint32_t>(context.address + kContextMatch);
    const uint32_t team = load<uint32_t>(player + Player::kTeamPointer);
    const uint32_t entity_index = load<uint32_t>(match + kMatchEntityIndex);
    const uint32_t entity = load<uint32_t>(context.address + kContextEntities + 4 * entity_index);
    const float line = load<float>(load<uint32_t>(match + kMatchLine) + kLineValue);
    const float entity_z = load<float>(entity + kPlayerZ);
    const float player_z = load<float>(player + kPlayerZ);
    const uint32_t side = load<uint32_t>(context.address + kContextSides +
                                         4 * static_cast<uint32_t>(signed_byte(player + kPlayerSlot)));

    const auto pick_lane = [&](bool first) { return signed_byte(side + (first ? kSideLaneA : kSideLaneB)); };
    const auto lane_float = [&](uint32_t lane) { return load<float>(side + kSideLanes + 4 * lane); };
    // Degrees from the lane value x and the side's base y, as an angle.
    const auto blended = [&](uint32_t lane, bool subtract) {
        const float x = lane_float(lane);
        const float y = load<float>(side + kSideBase);
        const float degrees = subtract ? y - x * kBlend : kBlend * x + y;
        return op_ftrc(degrees * kDegreesToAngle) & kAngleMask;
    };

    const int32_t first_lane = pick_lane(entity_z > line);
    const uint32_t lane = static_cast<uint32_t>(first_lane) & 0xFF;
    const uint32_t flags = load<uint32_t>(side + kSideFlags);
    if ((flags & kFlagsPair) != 0 || ((flags & kFlagsLane) != 0 && signed_byte(side + kSideMode) == kModeTwo)) {
        const int32_t chosen = pick_lane(player_z > lane_float(lane) * kLaneScale);
        return blended(lane, chosen == static_cast<int32_t>(lane));
    }
    if ((load<uint32_t>(side + kSideFlags) & kFlagsLane) != 0 &&
        (signed_byte(side + kSideMode) == kModeOne || signed_byte(side + kSideMode) == 0)) {
        const uint32_t second_lane = static_cast<uint32_t>(pick_lane(line > entity_z)) & 0xFF;
        const int32_t chosen = pick_lane(player_z > lane_float(second_lane) * kNarrowScale);
        return blended(lane, chosen != static_cast<int32_t>(lane));
    }

    bool stored = (load<uint32_t>(side + kSideFlags) & kFlagsWide) != 0;
    if (!stored && (load<uint32_t>(side + kSideFlags) & kFlagsNarrow) != 0 &&
        signed_byte(side + kSideMode) == kModeThree) {
        const float boundary = load<float>(match + kMatchBoundary);
        const int32_t pick = boundary > load<float>(side + kSideAnchor) * kWideScale
                                 ? signed_byte(side + kSideLaneFar)
                                 : signed_byte(side + kSideLaneNear);
        stored = pick == kModeThree;
    }
    const uint32_t stored_angle = load<uint32_t>(side + kSideStoredAngle);
    if (stored) return stored_angle & kAngleMask;

    const uint32_t high = stored_angle + kStep;
    const uint32_t low = stored_angle - kStep;
    const int16_t offset = static_cast<int16_t>(static_cast<uint32_t>(load<int16_t>(team + kTeamAngle)) - stored_angle);
    const int32_t span = offset >= 0 ? offset : -static_cast<int32_t>(offset);
    uint32_t result = stored_angle;
    if (kNearZ > std::fabs(player_z)) {
        if (span >= kNearSpan) result = offset >= 0 ? high : low;
    } else if (span >= kFarSpan) {
        result = offset >= 0 ? high : low;
    }
    return result & kAngleMask;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07C004, ai_side_angle, game::player::side_angle)
