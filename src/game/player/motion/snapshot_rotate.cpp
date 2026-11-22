// Turning a player's saved pose snapshot with him: while a pose blend runs, the snapshot's seven points are turned
// about the vertical axis by the heading change and carried to the player's root, so the blend starts from where
// the player now faces.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {

namespace vu = gfx::vector_unit;

// The heading change is the player's word +48 minus +44 (binary angle, low 16 bits). The rotation is built in the
// vector unit's matrix (XMTRX), which is left as the original leaves it: identity, turned by the change about y,
// then moved by minus the first point's ground position (x first, then z). Each point p becomes XMTRX * p plus the
// root's ground position (+128, +136); its height is the transformed one. The change, as a float, is added to the
// angles at +492, +648 and +624.
void snapshot_rotate_to_heading(uint32_t player) {
    constexpr uint32_t kHeading = 44, kTargetHeading = 48;   // words: binary angles
    constexpr uint32_t kRootX = 128, kRootZ = 136;
    constexpr uint32_t kPoints = 404, kPointBytes = 12, kPointCount = 7;   // x, y, z floats
    constexpr uint32_t kAngles[] = {492, 648, 624};                        // floats, in the original's order

    vu::require_single_moves("player_snapshot_rotate_to_heading entered with FPSCR.SZ=1");
    const float rootZ = load<float>(player + kRootZ);
    const float rootX = load<float>(player + kRootX);
    const uint32_t change = load<uint32_t>(player + kTargetHeading) - load<uint32_t>(player + kHeading);
    const uint32_t angle = change & 0xFFFF;

    vu::load_identity();
    g_cpu.fpul = angle;
    const math::SineCosine turn = math::fsca_sin_cos(angle);
    vu::rotate_y(turn.sin, turn.cos);
    vu::translate(-load<float>(player + kPoints), 0.0f, 0.0f);
    vu::translate(0.0f, 0.0f, -load<float>(player + kPoints + 8));

    for (uint32_t i = 0; i < kPointCount; ++i) {
        const uint32_t point = player + kPoints + kPointBytes * i;
        const vu::Vec4 moved =
            vu::transform({load<float>(point), load<float>(point + 4), load<float>(point + 8), 1.0f});
        store<float>(point + 8, moved.z + rootZ);
        store<float>(point + 4, moved.y);
        store<float>(point, moved.x + rootX);
    }

    g_cpu.fpul = angle;
    const float changeValue = static_cast<float>(static_cast<int32_t>(angle));
    for (const uint32_t offset : kAngles) store<float>(player + offset, load<float>(player + offset) + changeValue);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0AA5B8, player_snapshot_rotate_to_heading, game::player::snapshot_rotate_to_heading)
