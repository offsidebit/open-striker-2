// The ball against the goal frame near one post: the post (a vertical bar at x = goal line, z = post z) and then
// the crossbar (a bar along z at x = goal line, y = 2.565). Both use the same method in the bar's cross-section
// plane: the step of the ball from last frame's position (+32) to this frame's (+44) is turned so that it runs
// along one axis, the point where it passes the bar within the contact radius is found, and if it does, the ball
// is put on the bar's surface and its velocity reflected about the contact normal (the normal component reversed
// and damped, the rest damped too), which also gives it spin. A ball whose new position is already inside the
// contact radius touches at its old position.
//
// The two bars differ only in their axes and in which part of them counts (the post below a sloping height near
// the crossbar, the crossbar within the posts); the code below is written once for both, with each bar's axes.
#include <cmath>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::ball {
namespace {

using math::SineCosine;

constexpr uint32_t kIsNan = 0x0C072CC0;          // math_is_nan(f)
constexpr uint32_t kNoteTouch = 0x0C0D77C4;      // replay_note_touch(kind)

// The ball record.
constexpr uint32_t kOwnerTag = 8;          // word: copied into the last-touch word when that is unset
constexpr uint32_t kPrevious = 32;         // x, y, z last frame
constexpr uint32_t kPosition = 44;         // x, y, z this frame
constexpr uint32_t kPostSpin = 68;         // float: spin from touching the post
constexpr uint32_t kBarSpin = 72;          // float: spin from touching the crossbar
constexpr uint32_t kHeading = 76;          // word: binary angle of the horizontal velocity
constexpr uint32_t kSpeed = 80;            // float: horizontal speed
constexpr uint32_t kRise = 84;             // float: vertical velocity
constexpr uint32_t kLastTouch = 14736;     // word: -2 until someone touched the ball
constexpr int32_t kNoTouch = -2;
constexpr uint32_t kPostTouch = 2, kBarTouch = 4;   // replay_note_touch kinds

constexpr int kX = 0, kY = 1, kZ = 2;

constexpr float kRadius = 0x1.34d162p-2f;          // 0.30158 (0x3E9A68B1): contact distance from a bar's axis
constexpr float kMinusRadius = -0x1.34d162p-2f;    // the same, negated (0xBE9A68B1)
constexpr float kRadiusSquared = 0x1.74887ep-4f;   // 0.0909505 (0x3DBA443F)
constexpr float kSurface = 0x1.53b31cp-2f;         // 0.331738 (0x3EA9D98E): the ball is put this far from the axis
constexpr float kTinySquare = 0x1.ad7f28p-24f;     // 9.99999941e-08 (0x33D6BF94)
constexpr float kBarY = 0x1.4851eap+1f;            // 2.565 (0x402428F5): height of the crossbar's axis
constexpr uint32_t kBarYBits = 0x402428F5;
constexpr float kPostTop = 0x1.6eec16p+1f;         // 2.86658 (0x4037760B): above this the post is out of reach
constexpr float kBarHalfWidth = 0x1.058a86p+2f;    // 4.08658 (0x4082C543): the crossbar's reach in z
constexpr float kPostSlopeZ = 0x1.e47ae0p+1f;      // 3.785 (0x40723D70)
constexpr float kRebound = 0x1.333332p-1f;         // 0.6 (0x3F199999): normal velocity kept, reversed
constexpr float kDamping = 0x1.999998p-1f;         // 0.8 (0x3F4CCCCC): tangential velocity kept
constexpr float kMaxBarRise = 10.0f;
constexpr float kSpinScale = 14.0f, kSpinDivisor = 40.0f;
constexpr float kNegativeZero = -0.0f;             // added to the velocity before taking its heading

// Frame: r8..r13, fr12..fr15 and pr (44 bytes) and 176 bytes of locals.
constexpr uint32_t kFrameBytes = 44 + 176;

// A bar of the goal frame: its cross-section axes `u`, `v` (the step is turned in this plane), its own axis `w`,
// the centre (cu, cv) of the cross-section, and `side`, the cross-section axis that is not x (centre `sideCentre`).
// `postZ` is the post's z, which also bounds the crossbar.
struct Bar {
    int u, v, w, side;
    float cu, cv, goalX, sideCentre, postZ;
    bool isPost;
};

struct Planar {
    float u, v;
};

// The point turned by the angle whose sine and cosine are given, as every rotation here computes it.
Planar rotate(Planar p, SineCosine a) { return {a.cos * p.u + p.v * a.sin, a.cos * p.v - p.u * a.sin}; }

// fsca of `angle`, leaving FPUL as the original's `lds` does.
SineCosine sine_cosine(uint32_t angle) {
    g_cpu.fpul = angle;
    return math::fsca_sin_cos(angle);
}
uint32_t negated(uint32_t angle) { return 0u - (angle & 0xFFFF); }

// Whether the step from `from` to `to` along one axis can come within the contact radius of `centre`: it cannot
// when both ends are beyond it on the same side (tested in the original's order).
bool may_reach(float from, float to, float centre) {
    if (!(to + kMinusRadius > centre) && !(centre > from + kRadius)) return true;
    if (centre > to + kRadius) return false;
    return !(from + kMinusRadius > centre);
}

class BallStep {
public:
    BallStep(uint32_t ball, ContextPointer context) : ball_(ball), context_(context) {}
    float previous(int axis) const { return load<float>(ball_ + kPrevious + 4 * axis); }
    float position(int axis) const { return load<float>(ball_ + kPosition + 4 * axis); }

