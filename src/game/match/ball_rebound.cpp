// Ball rebound off the walls of a collision box (the board zones of board_zones.cpp call it with the boards'
// half width, height and depth). The ball's step from last frame's position to this frame's is reflected, damped
// by the wall kind's restitution, off the back plane at z = -(depth - r) and off the side planes at
// x = +-(half width - r), r being the ball radius; while the context's mode byte is 2 the side planes are tilted
// by +-3568/65536 of a turn. A rebound recomputes the ball's speeds and heading and, when nobody touched the ball
// last, records the wall as the last touch.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::match {
namespace {

class Ball : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t tag() const { return load<uint32_t>(at(8)); }               // recorded as the last toucher
    float previous_x() const { return load<float>(at(32)); }             // last frame's position
    float previous_y() const { return load<float>(at(36)); }
    float previous_z() const { return load<float>(at(40)); }
    float x() const { return load<float>(at(44)); }                      // this frame's position
    float y() const { return load<float>(at(48)); }
    float z() const { return load<float>(at(52)); }
    void set_position(float x, float y, float z) const {
        store<float>(at(44), x);
        store<float>(at(48), y);
        store<float>(at(52), z);
    }
    void set_vertical_speed(float v) const { store<float>(at(84), v); }  // per second
    void set_ground_speed(float v) const { store<float>(at(80), v); }    // per second
    void set_heading(uint32_t v) const { store<uint32_t>(at(76), v); }   // 16-bit angle in a word
    int32_t last_toucher() const { return load<int32_t>(at(14740)); }   // -2: none
    void set_last_toucher(uint32_t v) const { store<uint32_t>(at(14740), v); }
    void set_touch_kind(uint32_t v) const { store<uint32_t>(at(15488), v); }
};

constexpr int32_t kNoToucher = -2;
constexpr uint32_t kKindFlagA = 3, kKindFlagB = 4;      // wall kinds that also set the touch kind word to 1
constexpr uint32_t kKindBouncy = 1;
constexpr float kRestitutionBouncy = 0x1.333332p-2f;   // 0.29999998 (0x3E999999)
constexpr float kRestitutionDull = 0.01f;              // 0x3C23D70A
constexpr float kBallRadius = 0x1.d3458cp-4f;          // 0.11408 (0x3DE9A2C6)
constexpr float kNegativeZero = -0.0f;                 // the original adds it to the angle routine's arguments
constexpr float kFramesPerSecond = 60.0f;
constexpr float kMinSquaredSpeed = 0x1.ad7f28p-24f;    // 1e-7 as the game stores it (0x33D6BF94)

constexpr uint32_t kCtxAngleRoutine = 0;  // angle(dx, dz) -> 16-bit heading
constexpr uint32_t kCtxModeByte = 32;     // word: address of the mode byte
constexpr uint8_t kModeTilted = 2, kModeRotated = 1;
constexpr int32_t kSideTilt = 3568;       // binary angle (65536 per turn)

uint8_t context_mode(uint32_t context) { return load<uint8_t>(load<uint32_t>(context + kCtxModeByte)); }

// The damped step component, its sign chosen by the side of the wall the ball is on and the step's direction.
float rebound(float position, float step, float restitution) {
    const float damped = step * restitution;
    if (0.0f > position) return 0.0f > step ? -damped : damped;
    return 0.0f > step ? damped : -damped;
}

// Re-places the ball at last frame's position plus the bounced step and updates its speeds and heading.
void commit_step(const Ball& ball, uint32_t context, uint32_t kind, float dx, float dy, float dz) {
    ball.set_position(ball.previous_x() + dx, ball.previous_y() + dy, ball.previous_z() + dz);
    ball.set_vertical_speed(dy * kFramesPerSecond);
    const float squared = dx * dx + dz * dz;
    const float ground = kMinSquaredSpeed > squared ? 0.0f : std::sqrt(squared);
    ball.set_ground_speed(ground * kFramesPerSecond);
    const uint32_t angle_routine = load<uint32_t>(context + kCtxAngleRoutine);
    const int32_t heading = call_game<int32_t>(angle_routine, dx + kNegativeZero, dz + kNegativeZero);
    ball.set_heading(static_cast<uint16_t>(static_cast<int16_t>(heading)));
    if (ball.last_toucher() == kNoToucher) {
        ball.set_last_toucher(ball.tag());
        ball.set_touch_kind(kind);
    }
}

// (x, y) rotated by the fsca angle: x' = cos * x + y * sin, y' = cos * y - x * sin.
struct Planar {
    float x, y;
};
Planar rotate(float x, float y, math::SineCosine angle) {
    return {angle.cos * x + y * angle.sin, angle.cos * y - x * angle.sin};
}

}  // namespace

void ball_rebound_box(uint32_t ball_address, uint32_t kind_argument, float half_width, float height, float depth,
                      ContextPointer context) {
    GuestFrame frame(88);  // three saved registers, fr12-fr15, the return address and 56 bytes of locals
    const Ball ball(ball_address);
    const uint32_t kind = kind_argument & 0xFF;
    if (kind == kKindFlagB || kind == kKindFlagA) ball.set_touch_kind(1);
    const float restitution_of_kind = kind == kKindBouncy ? kRestitutionBouncy : kRestitutionDull;

    // Back plane.
    const float back_limit = kBallRadius - depth;
    if (!(ball.y() > height) && back_limit > ball.z()) {
        const float restitution = restitution_of_kind;
        const float dx = ball.x() - ball.previous_x();
        const float dy = ball.y() - ball.previous_y();
        const float z = ball.z();
        const float dz = rebound(z, z - ball.previous_z(), restitution);
        commit_step(ball, context.address, kind, dx, dy, dz);
    }

    // Side planes: the plane on the ball's side, tested in the tilted frame while the mode is 2.
    const float edge = 0.0f > ball.x() ? kBallRadius - half_width : half_width + -kBallRadius;
    int32_t tilt = 0;
    float x, previous_x, y, previous_y;
    if (context_mode(context.address) == kModeTilted) {
        tilt = 0.0f > ball.x() ? kSideTilt : -kSideTilt;
        const math::SineCosine angle = math::fsca_sin_cos(static_cast<uint32_t>(tilt) & 0xFFFF);
        const Planar now = rotate(ball.x() - edge, ball.y(), angle);
        const Planar before = rotate(ball.previous_x() - edge, ball.previous_y(), angle);
        x = now.x + edge;
        y = now.y;
        previous_x = before.x + edge;
        previous_y = before.y;
    } else {
        x = ball.x();
        previous_x = ball.previous_x();
        y = ball.y();
        previous_y = ball.previous_y();
    }
    if (y > height) return;
    if (std::fabs(ball.z()) > depth) return;
    if (!(std::fabs(x) > std::fabs(edge))) return;

    float dy = y - previous_y;
    const float dz = ball.z() - ball.previous_z();
    float dx = rebound(ball.x(), x - previous_x, restitution_of_kind);
    const uint8_t mode = context_mode(context.address);
    if (mode == kModeTilted || mode == kModeRotated) {
        // Back to the untilted frame (the angle is 0 unless the first mode test chose a tilt).
        const uint32_t untilt = (0u - (static_cast<uint32_t>(tilt) & 0xFFFF)) & 0xFFFF;
        const Planar step = rotate(dx, dy, math::fsca_sin_cos(untilt));
        dx = step.x;
        dy = step.y;
    }
    commit_step(ball, context.address, kind, dx, dy, dz);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0735BC, ball_rebound_box, game::match::ball_rebound_box)
