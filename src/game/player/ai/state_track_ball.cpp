// Player object state 13 (player_dispatch_state): following the ball from a point half a unit away from it.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/context.h"
#include "player/fields.h"
#include "player/zones/planar.h"

namespace vs2::game::player {

// player_state_13_track_ball @0C07871A: when the ball is off the pitch (|x| > 58.5 or |z| > 36), the world's event
// ring starts again at the ball's position clamped to the pitch, 0.11408 high (match_ring_begin_at_point). Then the
// object's target (+24..+32) becomes the ball's position, and its point (+0..+8) moves toward the point half a unit
// from the target on the object's side: point = (n * point + that point) / (n + 1), n being the clock record's
// smoothing word (+32; the original reads it again for each axis, the divisor only once). The direction comes from
// the reciprocal square root (fsrra) of the squared distance, 0 below the tiny square.
void state_13_track_ball(uint32_t object, ContextPointer context) {
    constexpr uint32_t kRingBegin = 0x0C070C16;    // match_ring_begin_at_point(world, x, y, z)
    constexpr uint32_t kWorldBall = 14488;         // world: pointer to the ball's current sample (x, y, z at +8)
    constexpr uint32_t kSampleX = 8, kSampleY = 12, kSampleZ = 16;
    constexpr uint32_t kPointX = 0, kPointY = 4, kPointZ = 8;      // object: floats
    constexpr uint32_t kTargetX = 24, kTargetY = 28, kTargetZ = 32;
    constexpr uint32_t kClockSmoothing = 32;       // clock record: s32
    constexpr float kHalfLength = 58.5f, kHalfWidth = 36.0f;
    constexpr float kRingHeight = 0x1.d3458cp-4f;  // 0.11408 (0x3DE9A2C6)
    constexpr float kDistance = 0.5f;

    GuestFrame frame(24);   // r13, pr and 16 bytes of locals
    const auto world = [&] { return MatchContext(context).world(); };
    const auto ball = [&](uint32_t field) { return load<float>(load<uint32_t>(world() + kWorldBall) + field); };
    const auto field = [object](uint32_t offset) { return load<float>(object + offset); };

    if (ball(kSampleX) > kHalfLength || -kHalfLength > ball(kSampleX) || ball(kSampleZ) > kHalfWidth ||
        -kHalfWidth > ball(kSampleZ)) {
        const float z = -kHalfWidth > ball(kSampleZ)  ? -kHalfWidth
                        : ball(kSampleZ) > kHalfWidth ? kHalfWidth
                                                      : ball(kSampleZ);
        const float x = -kHalfLength > ball(kSampleX)  ? -kHalfLength
                        : ball(kSampleX) > kHalfLength ? kHalfLength
                                                       : ball(kSampleX);
        call_game(kRingBegin, world(), x, kRingHeight, z);
    }

    store<float>(object + kTargetX, ball(kSampleX));
    store<float>(object + kTargetY, ball(kSampleY));
    store<float>(object + kTargetZ, ball(kSampleZ));
    const float dx = field(kPointX) - field(kTargetX);
    const float dy = field(kPointY) - field(kTargetY);
    const float dz = field(kPointZ) - field(kTargetZ);
    const float squared = dz * dz + (dx * dx + dy * dy);
    const float inverseLength = kTinySquare > squared ? 0.0f : 1.0f / std::sqrt(squared);
    const float step = inverseLength * kDistance;
    const float awayX = step * (field(kPointX) - field(kTargetX)) + field(kTargetX);
    const float awayY = step * (field(kPointY) - field(kTargetY)) + field(kTargetY);
    const float awayZ = step * (field(kPointZ) - field(kTargetZ)) + field(kTargetZ);

    const auto smoothing = [&] {
        return static_cast<float>(load<int32_t>(context_word(context, kCtxClock) + kClockSmoothing));
    };
    const float divisor = smoothing() + 1.0f;
    const float pointX = field(kPointX);
    store<float>(object + kPointX, (smoothing() * pointX + awayX) / divisor);
    store<float>(object + kPointY, (smoothing() * field(kPointY) + awayY) / divisor);
    store<float>(object + kPointZ, (smoothing() * field(kPointZ) + awayZ) / divisor);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07871A, player_state_13_track_ball, game::player::state_13_track_ball)
