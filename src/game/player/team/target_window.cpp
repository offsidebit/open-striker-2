// The target window of a team on its goal line: two points at the goal line's x, a lane width either side of the
// world's aim point, each nudged along the direction from the reference point and, unless the team is free of it,
// pulled back to the line the team holds.
#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSegmentIntersection = 0x0C109D98;  // math_segment_intersection(&x, &z, 8 floats) -> 1 / 0

// Fields of a team record (see team/cut_point.cpp).
constexpr uint32_t kSideFlagPositive = 58, kSideFlagNegative = 59;  // s8, chosen by the sign of a z
constexpr uint32_t kModeAhead = 60, kModeBehind = 61;               // s8, chosen by the sign of an x
constexpr uint32_t kLaneWidths = 64;  // floats indexed by the side flags
constexpr uint32_t kGoalLine = 76;    // float
constexpr uint32_t kLineXHeld = 876;  // float: x of the team's line

constexpr uint32_t kWorldReference = 14488;  // pointer: reference record (x at +8)
constexpr uint32_t kWorldAimZ = 14696;       // float
constexpr uint32_t kMatchStateCode = 4;      // word of the match state record

// The game's clamp of `read()` to [low, high], with the test order of its inverted-range form kept.
template <typename Read>
float clamp_as_game(float low, float high, Read read) {
    if (low > high) {
        if (high > read()) return high;
        const float value = read();
        return value > low ? low : value;
    }
    if (low > read()) return low;
    if (read() > high) return high;
    return read();
}

}  // namespace

// team_target_window @0C103EA4: the two ends of team `teamIndex`'s (a byte) target window seen from (fromX, fromZ):
// the first into (*outX0, *outZ0), the second into the two stack arguments (x, z). The window lies on the goal line
// (the team's +76 times 51.875), at the world's aim z (clamped to +-3.285) plus and minus 3.285 lane widths, each end
// moved by half the cosine of the direction from the reference point to it. In match states 8 and 9 a team whose
// mode for its line is not 3 is not free: each end is then cut where the segment from (fromX, fromZ) to it crosses
// the team's held line (x = +876, z from 34 to -34), when it does. Returns 1 when free, else 0.
int32_t team_target_window(uint32_t /*unused*/, uint32_t teamIndex, uint32_t outX0, uint32_t outZ0, float fromX,
                           float fromZ, ContextPointer context) {
    constexpr uint32_t kSavedBytes = 108;  // six registers, fr12..fr15, pr and 64 bytes of locals
    constexpr uint32_t kLocalWindowZ = 32, kLocalWindowX = 40;    // two floats each
    constexpr uint32_t kLocalClippedZ = 48, kLocalClippedX = 56;  // two floats each
    constexpr float kHalfWindow = 0x1.a47ae0p+1f;  // 3.285 (0x40523D70)
    constexpr float kGoalLineScale = 51.875f;
    constexpr float kLineModeLimit = 41.5f;
    constexpr uint32_t kStateRestartA = 8, kStateRestartB = 9;
    constexpr int8_t kModeHeld = 3;
    constexpr float kLineHalfWidth = 34.0f;
    constexpr int32_t kEnds = 2;

    const uint32_t outX1 = stack_argument(0);
    const uint32_t outZ1 = stack_argument(1);
    const GuestFrame frame(kSavedBytes);
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(static_cast<int32_t>(teamIndex & 0xFF));
    const float lineX = load<float>(team + kLineXHeld);
    const float aimZ = clamp_as_game(-kHalfWindow, kHalfWindow, [&] { return load<float>(ctx.world() + kWorldAimZ); });

    const uint32_t stateCode = load<uint32_t>(ctx.state() + kMatchStateCode);
    bool free = true;
    if (stateCode == kStateRestartA || stateCode == kStateRestartB) {
        const bool ahead = load<float>(team + kLineXHeld) > kLineModeLimit;
        free = load<int8_t>(team + (ahead ? kModeAhead : kModeBehind)) == kModeHeld;
    }

    const int8_t side = load<int8_t>(team + (fromZ > 0.0f ? kSideFlagPositive : kSideFlagNegative));
    const float halfWidth = load<float>(team + kLaneWidths + 4 * static_cast<uint32_t>(static_cast<int32_t>(side))) *
                            kHalfWindow;
    store<float>(frame[kLocalWindowZ], halfWidth);
    store<float>(frame[kLocalWindowZ + 4], -halfWidth);
    const float goalX = load<float>(team + kGoalLine) * kGoalLineScale;

    for (int32_t end = 0; end < kEnds; ++end) {
        const uint32_t offset = 4 * static_cast<uint32_t>(end);
        const uint32_t windowX = frame[kLocalWindowX + offset], windowZ = frame[kLocalWindowZ + offset];
        const uint32_t clippedX = frame[kLocalClippedX + offset], clippedZ = frame[kLocalClippedZ + offset];
        store<float>(windowX, goalX);
        const float dz = aimZ - load<float>(windowZ);
        const uint32_t routine = load<uint32_t>(context.address);  // the context's direction routine (dx, dz)
        const uint32_t reference = load<uint32_t>(ctx.world() + kWorldReference);
        const float dx = load<float>(reference + 8) - load<float>(windowX);
        const uint16_t heading = static_cast<uint16_t>(call_game<int32_t>(routine, dx, dz));
        const float cosine = math::fsca_sin_cos(heading).cos;
        store<float>(windowZ, 0.5f * cosine + load<float>(windowZ));

        const auto keep_end = [&] {
            store<uint32_t>(clippedZ, load<uint32_t>(windowZ));
            store<uint32_t>(clippedX, load<uint32_t>(windowX));
        };
        if (free) {
            keep_end();
        } else if (call_game<int32_t>(kSegmentIntersection, clippedX, clippedZ, fromX, fromZ, load<float>(windowX),
                                      load<float>(windowZ), lineX, kLineHalfWidth, lineX, -kLineHalfWidth) == 0) {
            keep_end();
        }
    }

    store<uint32_t>(outZ0, load<uint32_t>(frame[kLocalClippedZ]));
    store<uint32_t>(outX0, load<uint32_t>(frame[kLocalClippedX]));
    store<uint32_t>(outZ1, load<uint32_t>(frame[kLocalClippedZ + 4]));
    store<uint32_t>(outX1, load<uint32_t>(frame[kLocalClippedX + 4]));
    return free ? 1 : 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C103EA4, team_target_window, game::player::team_target_window)
