// State 13 of the camera (camera_dispatch_state): following the ball from a point half a unit away from it.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "camera/camera_record.h"
#include "guest.h"
#include "match/functions.h"
#include "player/context.h"
#include "player/fields.h"
#include "player/zones/planar.h"

namespace vs2::game::camera {

using player::MatchContext;
using player::context_word;
using player::kCtxClock;
using player::kTinySquare;

// camera_ball_close_up_step @0C07871A: when the ball is off the pitch (|x| > 58.5 or |z| > 36), the world's event
// ring starts again at the ball's position clamped to the pitch, 0.11408 high (match_ring_begin_at_point). Then the
// camera's aim point (+24..+32) becomes the ball's position, and its eye (+0..+8) moves toward the point half a unit
// from the aim point on the eye's side: point = (n * point + that point) / (n + 1), n being the clock record's
// smoothing word (+32; the original reads it again for each axis, the divisor only once). The direction comes from
// the reciprocal square root (fsrra) of the squared distance, 0 below the tiny square.
void ball_close_up_step(camera::CameraRecord& cam, ContextPointer context) {
    constexpr uint32_t kWorldBall = 14488;         // world: pointer to the ball's current sample (x, y, z at +8)
    constexpr uint32_t kSampleX = 8, kSampleY = 12, kSampleZ = 16;
    constexpr uint32_t kClockSmoothing = 32;       // clock record: s32
    constexpr float kHalfLength = 58.5f, kHalfWidth = 36.0f;
    constexpr float kRingHeight = 0x1.d3458cp-4f;  // 0.11408 (0x3DE9A2C6)
    constexpr float kDistance = 0.5f;

    const auto world = [&] { return MatchContext(context).world(); };
    const auto ball = [&](uint32_t field) { return load<float>(load<uint32_t>(world() + kWorldBall) + field); };

    if (ball(kSampleX) > kHalfLength || -kHalfLength > ball(kSampleX) || ball(kSampleZ) > kHalfWidth ||
        -kHalfWidth > ball(kSampleZ)) {
        const float z = -kHalfWidth > ball(kSampleZ)  ? -kHalfWidth
                        : ball(kSampleZ) > kHalfWidth ? kHalfWidth
                                                      : ball(kSampleZ);
        const float x = -kHalfLength > ball(kSampleX)  ? -kHalfLength
                        : ball(kSampleX) > kHalfLength ? kHalfLength
                                                       : ball(kSampleX);
        call::match_ring_begin_at_point(world(), x, kRingHeight, z);
    }

    cam.lookAt.x = ball(kSampleX);
    cam.lookAt.y = ball(kSampleY);
    cam.lookAt.z = ball(kSampleZ);
    const float dx = cam.eye.x - cam.lookAt.x;
    const float dy = cam.eye.y - cam.lookAt.y;
    const float dz = cam.eye.z - cam.lookAt.z;
    const float squared = dz * dz + (dx * dx + dy * dy);
    const float inverseLength = kTinySquare > squared ? 0.0f : 1.0f / std::sqrt(squared);
    const float step = inverseLength * kDistance;
    const float awayX = step * (cam.eye.x - cam.lookAt.x) + cam.lookAt.x;
    const float awayY = step * (cam.eye.y - cam.lookAt.y) + cam.lookAt.y;
    const float awayZ = step * (cam.eye.z - cam.lookAt.z) + cam.lookAt.z;

    const auto smoothing = [&] {
        return static_cast<float>(load<int32_t>(context_word(context, kCtxClock) + kClockSmoothing));
    };
    const float divisor = smoothing() + 1.0f;
    cam.eye.x = (smoothing() * cam.eye.x + awayX) / divisor;
    cam.eye.y = (smoothing() * cam.eye.y + awayY) / divisor;
    cam.eye.z = (smoothing() * cam.eye.z + awayZ) / divisor;
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C07871A, camera_ball_close_up_step, game::camera::ball_close_up_step)
