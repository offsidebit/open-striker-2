// Limits of a player's target point: before an AI record walks to a point (player_move_to and friends), the point is
// pulled back behind the line the other team holds and inside the end lines and side lines of the pitch.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kCachedPosition = 0x0C07352E;       // obj_get_cached_pos_3978(world, &x, &y, &z) -> 0 / 1
constexpr uint32_t kSegmentIntersection = 0x0C109D98;  // math_segment_intersection(&x, &z, 8 floats) -> 1 / 0

// Fields of the AI record.
constexpr uint32_t kBody = 0x00;                    // pointer to the player's body record
constexpr uint32_t kOwnTeam = 12, kOtherTeam = 13;  // s8 indices into MatchContext::team
constexpr uint32_t kMoveState = 964;                // u8

// Fields of the body record.
constexpr uint32_t kBodySlot = 12;                 // s8: the player's slot in its team
constexpr uint32_t kBodyX = 1136, kBodyZ = 1144;  // floats: position on the pitch

// Fields of a team record (see team/cut_point.cpp).
constexpr uint32_t kSideFlagPositive = 58, kSideFlagNegative = 59;  // s8, chosen by the sign of a z
constexpr uint32_t kModeAhead = 60, kModeBehind = 61;               // s8, chosen by the sign of an x
constexpr uint32_t kLaneWidths = 64;  // floats indexed by those bytes: the scale of the limits on that side
constexpr uint32_t kGoalLine = 76;    // float
constexpr uint32_t kActiveSlot = 776;  // word: the team's active player slot
constexpr uint32_t kHolder = 872;      // word: player index, -2 = none
constexpr uint32_t kLineXHeld = 876;   // float: x of the team's line

// Fields of the world record (MatchContext::world).
constexpr uint32_t kWorldReference = 14488;   // pointer: record with x at +8, z at +16
constexpr uint32_t kWorldCacheState = 14756;  // word: -2 when the cached point is not valid

}  // namespace

