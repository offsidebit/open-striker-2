// Finding the player of a side nearest to a lane.
#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/context.h"

namespace vs2::game::player {

// player_nearest_in_lane(side, firstOffset, x0, z0, x1, z1, minDistance, maxOffset): the lane runs from (x0, z0)
// toward (x1, z1). Among the side's players from team index +4 plus `firstOffset` to +44 (the player-table indices
// of its team record), a player qualifies when its distance d from the start is at least minDistance and at most
// the lane length, its direction lies within a quarter turn of the lane's, and its sideways offset
// (d * sin(angle))^2 - computed as (d^2 * sin) * sin - is at most maxOffset^2; the one with the smallest offset wins.
// Returns its index, or -2 (also when the lane is shorter than minDistance). The directions come from the
// context's angle routine, which is called twice per candidate as in the original.
int32_t nearest_in_lane(ContextPointer context, int32_t side, int32_t firstOffset, float x0, float z0, float x1,
                        float z1, float minDistance, float maxOffset) {
    constexpr int32_t kNone = -2;
    constexpr float kFar = 1000000.0f;
    constexpr uint32_t kTeamFirst = 4, kTeamLast = 44;
    constexpr uint32_t kX = 1136, kZ = 1144;
    constexpr uint32_t kQuarterTurn = 16383;

    const float minSquared = minDistance * minDistance;
    const float maxOffsetSquared = maxOffset * maxOffset;
    const int8_t first = static_cast<int8_t>(firstOffset);
    const uint32_t team = context_word(context, kCtxTeams + 4 * static_cast<uint32_t>(static_cast<int8_t>(side)));
    float best = kFar;
    const float laneDx = x0 - x1, laneDz = z0 - z1;
    const float laneSquared = laneDx * laneDx + laneDz * laneDz + 0.0f * 0.0f + 0.0f * 0.0f;
    if (!(laneSquared > minSquared)) return kNone;

    GuestFrame frame(68);    // saved r9..r13, fr12..fr15, pr and 28 bytes of locals
    const auto angle_of = [&](float y, float x) {
        return static_cast<int16_t>(context_angle(context.address, y, x));
    };
    int32_t found = kNone;
    const uint16_t laneHeading = static_cast<uint16_t>(angle_of(x1 - x0, z1 - z0));
    for (int32_t i = first + load<int32_t>(team + kTeamFirst); !(i > load<int32_t>(team + kTeamLast)); ++i) {
        const uint32_t other = context_word(context, kCtxPlayers + 4 * static_cast<uint32_t>(i));
        const float dx = x0 - load<float>(other + kX);
        const float dz = z0 - load<float>(other + kZ);
        const float squared = dx * dx + dz * dz;
        if (squared > laneSquared) continue;
        if (minSquared > squared) continue;

        const auto relative = [&] {
            return static_cast<int16_t>(angle_of(load<float>(other + kX) - x0, load<float>(other + kZ) - z0) -
                                        laneHeading);
        };
        int32_t turn;
        if (relative() >= 0)
            turn = relative();
        else
            turn = -relative();
        const uint32_t angle = static_cast<uint16_t>(turn);
        if (angle >= kQuarterTurn) continue;

        g_cpu.fpul = angle;
        const float sine = math::fsca_sin_cos(angle).sin;
        const float offset = squared * sine * sine;
        if (offset > maxOffsetSquared) continue;
        if (!(best > offset)) continue;
        found = i;
        best = offset;
    }
    return found;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E1936, player_nearest_in_lane, game::player::nearest_in_lane)
