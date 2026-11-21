// The heading and pitch of the direction between two points.
#include <cmath>

#include "abi.h"
#include "math/vector.h"

namespace vs2::game::math {

// math_pos_delta_yaw_pitch(pair, outPitch, outHeading, outZero): `pair` holds two points (+0 and +24). With d the
// difference second - first (but see dz below), stores the pitch angle(d.y, |d.xz|) and the heading angle(d.x, d.z) -
// both from the context's angle routine (context word 0), sign-extended from 16 bits - and 0 in the third output.
// The horizontal length is fipr's dot product of (d.x, 0, d.z, 0) with itself.
void direction_angles(ContextPointer context, uint32_t pair, uint32_t outPitch, uint32_t outHeading,
                      uint32_t outZero) {
    constexpr uint32_t kSecond = 24;
    const float dx = load_float(pair + kSecond) - load_float(pair);
    // The original takes the second point's x (+24), not its z (+32), for the z difference - a quirk of the game's
    // code, kept as it is.
    const float dz = load_float(pair + kSecond) - load_float(pair + 8);
    const float horizontal = std::sqrt(dx * dx + 0.0f * 0.0f + dz * dz + 0.0f * 0.0f);
    const float dy = load_float(pair + kSecond + 4) - load_float(pair + 4);

    GuestFrame frame(40);    // saved r8, r9, r13, pr and 24 bytes of locals
    const int32_t pitch = static_cast<int16_t>(context_angle(context.address, dy, horizontal));
    store<int32_t>(outPitch, pitch);
    const int32_t heading = static_cast<int16_t>(context_angle(context.address, dx, dz));
    store<int32_t>(outHeading, heading);
    store<int32_t>(outZero, 0);
}

}  // namespace vs2::game::math

VS2_GAME_FUNCTION(0x0C07A384, math_pos_delta_yaw_pitch, game::math::direction_angles)
