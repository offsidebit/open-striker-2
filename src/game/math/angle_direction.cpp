// The unit direction of two binary angles (65536 per turn): `pitch` tilts it out of the plane, `yaw` turns it in
// the plane.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::math {

// math_sincos_angle: writes sin(pitch) to *up, sin(yaw) * cos(pitch) to *side and cos(yaw) * cos(pitch) to
// *forward, in that order. Both angles are taken as 16 bits.
void angles_to_direction(uint32_t pitch, uint32_t yaw, uint32_t side, uint32_t up, uint32_t forward) {
    constexpr uint32_t kAngleMask = 0xFFFF;
    const SineCosine tilt = fsca_sin_cos(pitch & kAngleMask);
    const SineCosine turn = fsca_sin_cos(yaw & kAngleMask);
    store<float>(up, tilt.sin);
    store<float>(side, turn.sin * tilt.cos);
    store<float>(forward, turn.cos * tilt.cos);
}

}  // namespace vs2::game::math

VS2_GAME_FUNCTION(0x0C0906B8, math_sincos_angle, game::math::angles_to_direction)
