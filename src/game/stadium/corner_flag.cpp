// The moving object's collision with a corner flag pole.
//
// match_step_moving_object (match/ball_step.cpp) calls this every step with the pole of
// the quarter of the pitch the object is in: (+-52.47, +-33.97), the corners
// of the 105 x 68 pitch. The pole is a vertical cylinder whose radius (0.144,
// presumably the pole plus the ball's radius) and height (1.394) are
// constants here. When the step from the previous position (+0x20) to the
// current one (+0x2C) passes through the pole, the object is put back on the
// pole's surface, slightly outside (x 1.1), and its planar velocity (speed at
// +0x50, heading at +0x4C) is reflected: the normal component scaled by
// -0.06, the tangential one by 0.64.
//
// Directions come from the current object's first method (r14's vtable
// entry 0), called as (x, z) -> 16-bit angle, as in the other movers.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::stadium {
namespace {

class MovingObject : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t previous_address(uint32_t axis) const { return at(0x20 + 4 * axis); }
    uint32_t current_address(uint32_t axis) const { return at(0x2C + 4 * axis); }
    float previous(uint32_t axis) const { return load<float>(previous_address(axis)); }
    float current(uint32_t axis) const { return load<float>(current_address(axis)); }
    uint32_t end_index() const { return load<uint32_t>(at(0x08)); }   // the event ring's end index
    uint32_t heading_address() const { return at(0x4C); }    // u16 angle in a word
    uint32_t speed_address() const { return at(0x50); }      // float
    uint32_t bounce_sequence_address() const { return at(0x3998); }
    uint32_t pole_angle_address() const { return at(0x3C7C); }   // s16
};

constexpr uint32_t kX = 0, kY = 1, kZ = 2;

constexpr float kRadius = 0x1.271368p-3f;           // 0.14408 (0x3E1389B4)
constexpr float kNegativeRadius = -0x1.271368p-3f;   // stored separately, the same magnitude
constexpr float kRadiusSquared = 0x1.541DBAp-6f;     // 0.020759 (0x3CAA0EDD)
constexpr float kPoleHeight = 0x1.64E26Cp+0f;        // 1.39408 (0x3FB27136)
constexpr float kPushOut = 0x1.199998p+0f;           // 1.1 (0x3F8CCCCC)
constexpr float kNormalFactor = -0x1.EB851Ap-5f;     // -0.06 (0xBD75C28D)
constexpr float kTangentFactor = 0x1.47AE10p-1f;     // 0.64 (0x3F23D708)
constexpr float kMinSquaredLength = 0x1.AD7F28p-24f; // ~1e-7 (0x33D6BF94)
constexpr float kNegativeZero = -0.0f;

// A point rotated by -angle into the frame where the step runs along +x:
// x' = cos * x + z * sin, z' = z * cos - x * sin (sin/cos of -angle, from
// fsca; the sum as the original's fmac).
struct Rotated {
    float x, z;
};
Rotated rotate(float x, float z, math::SineCosine sc) {
    const float zSin = z * sc.sin;
    const float rotatedX = sc.cos * x + zSin;
    const float xSin = x * sc.sin;
    return {rotatedX, z * sc.cos - xSin};
}

}  // namespace