    // One bar: true when the ball touched it (its position, velocity and spin are then updated).
    bool collide(const Bar& bar) const;

private:
    int16_t angle(float a, float b) const { return static_cast<int16_t>(context_angle(context_, a, b)); }
    bool clear_of(const Bar& bar) const;
    bool find_contact(const Bar& bar, float* q, float* lateral) const;
    void bounce(const Bar& bar, const float* q, float lateral) const;

    uint32_t ball_;
    ContextPointer context_;
};

// The contact point q (x, y, z) and the contact's offset across the step (`lateral`, which sets the spin).
bool BallStep::find_contact(const Bar& bar, float* q, float* lateral) const {
    // Both ends relative to the bar's centre, its own axis zeroed.
    float to[3];
    const Planar from{previous(bar.u) - bar.cu, previous(bar.v) - bar.cv};
    to[bar.u] = position(bar.u) - bar.cu, to[bar.v] = position(bar.v) - bar.cv, to[bar.w] = 0.0f;

    // Turned so that the step runs along v: it passes the axis at u' and touches at v' = -sqrt(r^2 - u'^2).
    const int16_t direction = angle(position(bar.u) - previous(bar.u), position(bar.v) - previous(bar.v));
    const Planar end = rotate({to[bar.u], to[bar.v]}, sine_cosine(negated(direction)));
    const Planar start = rotate(from, sine_cosine(negated(direction)));
    const float across = start.u;
    const float root = kRadiusSquared - across * across;
    const float along = -(kTinySquare > root ? 0.0f : std::sqrt(root));

    bool touched = false;
    if (kRadius > std::fabs(across)) {
        // The touching point must lie between the step's two ends.
        const bool between = (!(end.v > along) && !(along > start.v)) || (!(start.v > along) && !(along > end.v));
        if (between) {
            *lateral = across;
            const SineCosine back = sine_cosine(static_cast<uint32_t>(direction) & 0xFFFF);
            const Planar world = rotate({across, along}, back);
            q[bar.u] = world.u + bar.cu;
            q[bar.v] = world.v + bar.cv;
            if (!bar.isPost) g_cpu.fpul = kBarYBits;   // the crossbar's height went through FPUL

            // Along the bar's axis: interpolated over the step, by the larger of the two non-axis components.
            float step[3];
            for (int axis = kX; axis <= kZ; ++axis) step[axis] = position(axis) - previous(axis);
            const int by = std::fabs(step[bar.side]) > std::fabs(step[kX]) ? bar.side : kX;
            float t = std::fabs(q[by] - previous(by)) / std::fabs(step[by]);
            if (t > 1.0f || call_game<int32_t>(kIsNan, t) != 0)
                t = 1.0f;
            else if (0.0f > t)
                t = 0.0f;
            q[bar.w] = t * step[bar.w] + previous(bar.w);
            touched = true;
        }
    }
    if (touched) return true;

    // Already within reach at the end of the step: the contact is the old position.
    const gfx::vector_unit::Vec4 end3{to[kX], to[kY], to[kZ], 0.0f};
    if (gfx::vector_unit::dot(end3, end3) > kRadiusSquared) return false;
    *lateral = 0.0f;
    for (int axis = kX; axis <= kZ; ++axis) q[axis] = previous(axis);
    return true;
}

void BallStep::bounce(const Bar& bar, const float* q, float lateral) const {
    // Velocity from heading and speed, turned into the contact normal's frame and reflected there.
    const int16_t normal = angle(bar.cu - q[bar.u], bar.cv - q[bar.v]);
    const SineCosine heading = sine_cosine(load<uint32_t>(ball_ + kHeading));
    const float speed = load<float>(ball_ + kSpeed);
    float velocity[3] = {heading.sin * speed, load<float>(ball_ + kRise), heading.cos * speed};

    Planar turned = rotate({velocity[bar.u], velocity[bar.v]}, sine_cosine(negated(normal)));
    turned.v = turned.v * (turned.v > 0.0f ? -kRebound : kRebound);
    turned.u = turned.u * kDamping;
    velocity[bar.w] = velocity[bar.w] * kDamping;
    const Planar back = rotate(turned, sine_cosine(static_cast<uint32_t>(normal) & 0xFFFF));
    velocity[bar.u] = back.u, velocity[bar.v] = back.v;
    if (!bar.isPost && velocity[kY] > kMaxBarRise) velocity[kY] = kMaxBarRise;
    store<float>(ball_ + kRise, velocity[kY]);

    const float squared = velocity[kZ] * velocity[kZ] + velocity[kX] * velocity[kX];
    const float newSpeed = kTinySquare > squared ? 0.0f : std::sqrt(squared);
    store<float>(ball_ + kSpeed, newSpeed);
    const int16_t newHeading = angle(velocity[kX] + kNegativeZero, velocity[kZ] + kNegativeZero);
    store<uint32_t>(ball_ + kHeading, static_cast<uint16_t>(newHeading));

    float spin = lateral * kSpinScale;
    if (0.0f > lateral) spin = -spin;
    const float spinRate = spin / kRadius * load<float>(ball_ + kSpeed) / kSpinDivisor;
    store<float>(ball_ + (bar.isPost ? kPostSpin : kBarSpin), spinRate);

    store<float>(ball_ + kPosition + 4 * kY, q[kY]);
    store<float>(ball_ + kPosition + 4 * kZ, q[kZ]);
    store<float>(ball_ + kPosition + 4 * kX, q[kX]);
    if (load<int32_t>(ball_ + kLastTouch) == kNoTouch)
        store<uint32_t>(ball_ + kLastTouch, load<uint32_t>(ball_ + kOwnerTag));
    call_game(kNoteTouch, bar.isPost ? kPostTouch : kBarTouch);
}

// Before any geometry: true when the step stays beyond the contact radius on one side in x or in the other
// cross-section axis, or lies wholly outside the bar's length (above the post's top, beyond the crossbar's ends).
bool BallStep::clear_of(const Bar& bar) const {
    if (!may_reach(previous(kX), position(kX), bar.goalX)) return true;
    if (!may_reach(previous(bar.side), position(bar.side), bar.sideCentre)) return true;
    if (bar.isPost) return position(kY) > kPostTop && previous(kY) > kPostTop;
    if (-kBarHalfWidth > position(kZ) && -kBarHalfWidth > previous(kZ)) return true;
    return position(kZ) > kBarHalfWidth && previous(kZ) > kBarHalfWidth;
}

bool BallStep::collide(const Bar& bar) const {
    if (clear_of(bar)) return false;
    float q[3], lateral;
    if (!find_contact(bar, q, &lateral)) return false;

    // On the surface, in the direction of the contact from the axis.
    const SineCosine out = sine_cosine(static_cast<uint32_t>(angle(q[bar.u] - bar.cu, q[bar.v] - bar.cv)) & 0xFFFF);
    q[bar.u] = out.sin * kSurface + bar.cu;
    q[bar.v] = out.cos * kSurface + bar.cv;
    if (!bar.isPost) g_cpu.fpul = kBarYBits;

    // Only the part of the bar that is there: the post below the crossbar's height (sloping with z), the
    // crossbar within the posts.
    if (bar.isPost) {
        if (!(kBarY - (q[kZ] + kPostSlopeZ) * 0.5f > q[kY]) && !(0.5f * (q[kZ] - kPostSlopeZ) + kBarY > q[kY]))
            return false;
    } else if (std::fabs(q[kZ]) > std::fabs(bar.postZ) + kRadius) {
        return false;
    }
    bounce(bar, q, lateral);
    return true;
}

}  // namespace

// ball_collide_goal_frame(ball, goal-line x, post z): the post at (x, z) and then the crossbar; non-zero when the
// ball touched either (its position, velocity and spin then changed).
int32_t collide_goal_frame(uint32_t ball, float goalX, float postZ, ContextPointer context) {
    GuestFrame frame(kFrameBytes);
    const BallStep step(ball, context);
    const Bar post{kX, kZ, kY, kZ, goalX, postZ, goalX, postZ, postZ, true};
    const Bar crossbar{kY, kX, kZ, kY, kBarY, goalX, goalX, kBarY, postZ, false};
    int32_t touched = 0;
    if (step.collide(post)) touched = 1;
    if (step.collide(crossbar)) touched = 1;
    return touched;
}

}  // namespace vs2::game::ball

VS2_GAME_FUNCTION(0x0C0750AC, ball_collide_goal_frame, game::ball::collide_goal_frame)
