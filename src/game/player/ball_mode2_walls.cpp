// Ball rebounds off the walls of stadium mode 2 (the mode in which ball_rebound_box tilts its side planes). Past
// the pitch (|x| > 52.5 or |z| > 34) the ball is tested against the walls of that stadium: three straight walls
// are collision boxes of ball_rebound_box, and one slanted wall segment behind each goal line, beside the goal, is
// handled here by rotating the ball's last step into the wall's frame, bouncing it there and rotating it back.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kReboundBox = 0x0C0735BC;  // ball_rebound_box(ball, kind; half width, height, depth); uses r14
constexpr uint32_t kWallKind = 1;             // wall kind handed to ball_rebound_box

class ReboundBall : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t tag() const { return load<uint32_t>(at(8)); }               // recorded as the last toucher
    float previous_x() const { return load<float>(at(32)); }             // last frame's position
    float previous_y() const { return load<float>(at(36)); }
    float previous_z() const { return load<float>(at(40)); }
    float x() const { return load<float>(at(44)); }                      // this frame's position
    float y() const { return load<float>(at(48)); }
    float z() const { return load<float>(at(52)); }
    void set_x(float v) const { store<float>(at(44), v); }
    void set_y(float v) const { store<float>(at(48), v); }
    void set_z(float v) const { store<float>(at(52), v); }
    void set_heading(uint32_t v) const { store<uint32_t>(at(76), v); }   // 16-bit angle in a word
    void set_ground_speed(float v) const { store<float>(at(80), v); }    // per second
    void set_vertical_speed(float v) const { store<float>(at(84), v); }  // per second
    int32_t last_toucher() const { return load<int32_t>(at(14740)); }   // -2: none
    void set_last_toucher(uint32_t v) const { store<uint32_t>(at(14740), v); }
    void set_touch_kind(uint32_t v) const { store<uint32_t>(at(15488), v); }
};

constexpr int32_t kNoToucher = -2;
constexpr uint32_t kSlantedWallTouchKind = 1;

// Where the walls are tested at all: beyond the pitch.
constexpr float kPitchHalfLength = 52.5f;
constexpr float kPitchHalfWidth = 34.0f;

// The straight walls (half width, height, depth of the ball_rebound_box call) and the ranges they cover.
constexpr float kWallHeight = 0x1.666666p+0f;          // 1.39999998 (0x3FB33333)
constexpr float kEndWallHalfWidth = 0x1.ef3332p+5f;    // 61.8999977 (0x42779999): far wall behind the goal
constexpr float kEndWallDepth = 7.0f;
constexpr float kNearEndHalfWidth = 0x1.d73332p+5f;    // 58.8999977 (0x426B9999): wall short of the end wall
constexpr float kNearEndDepth = 35.0f;
constexpr float kGoalSideLimit = 14.0f;                 // |z| below which the near-end wall is open
constexpr float kSideWallHalfWidth = 0x1.c73332p+5f;   // 56.8999977 (0x42639999): the side wall
constexpr float kSideWallDepth = 42.0f;
constexpr float kSideGapNear = 0x1.acccccp+2f;        // 6.69999981 (0x40D66666): side wall sections in |x| ...
constexpr float kSideGapFar = 0x1.fb3332p+4f;          // ... 6.7 .. 31.7 (0x41FD9999) ...
constexpr float kSideSecondFrom = 0x1.313332p+5f;      // ... and 38.15 (0x42189999) .. 56.9

// The slanted wall segment: its pivot (+-61.79, +-7, signs following the ball's quadrant), its yaw (+-4205) and the
// tilt of the mode-2 walls (+-3568), both binary angles of 65536 per turn.
constexpr float kPivotX = 0x1.ee498ep+5f;              // 61.7859154 (0x427724C7)
constexpr float kPivotZ = 7.0f;
constexpr uint32_t kWallYaw = 4205, kWallYawMirrored = 61331;  // 61331 = 65536 - 4205
constexpr int32_t kWallTilt = 3568;
constexpr float kSlantedWallHeight = 0x1.839abep+0f;  // 1.51407993 (0x3FC1CD5F)
constexpr float kRestitution = 0x1.333332p-2f;        // 0.29999998 (0x3E999999)
constexpr float kFramesPerSecond = 60.0f;
constexpr float kMinSquaredSpeed = 0x1.ad7f28p-24f;   // 1e-7 as the game stores it (0x33D6BF94)
constexpr float kNegativeZero = -0.0f;                // the original adds it to the angle routine's arguments

struct Planar {
    float u, v;
};

// (x, y) rotated by the fsca angle: u = cos * x + y * sin, v = cos * y - x * sin.
Planar rotate(float x, float y, math::SineCosine angle) {
    return {angle.cos * x + y * angle.sin, angle.cos * y - x * angle.sin};
}

// The damped step component, its sign chosen by the side of the wall the ball is on and the step's direction.
float rebound(float position, float step) {
    const float damped = step * kRestitution;
    if (0.0f > position) return 0.0f > step ? -damped : damped;
    return 0.0f > step ? damped : -damped;
}