// stadium_corner_flag_bounce: see the file comment.
void corner_flag_bounce(ContextPointer context, uint32_t objectAddress, float poleX, float poleZ) {
    const MovingObject object(objectAddress);
    const auto direction = [&](float x, float z) {
        return call_game<int32_t>(load<uint32_t>(context.address), context, x, z);
    };
    // A saved register, fr12..fr15, pr and 72 bytes of locals.
    GuestFrame frame(96);

    // Quick rejection: the step's span along x, then along z, widened by the
    // radius, must reach the pole (tested in the original's order).
    const auto misses = [&](uint32_t axis, float pole) {
        if (!(object.current(axis) + kNegativeRadius > pole) && !(pole > object.previous(axis) + kRadius)) {
            return false;
        }
        if (pole > object.current(axis) + kRadius) return true;
        return object.previous(axis) + kNegativeRadius > pole;
    };
    if (misses(kX, poleX) || misses(kZ, poleZ)) return;
    if (object.current(kY) > kPoleHeight && object.previous(kY) > kPoleHeight) return;

    // Both positions relative to the pole, in the frame of the step.
    const int32_t stepAngle = static_cast<int16_t>(direction(object.current(kX) - object.previous(kX),
                                                             object.current(kZ) - object.previous(kZ)));
    const uint32_t angle = static_cast<uint32_t>(stepAngle) & 0xFFFF;
    const math::SineCosine back = math::fsca_sin_cos(0u - angle);
    // (Only the current position's z is used; the original computes x too.)
    const Rotated current = rotate(object.current(kX) - poleX, object.current(kZ) - poleZ, back);
    const Rotated previous = rotate(object.previous(kX) - poleX, object.previous(kZ) - poleZ, back);

    // Where the step's line enters the circle: z = -sqrt(r^2 - x^2).
    const float squaredX = previous.x * previous.x;
    const float entry = -(kMinSquaredLength > -squaredX + kRadiusSquared ? 0.0f
                                                                          : std::sqrt(kRadiusSquared - squaredX));
    if (!(kRadius > std::fabs(previous.x))) return;
    if (current.z > entry || entry > previous.z) {
        if (previous.z > entry) return;
        if (entry > current.z) return;
    }

    // The entry point, rotated back and pushed out by 1.1.
    const math::SineCosine forward = math::fsca_sin_cos(angle);
    const float xCos = previous.x * forward.cos;
    const float hitX = kPushOut * xCos + entry * forward.sin * kPushOut + poleX;
    const float hitZ = entry * forward.cos * kPushOut - previous.x * forward.sin * kPushOut + poleZ;

    // The height there, interpolated along the step's major axis.
    const float dx = object.current(kX) - object.previous(kX);
    const float dy = object.current(kY) - object.previous(kY);
    const float dz = object.current(kZ) - object.previous(kZ);
    float rise;
    float major;
    if (std::fabs(dz) > std::fabs(dx)) {
        rise = dy * std::fabs(hitZ - object.previous(kZ));
        major = dz;
    } else {
        rise = dy * std::fabs(hitX - object.previous(kX));
        major = dx;
    }
    rise = rise / std::fabs(major);
    const float hitY = object.previous(kY) + rise;

    // Reflect the velocity about the normal at the hit point.
    const int32_t normalAngle = static_cast<int16_t>(direction(poleX - hitX, poleZ - hitZ));
    const uint32_t normal = static_cast<uint32_t>(normalAngle) & 0xFFFF;
    const float speed = load<float>(object.speed_address());
    const math::SineCosine heading = math::fsca_sin_cos(load<uint32_t>(object.heading_address()));
    const float velocityS = heading.sin * speed;
    const float velocityC = heading.cos * speed;
    const math::SineCosine toNormal = math::fsca_sin_cos(0u - normal);
    const float cSin = velocityC * toNormal.sin;
    const float along = toNormal.cos * velocityS + cSin;
    const float sSin = velocityS * toNormal.sin;
    const float across = velocityC * toNormal.cos - sSin;
    const float scaledAcross = across * kNormalFactor;
    const float scaledAlong = along * kTangentFactor;
    const math::SineCosine fromNormal = math::fsca_sin_cos(normal);
    const float acrossSin = scaledAcross * fromNormal.sin;
    const float newS = fromNormal.cos * scaledAlong + acrossSin;
    const float alongSin = scaledAlong * fromNormal.sin;
    const float newC = scaledAcross * fromNormal.cos - alongSin;

    const float squaredS = newS * newS;
    const float squaredSpeed = newC * newC + squaredS;
    store<float>(object.speed_address(), kMinSquaredLength > squaredSpeed ? 0.0f : std::sqrt(squaredSpeed));
    const int32_t newHeading = static_cast<int16_t>(direction(newS + kNegativeZero, newC + kNegativeZero));
    store<uint32_t>(object.heading_address(), static_cast<uint32_t>(newHeading) & 0xFFFF);

    store<float>(object.current_address(kY), hitY);
    store<float>(object.current_address(kZ), hitZ);
    store<float>(object.current_address(kX), hitX);
    store<uint32_t>(object.bounce_sequence_address(), object.end_index());
    const int32_t poleAngle = direction(object.current(kX) - poleX, object.current(kZ) - poleZ);
    store<int16_t>(object.pole_angle_address(), static_cast<int16_t>(poleAngle));
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C074C94, stadium_corner_flag_bounce, game::stadium::corner_flag_bounce)
