// Out-of-play detection for the ball: the step from last frame's position to this frame's is tested against the
// goal lines (x = +-52.614) and the touch lines (z = +-34.114). The first crossing found is recorded once, with
// the crossing point, while the ball is in play.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {
namespace {

class Ball : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t owner_tag() const { return load<uint32_t>(at(8)); }                 // copied into the record
    float previous(uint32_t axis) const { return load<float>(at(32 + 4 * axis)); }   // last frame (x, y, z)
    float current(uint32_t axis) const { return load<float>(at(44 + 4 * axis)); }    // this frame (x, y, z)
    uint32_t out_state_value() const { return load<uint32_t>(at(14516)); }   // becomes the out-of-play state

    // The out-of-play record: state (-2 while the ball is in play), the tag, and the crossing point.
    static constexpr uint32_t kOutKind = 14712, kOutTag = 14716, kOutPoint = 14720;
    static constexpr uint32_t kGoalSide = 14700;          // 0: the +x goal line, 1: the -x one
    static constexpr uint32_t kOverrideA = 15128, kOverrideB = 15132;   // let a wide/high crossing count as a goal
};

constexpr int32_t kInPlay = -2;
constexpr uint32_t kX = 0, kY = 1, kZ = 2;
constexpr float kGoalLineX = 52.6140785f;    // 0x425274D1
constexpr float kTouchLineZ = 34.1140785f;   // 0x420874D1
constexpr float kCrossbarHeight = 0x1.3851EAp+1f;   // 2.44 as the game stores it (0x401C28F5, one ulp below)
constexpr float kPostZ = 0x1.D47AE0p+1f;            // 3.66 as the game stores it (0x406A3D70, one ulp below)

// True when the step from `from` to `to` reaches the line at +limit or -limit, in the original's test order.
bool crosses(float from, float to, float limit) {
    if (limit > from && !(limit > to)) return true;
    if (!(from > -limit)) return false;
    return !(to > -limit);
}

void record_crossing(const Ball& ball, float x, float y, float z) {
    store<uint32_t>(ball.address() + Ball::kOutKind, ball.out_state_value());
    store<uint32_t>(ball.address() + Ball::kOutTag, ball.owner_tag());
    store<float>(ball.address() + Ball::kOutPoint, x);
    store<float>(ball.address() + Ball::kOutPoint + 4, y);
    store<float>(ball.address() + Ball::kOutPoint + 8, z);
}

}  // namespace

// While the ball is in play, finds where its last step left the pitch. A goal-line crossing is interpolated to the
// line (the step fraction clamped to [0, 1], NaN taken as 1); inside the goal mouth - under the bar and between the
// posts, or when the override words allow it - it also records which goal. A touch-line crossing is tested against
// the step's end, or against the interpolated point when the goal line was crossed too, and records the ball's
// current position.
void ball_check_out_of_play(uint32_t ballAddress) {
    constexpr uint32_t kIsNan = 0x0C072CC0;   // math_is_nan(f)
    constexpr uint32_t kFrameBytes = 48;      // saved r11-r13, fr14, fr15, pr and 24 bytes of locals
    const Ball ball(ballAddress);
    if (load<int32_t>(ballAddress + Ball::kOutKind) != kInPlay) return;

    const float stepX = ball.current(kX) - ball.previous(kX);
    const float stepY = ball.current(kY) - ball.previous(kY);
    const float stepZ = ball.current(kZ) - ball.previous(kZ);

    float endZ;   // z at the end of the tested step
    if (crosses(ball.previous(kX), ball.current(kX), kGoalLineX)) {
        const float lineX = ball.current(kX) > 0.0f ? kGoalLineX : -kGoalLineX;
        float t = (lineX - ball.previous(kX)) / stepX;
        if (t > 1.0f) {
            t = 1.0f;
        } else {
            GuestFrame frame(kFrameBytes);
            if (call_game<int32_t>(kIsNan, t) != 0) {
                t = 1.0f;
            } else if (0.0f > t) {
                t = 0.0f;
            }
        }
        const float y = t * stepY + ball.previous(kY);
        endZ = t * stepZ + ball.previous(kZ);
        record_crossing(ball, lineX, y, endZ);

        const bool insideMouth = !(y > kCrossbarHeight) && !(std::fabs(endZ) > kPostZ);
        if (insideMouth || (load<uint32_t>(ballAddress + Ball::kOverrideA) != 0 &&
                            load<uint32_t>(ballAddress + Ball::kOverrideB) == 1)) {
            store<uint32_t>(ballAddress + Ball::kGoalSide, lineX > 0.0f ? 0u : 1u);
        }
    } else {
        endZ = ball.current(kZ);
    }

    if (!crosses(ball.previous(kZ), endZ, kTouchLineZ)) return;
    record_crossing(ball, ball.current(kX), ball.current(kY), ball.current(kZ));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C07436C, ball_check_out_of_play, game::match::ball_check_out_of_play)
