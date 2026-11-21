// A point at a distance along an angle from a base point, pushed further out when the player sees it at a narrow angle
// from the direction of its team's reference point.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/fields.h"

namespace vs2::game::player {

// Writes base + radius along `angle` to (*out_x, *out_z) (math_polar_offset16). Then, with `turn` the absolute
// difference between the directions from that point to the team's reference point (+0x2E8, +0x2EC) and to the player:
// when it is below a quarter turn, the length half the point's distance to the player / |cos(turn)| (kept within
// 0..105) replaces the radius if it is larger, and the point is written again with it.
void player_polar_point_extended(uint32_t player, uint32_t angle, uint32_t out_x, uint32_t out_z, float base_x,
                                 float base_z, float radius, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 48;  // r10..r13, fr13..fr15, pr and four local words
    constexpr uint32_t kPolarOffset = 0x0C0E4EF8;  // math_polar_offset16(angle, &x, &z, base x, base z, radius)
    constexpr uint32_t kPlayerSide = 0x0E;         // s8
    constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;
    constexpr uint32_t kTeamPointX = 0x2E8, kTeamPointZ = 0x2EC;
    constexpr uint32_t kQuarterTurn = 16383;
    constexpr uint32_t kCoincidentSquaredBits = 0x33D6BF94;  // 1e-7
    constexpr float kMaxLength = 105.0f;

    const GuestFrame frame(kFrameBytes);
    const uint32_t team = MatchContext(context).team(load<int8_t>(player + kPlayerSide));
    store<uint32_t>(frame[4], angle);  // kept in the frame across the calls
    call_game<void>(kPolarOffset, angle, out_x, out_z, base_x, base_z, radius);

    const uint32_t angle_routine = load<uint32_t>(context.address);
    const float toTeamZ = load<float>(team + kTeamPointZ) - load<float>(out_z);
    const float toTeamX = load<float>(team + kTeamPointX) - load<float>(out_x);
    const uint32_t toTeam = static_cast<uint16_t>(call_game<int32_t>(angle_routine, toTeamX, toTeamZ));
    const float toPlayerZ = load<float>(player + kPlayerZ) - load<float>(out_z);
    const float toPlayerX = load<float>(player + kPlayerX) - load<float>(out_x);
    const uint32_t toPlayer =
        static_cast<uint16_t>(call_game<int32_t>(load<uint32_t>(context.address), toPlayerX, toPlayerZ));
    const int32_t difference = static_cast<int16_t>(toTeam - toPlayer);
    const uint32_t turn = static_cast<uint32_t>(difference >= 0 ? difference : -difference) & 0xFFFF;
    if (turn >= kQuarterTurn) return;

    const float cosine = math::fsca_sin_cos(turn).cos;
    const float dz = load<float>(player + kPlayerZ) - load<float>(out_z);
    const float dx = load<float>(player + kPlayerX) - load<float>(out_x);
    const float dzSquared = dz * dz;
    const float squared = dx * dx + dzSquared;
    const float distance = float_from_bits(kCoincidentSquaredBits) > squared ? 0.0f : std::sqrt(squared);
    const float wanted = distance * 0.5f / std::fabs(cosine);
    float length;
    if (0.0f > wanted) {
        length = 0.0f;
    } else {
        length = wanted > kMaxLength ? kMaxLength : wanted;
    }
    if (length > radius) call_game<void>(kPolarOffset, load<uint32_t>(frame[4]), out_x, out_z, base_x, base_z, length);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E4F38, player_polar_point_extended, game::player::player_polar_point_extended)