// player_limit_target_point @0C0C8F74: limits the target point (*x, *z) of AI `record` in place and returns what was
// done: 2 when it was pulled back to the other team's line, 4 to an end line, 8 when it was beyond a side line.
//
// `kind` (a byte) chooses the limits: 2 allows the wider ones, 1 skips the line, 0 keeps a larger margin behind the
// line. While the world's cached point is valid, no limits apply: the team's active player takes that point instead
// (in match state 3 only when it stands within 4.785 of the pitch's long axis, z = 0), and in match state 3 every
// other player keeps its target as it is.
//
// Each limit is applied by intersecting the segment from a reference point (the player's own position, or the
// world's reference point for the move states 1..6) to the target with the limiting line; when they do not meet, the
// limited coordinate is simply replaced. The checks are asymmetric, as in the original: the end-line limit applies
// only when the line did not, and the side-line limit reports 8 as soon as the point is beyond it, whether or not it
// was moved.
int32_t limit_target_point(uint32_t record, uint32_t xAddress, uint32_t zAddress, uint32_t kindArgument,
                           ContextPointer context) {
    constexpr uint32_t kSavedBytes = 80;  // six registers, fr12..fr15, pr and 36 bytes of locals
    constexpr uint32_t kLocalX = 0, kLocalZ = 4, kLocalHeight = 32, kLocalHeightOther = 28;
    constexpr int8_t kKindNoLine = 1, kKindWide = 2, kKindNarrow = 0;
    constexpr int8_t kModeLimited = 2;
    constexpr int32_t kCacheInvalid = -2, kNoHolder = -2;
    constexpr uint32_t kMatchStateNoLimits = 3;
    constexpr uint8_t kMoveStateCloserSideLine = 8;
    constexpr uint8_t kStateReferenceFirst = 1, kStateReferenceLast = 6;
    constexpr float kCentreWindow = 4.785f;
    constexpr float kSegmentHalfWidth = 34.0f;   // the end-line and team-line segments run from z = 34 to -34
    constexpr float kSegmentHalfLength = 52.5f;  // the side-line segment runs from x = 52.5 to -52.5
    constexpr uint8_t kResultLine = 2, kResultEndLine = 4, kResultSideLine = 8;

    const GuestFrame frame(kSavedBytes);
    const MatchContext ctx(context);
    const int8_t kind = static_cast<int8_t>(kindArgument);
    const uint32_t own = ctx.team(load<int8_t>(record + kOwnTeam));
    const uint32_t other = ctx.team(load<int8_t>(record + kOtherTeam));
    const uint32_t body = load<uint32_t>(record + kBody);
    uint8_t result = 0;

    // How far the player itself may stand (scaled by the side's lane width before use).
    float bodyLimitX = kind == kKindWide ? 50.5f : 48.5f;
    float bodyLimitZ = kind == kKindWide ? 32.0f : 30.0f;
    const auto is_active_player = [&] {
        return load<int8_t>(body + kBodySlot) == load<int32_t>(own + kActiveSlot);
    };
    // The end line, a little short of it for any but the active player, and the side line.
    float limitX = is_active_player() ? 52.5f : 52.1f;
    float limitZ = load<uint8_t>(record + kMoveState) == kMoveStateCloserSideLine ? 33.0f : 33.6f;

    const auto copy_word = [](uint32_t to, uint32_t from) { store<uint32_t>(to, load<uint32_t>(from)); };
    const auto take_point = [&] {
        copy_word(xAddress, frame[kLocalX]);
        copy_word(zAddress, frame[kLocalZ]);
    };
    if (load<int32_t>(ctx.world() + kWorldCacheState) != kCacheInvalid) {
        if (load<uint32_t>(ctx.state()) == kMatchStateNoLimits) {
            if (!is_active_player()) return 0;
            if (!(kCentreWindow > std::fabs(load<float>(body + kBodyZ)))) return 0;
            call_game<int32_t>(kCachedPosition, ctx.world(), frame[kLocalX], frame[kLocalHeight], frame[kLocalZ]);
            take_point();
            return 0;
        }
        if (load<int32_t>(ctx.world() + kWorldCacheState) != kCacheInvalid && is_active_player()) {
            call_game<int32_t>(kCachedPosition, ctx.world(), frame[kLocalX], frame[kLocalHeightOther],
                               frame[kLocalZ]);
            take_point();
            return 0;
        }
    }

    bool fromReference = false;
    if (kind != kKindWide) {
        const uint8_t state = load<uint8_t>(record + kMoveState);
        fromReference = state >= kStateReferenceFirst && state <= kStateReferenceLast;
    }
    float fromX, fromZ;
    if (fromReference) {
        const uint32_t reference = load<uint32_t>(ctx.world() + kWorldReference);
        fromX = load<float>(reference + 8);
        fromZ = load<float>(reference + 16);
    } else {
        fromX = load<float>(body + kBodyX);
        fromZ = load<float>(body + kBodyZ);
    }

    const auto mode_x = [&](float x, float threshold) {
        return load<int8_t>(own + (x > threshold ? kModeAhead : kModeBehind));
    };
    const auto side_flag_z = [&](float z, float threshold) {
        return load<int8_t>(own + (z > threshold ? kSideFlagPositive : kSideFlagNegative));
    };
    const auto lane_width = [&](int8_t index) {
        return load<float>(own + kLaneWidths + 4 * static_cast<uint32_t>(static_cast<int32_t>(index)));
    };
    // Intersects the segment (x1, z1)-(x2, z2) with the segment from the reference point to the target; when they
    // meet the target becomes the intersection, otherwise `fallback` runs.
    const auto clip = [&](float x1, float z1, float x2, float z2, auto fallback) {
        const float x = load<float>(xAddress), z = load<float>(zAddress);
        if (call_game<int32_t>(kSegmentIntersection, frame[kLocalX], frame[kLocalZ], x1, z1, x2, z2, fromX, fromZ, x,
                               z) == 1) {
            take_point();
        } else {
            fallback();
        }
    };

    // The other team's line (only for a player other than the active one, on a side whose mode is limited).
    if (kind != kKindNoLine && mode_x(load<float>(xAddress), 0.0f) == kModeLimited && !is_active_player()) {
        const float lineX = load<float>(other + kLineXHeld);
        float threshold = lineX;
        if (load<int32_t>(other + kHolder) != kNoHolder) threshold = 0.5f * load<float>(own + kGoalLine) + threshold;
        if (mode_x(load<float>(body + kBodyX), threshold) == kModeLimited &&
            (mode_x(load<float>(xAddress), lineX) == kModeLimited || kind == kKindWide)) {
            const float margin = kind == kKindNarrow ? 1.5f : 0.5f;
            const float line = margin * load<float>(own + kGoalLine) + lineX;
            clip(line, kSegmentHalfWidth, line, -kSegmentHalfWidth, [&] { store<float>(xAddress, line); });
            result = kResultLine;
        }
    }

    // The end line.
    if (result == 0 && std::fabs(load<float>(xAddress)) > limitX &&
        (fromReference || std::fabs(load<float>(body + kBodyX)) > bodyLimitX)) {
        const float x = load<float>(xAddress);
        const int8_t side = mode_x(x, 0.0f);
        const float lane = lane_width(side);
        limitX = lane * limitX;
        bodyLimitX = lane * bodyLimitX;
        if ((mode_x(load<float>(body + kBodyX), bodyLimitX) == side || fromReference) &&
            (mode_x(x, limitX) == side || kind == kKindWide)) {
            clip(limitX, kSegmentHalfWidth, limitX, -kSegmentHalfWidth, [&] { store<float>(xAddress, limitX); });
            result |= kResultEndLine;
        }
    }

    // The side line.
    if (std::fabs(load<float>(zAddress)) > limitZ &&
        (fromReference || std::fabs(load<float>(body + kBodyZ)) > bodyLimitZ)) {
        const float z = load<float>(zAddress);
        const int8_t side = side_flag_z(z, 0.0f);
        const float lane = lane_width(side);
        limitZ = lane * limitZ;
        bodyLimitZ = lane * bodyLimitZ;
        if ((side_flag_z(load<float>(body + kBodyZ), bodyLimitZ) == side || fromReference) &&
            (side_flag_z(z, limitZ) == side || kind == kKindWide)) {
            clip(kSegmentHalfLength, limitZ, -kSegmentHalfLength, limitZ, [&] { store<float>(zAddress, limitZ); });
        }
        result |= kResultSideLine;
    }
    return static_cast<int8_t>(result);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0C8F74, player_limit_target_point, game::player::limit_target_point)
