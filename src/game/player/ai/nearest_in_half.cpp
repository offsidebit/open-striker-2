// The nearest outfield player of a side on the same half of the pitch as a point.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/context.h"

namespace vs2::game::player {

// team_nearest_outfield_in_half(side, outIndex, x, z): the side's players are the context's player-table entries
// side * 11 .. side * 11 + 10; entries +1 .. +10 that stand on the same side of x = 0 as the point (x > 0: not
// below 0; otherwise: not above 0) are measured by squared ground distance (fipr's dot product). The nearest one
// below 1000 stores its number byte (+12) in *outIndex (which starts as side * 11). Returns its distance (0 when
// the squared distance is below 1e-7).
float nearest_outfield_in_half(ContextPointer context, int32_t side, uint32_t outIndex, float x, float z) {
    constexpr int32_t kPlayersPerSide = 11;
    constexpr uint32_t kX = 1136, kZ = 1144, kNumber = 12;
    constexpr float kMinSquaredLength = 0x1.AD7F28p-24f;    // 1e-7 (0x33D6BF94)
    const int32_t base = side * kPlayersPerSide;
    store<int32_t>(outIndex, base);

    float best = 1000.0f;
    for (int32_t k = 1; k < kPlayersPerSide; ++k) {
        const uint32_t other = context_word(context, kCtxPlayers + 4 * static_cast<uint32_t>(base + k));
        const float otherX = load<float>(other + kX);
        if (x > 0.0f ? 0.0f > otherX : otherX > 0.0f) continue;
        const float dx = otherX - x, dz = load<float>(other + kZ) - z;
        const float squared = dx * dx + dz * dz + 0.0f * 0.0f + 0.0f * 0.0f;
        if (best > squared) {
            best = squared;
            store<int32_t>(outIndex, load<int8_t>(other + kNumber));
        }
    }
    return kMinSquaredLength > best ? 0.0f : std::sqrt(best);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A27E8, team_nearest_outfield_in_half, game::player::nearest_outfield_in_half)