// The slanted wall: the ball's position relative to the pivot, this frame's and last frame's, is turned by the
// wall's yaw (u across the wall, v along it) and u is turned again by the tilt against the height (the tilted
// heights are computed by the original but never used: it bounces with the plain heights). When the ball is on
// the far side of the wall (u with the sign of x) and not above it, the u step is reversed and damped, the step is
// turned back and the ball is re-placed at last frame's position plus that step, with new speeds and heading.
void rebound_off_slanted_wall(uint32_t ball_address, ContextPointer context) {
    const GuestFrame frame(96);  // r13, fr15, the return address and 84 bytes of locals
    const ReboundBall ball(ball_address);
    const float x = ball.x();
    const float pivotX = x > 0.0f ? kPivotX : -kPivotX;
    const float pivotZ = ball.z() > 0.0f ? kPivotZ : -kPivotZ;
    const int32_t tilt = x > 0.0f ? kWallTilt : -kWallTilt;
    uint32_t yaw;
    if (x > 0.0f) {
        yaw = 0.0f > ball.z() ? kWallYawMirrored : kWallYaw;
    } else {
        yaw = 0.0f > ball.z() ? kWallYaw : kWallYawMirrored;
    }
    const uint32_t yawAngle = yaw & 0xFFFF;
    const uint32_t tiltAngle = static_cast<uint32_t>(tilt) & 0xFFFF;
    const math::SineCosine yawTurn = math::fsca_sin_cos(yawAngle);
    const math::SineCosine tiltTurn = math::fsca_sin_cos(tiltAngle);

    const Planar now = rotate(ball.x() - pivotX, ball.z() - pivotZ, yawTurn);
    const float nowAcross = rotate(now.u, ball.y(), tiltTurn).u;
    const Planar before = rotate(ball.previous_x() - pivotX, ball.previous_z() - pivotZ, yawTurn);
    const float beforeAcross = rotate(before.u, ball.previous_y(), tiltTurn).u;
    const float height = ball.y();
    const float previousHeight = ball.previous_y();

    // The ball is past the wall when its across coordinate has the sign of its x (both tests re-read x).
    const bool pastWall = (ball.x() > 0.0f && nowAcross > 0.0f) || (0.0f > ball.x() && 0.0f > nowAcross);
    if (!pastWall) return;
    if (height > kSlantedWallHeight) return;

    const float acrossStep = nowAcross - beforeAcross;
    const float heightStep = height - previousHeight;
    const float alongStep = now.v - before.v;
    const float bounced = rebound(nowAcross, acrossStep);
    const Planar untilted = rotate(bounced, alongStep, math::fsca_sin_cos(0u - yawAngle));
    const Planar step = rotate(untilted.u, heightStep, math::fsca_sin_cos(0u - tiltAngle));
    const float dx = step.u, dy = step.v, dz = untilted.v;

    ball.set_x(ball.previous_x() + dx);
    ball.set_y(ball.previous_y() + dy);
    ball.set_z(ball.previous_z() + dz);
    ball.set_vertical_speed(dy * kFramesPerSecond);
    const float squared = dz * dz + dx * dx;
    const float ground = kMinSquaredSpeed > squared ? 0.0f : std::sqrt(squared);
    ball.set_ground_speed(ground * kFramesPerSecond);
    const int32_t heading = context_angle(context, dx + kNegativeZero, dz + kNegativeZero);
    ball.set_heading(static_cast<uint16_t>(static_cast<int16_t>(heading)));
    if (ball.last_toucher() == kNoToucher) {
        ball.set_last_toucher(ball.tag());
        ball.set_touch_kind(kSlantedWallTouchKind);
    }
}

}  // namespace

// ball_zone_mode2_rebound @0C075F54: the walls are tested in a fixed order on |x| and |z| (each test as the
// original makes it, so a NaN coordinate takes the same way): the end wall behind the goal line, the wall short of
// it (open where |z| < 14, where the slanted segment for 7 < |z| < 14 is), and the two sections of the side wall.
// The straight walls end in a tail jump to ball_rebound_box; the slanted segment runs here with its own frame,
// which the original opens only after popping its saved floats.
void ball_zone_mode2_rebound(uint32_t ball, ContextPointer context) {
    const float ax = std::fabs(load<float>(ball + 44));
    const float az = std::fabs(load<float>(ball + 52));
    if (!(ax > kPitchHalfLength) && !(az > kPitchHalfWidth)) return;
    if (!(kEndWallHalfWidth > ax) && !(az > kEndWallDepth)) {
        tail_call_game<void>(kReboundBox, ball, kWallKind, kEndWallHalfWidth, kWallHeight, kEndWallDepth);
        return;
    }
    if (!(kNearEndHalfWidth > ax)) {
        if (!(az > kNearEndDepth) && !(kGoalSideLimit > az)) {
            tail_call_game<void>(kReboundBox, ball, kWallKind, kNearEndHalfWidth, kWallHeight, kNearEndDepth);
            return;
        }
        if (az > kEndWallDepth && kGoalSideLimit > az) rebound_off_slanted_wall(ball, context);
        return;
    }
    if (kSideWallDepth > az) return;
    const bool firstSection = !(kSideGapNear > ax) && !(ax > kSideGapFar);
    if (!firstSection) {
        if (kSideSecondFrom > ax) return;
        if (ax > kSideWallHalfWidth) return;
    }
    tail_call_game<void>(kReboundBox, ball, kWallKind, kSideWallHalfWidth, kWallHeight, kSideWallDepth);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C075F54, ball_zone_mode2_rebound, game::player::ball_zone_mode2_rebound)
