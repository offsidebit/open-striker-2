// The cloth of one goal net: a set of mass points (40-byte records at net +12, net +4 of them) joined by springs
// to up to four neighbours each. Every frame the ball, given in the goal's frame (depth, height, lateral) with half
// its step, pushes the points it touches; then every point follows its springs and moves.
//
// The net's kind (+20) says which panel it is: 0 the back, 1 the roof, 2 and 3 the two sides. Per kind the game
// has a table of point descriptors (0C1930A8: 40-byte rows - spring rest lengths, an "in use" word, the neighbour
// count and the neighbours) and the list of point indices in drawing order (0C1930B8: bytes).
#include <cmath>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::match {
namespace {

using gfx::vector_unit::planar_length_squared;

constexpr uint32_t kStepPoint = 0x0C0CB164;     // effect_fade_slot(net, index): gravity and floor for one point
constexpr uint32_t kBallInNet = 0x0C2DDF50;     // u32: 0 no, 1 through the mouth, 2 from outside
constexpr uint32_t kKindDescriptors = 0x0C1930A8;   // per kind: pointer to the point descriptor rows
constexpr uint32_t kKindOrder = 0x0C1930B8;         // per kind: pointer to the point index list (bytes)
constexpr uint32_t kWorldKindWord = 0x3B20;         // s16 in the world (context +4): bits of the nets in play
constexpr uint16_t kKindBit[4] = {0x40, 0x08, 0x10, 0x20};

// The net record.
constexpr uint32_t kNetPointCount = 4, kNetPoints = 12, kNetKind = 20;
// A mass point.
constexpr uint32_t kPointSize = 40;
constexpr uint32_t kPosition = 0, kVelocity = 12, kNext = 24;   // x, y, z each
constexpr uint32_t kPointFlags = 36;
constexpr uint32_t kTouchedByBall = 0x01000000;
// A point descriptor row.
constexpr uint32_t kRestLengths = 12;   // float per neighbour
constexpr uint32_t kInUse = 28;         // s16: zero for a point that is not simulated
constexpr uint32_t kNeighbourCount = 30, kNeighbours = 32;   // u16 count, u16 indices (negative: none)

constexpr float kBallRadius = 0x1.d3458cp-2f;       // 0.45632 (0x3EE9A2C6)
constexpr float kReachSquared = 0x1.70a3d6p-2f;     // 0.36 (0x3EB851EB): the ball's reach across the panel
constexpr float kPostZ = 0x1.d47ae0p+1f;            // 3.66 (0x406A3D70)
constexpr float kRoofLimit = 0x1.f0a3d6p+1f;        // 3.88 (0x407851EB)
constexpr float kLateralDrag = 0x1.999998p-1f;      // 0.8 (0x3F4CCCCC)
constexpr float kRestScale = 0x1.999998p-4f;        // 0.1 (0x3DCCCCCC): rest lengths are stored ten times larger
constexpr float kStretchGain = 0x1.999998p-1f;      // 0.8
constexpr float kMaxPull = 0x1.999998p-2f;          // 0.4 (0x3ECCCCCC)
constexpr float kPullScale = 10.0f;
constexpr float kTinySquare = 0x1.ad7f28p-24f;      // 9.99999941e-08 (0x33D6BF94)

// Frame: r8..r13, fr12..fr15 and pr (44 bytes) and 76 bytes of locals.
constexpr uint32_t kFrameBytes = 44 + 76;

constexpr int kX = 0, kY = 1, kZ = 2;

// The ball as the net sees it.
struct Ball {
    float position[3];   // depth, height, lateral
    float halfStep[3];
};

class Net {
public:
    explicit Net(uint32_t address) : address_(address) {}
    uint32_t kind() const { return load<uint32_t>(address_ + kNetKind); }
    int32_t point_count() const { return load<int32_t>(address_ + kNetPointCount); }
    uint32_t point(uint32_t index) const { return load<uint32_t>(address_ + kNetPoints) + kPointSize * index; }
    uint32_t descriptors() const { return load<uint32_t>(kKindDescriptors + 4 * kind()); }
    uint32_t order() const { return load<uint32_t>(kKindOrder + 4 * kind()); }
    void step_point(uint32_t index) const { call_game(kStepPoint, address_, index); }
    void mark_touched(uint32_t index) const {
        const uint32_t flags = point(index) + kPointFlags;
        store<uint32_t>(flags, load<uint32_t>(flags) | kTouchedByBall);
    }

private:
    uint32_t address_;
};

bool in_use(uint32_t descriptors, uint32_t index) {
    return load<int16_t>(descriptors + kPointSize * index + kInUse) != 0;
}

// The points the ball touches on a panel whose normal is `axis`: within the ball's reach across the panel, and on
// the ball's side of it - in front of the panel position moved by the radius when `fromFront`, behind it moved
// back otherwise. Such a point is given the velocity that takes it to the ball's surface (the back panel also
// drags along in height) and marked. Every point in use takes its gravity step. Returns whether one was touched.
bool push_points(const Net& net, uint32_t kind, const Ball& ball, int axis, bool fromFront) {
    constexpr int kAcross[3][2] = {{kY, kZ}, {kX, kZ}, {kX, kY}};
    const int a = kAcross[axis][0], b = kAcross[axis][1];
    const float centre = ball.position[axis];
    const float limit = fromFront ? centre + kBallRadius : centre + -kBallRadius;
    const float offset = fromFront ? kBallRadius : -kBallRadius;

    uint32_t order = load<uint32_t>(kKindOrder + 4 * kind);
    bool touched = false;
    for (int32_t remaining = net.point_count();;) {
        const uint32_t index = load<uint8_t>(order++);
        if (in_use(load<uint32_t>(kKindDescriptors + 4 * kind), index)) {   // the row pointer is re-read
            const uint32_t p = net.point(index);
            const float reach = planar_length_squared(load<float>(p + 4 * a) - ball.position[a],
                                                      load<float>(p + 4 * b) - ball.position[b]);
            const float along = load<float>(p + 4 * axis);
            const bool onBallSide = fromFront ? limit > along : along > limit;
            if (kReachSquared > reach && onBallSide) {
                store<float>(p + kVelocity + 4 * axis, (centre - along) + offset);
                if (axis == kX) {
                    const float height = load<float>(p + 4 * kY);
                    store<float>(p + kVelocity + 4 * kY, (ball.position[kY] - height) * kLateralDrag);
                }
                net.mark_touched(index);
                touched = true;
            }
            net.step_point(index);
        }
        if (!(--remaining > 0)) break;
    }
    return touched;
}

}  // namespace

// goal_net_update_slots(net, depth, height, lateral, half steps): the ball's push, the springs, the motion.
void goal_net_update_slots(uint32_t netAddress, float depth, float height, float lateral, float depthStep,
                           float heightStep, float lateralStep, ContextPointer context) {
    GuestFrame frame(kFrameBytes);
    const Net net(netAddress);
    const Ball ball{{depth, height, lateral}, {depthStep, heightStep, lateralStep}};
    const uint32_t kind = net.kind();
    const uint32_t descriptors = load<uint32_t>(kKindDescriptors + 4 * kind);
    const auto in_play = [&](uint32_t bit) {
        return (load<int16_t>(load<uint32_t>(context.address + 4) + kWorldKindWord) & bit) != 0;
    };

    // The ball's push. `idle`: nothing pushed, every point just takes its gravity step.
    bool idle = false, mayDrag = true, touched = false;
    const uint32_t entry = load<uint32_t>(kBallInNet);
    if (entry == 0) {
        idle = true;
    } else {
        switch (net.kind()) {
            case 0:   // the back panel
                if (entry == 1) {
                    if (0.0f > ball.halfStep[kX]) mayDrag = false;
                    touched = push_points(net, kind, ball, kX, true);
                } else {
                    if (ball.halfStep[kX] > 0.0f) mayDrag = false;
                    if (!(kPostZ > lateral) || !(lateral > -kPostZ) || !in_play(kKindBit[0]))
                        idle = true;
                    else
                        touched = push_points(net, kind, ball, kX, false);
                }
                break;
            case 1:   // the roof
                if (!(kRoofLimit > height))
                    idle = true;
                else if (entry == 1)
                    touched = push_points(net, kind, ball, kY, true);
                else if (in_play(kKindBit[1]))
                    touched = push_points(net, kind, ball, kY, false);
                break;
            case 2:   // the side at positive lateral
                if (!(lateral > 0.0f))
                    idle = true;
                else if (entry == 1)
                    touched = push_points(net, kind, ball, kZ, true);
                else if (in_play(kKindBit[2]))
                    touched = push_points(net, kind, ball, kZ, false);
                break;
            case 3:   // the side at negative lateral: the mouth is on the other side
                if (!(0.0f > lateral))
                    idle = true;
                else if (entry == 1)
                    touched = push_points(net, kind, ball, kZ, false);
                else if (in_play(kKindBit[3]))
                    touched = push_points(net, kind, ball, kZ, true);
                break;
            default: break;
        }
    }
    if (idle) {
        for (int32_t i = 0; i < net.point_count(); ++i) {
            const uint32_t index = load<uint8_t>(net.order() + i);
            if (in_use(net.descriptors(), index)) net.step_point(index);
        }
    }

    // A touched net drags its untouched points along with half the ball's step.
    if (mayDrag && touched) {
        for (int32_t i = 0; i < net.point_count(); ++i) {
            const uint32_t index = load<uint8_t>(net.order() + i);
            if (!in_use(net.descriptors(), index)) continue;
            if ((load<uint32_t>(net.point(index) + kPointFlags) & kTouchedByBall) != 0) continue;
            for (int axis = kX; axis <= kZ; ++axis) {
                const uint32_t v = net.point(index) + kVelocity + 4 * axis;
                store<float>(v, load<float>(v) + ball.halfStep[axis] * 0.5f);
            }
            for (int axis = kX; axis <= kZ; ++axis) {
                const uint32_t p = net.point(index);
                const float position = load<float>(p + 4 * axis);
                store<float>(p + kNext + 4 * axis, position + load<float>(p + kVelocity + 4 * axis));
            }
        }
    }

    // Springs: each point's velocity is halved, then pulled toward every neighbour's next position that is
    // further than the rest length (the pull clamped), the pulls weighted by one half per neighbour.
    uint32_t order = load<uint32_t>(kKindOrder + 4 * kind);
    for (int32_t remaining = net.point_count();;) {
        const uint32_t index = load<uint8_t>(order++);
        const uint32_t row = descriptors + kPointSize * index;
        if (load<int16_t>(row + kInUse) != 0) {
            const uint32_t p = net.point(index);
            float weight = 1.0f;
            for (int axis = kZ; axis >= kX; --axis)
                store<float>(p + kVelocity + 4 * axis, load<float>(p + kVelocity + 4 * axis) * 0.5f);
            float pull[3] = {0.0f, 0.0f, 0.0f};

            uint32_t neighbours = row + kNeighbours, restLength = row + kRestLengths;
            int32_t count = load<uint16_t>(descriptors + kPointSize * index + kNeighbourCount);
            if (count > 0) {
                do {
                    const uint16_t neighbour = load<uint16_t>(neighbours);
                    neighbours += 2;
                    if (static_cast<int16_t>(neighbour) >= 0) {
                        const uint32_t next = net.point(neighbour) + kNext;
                        const float rest = load<float>(restLength) * kRestScale;
                        float d[3];
                        for (int axis = kX; axis <= kZ; ++axis)
                            d[axis] = (load<float>(next + 4 * axis) - load<float>(p + 4 * axis)) -
                                      load<float>(p + kVelocity + 4 * axis);
                        const float squared = d[kZ] * d[kZ] + (d[kX] * d[kX] + d[kY] * d[kY]);
                        if (squared > rest * rest) {
                            const float length = kTinySquare > squared ? 0.0f : std::sqrt(squared);
                            float stretch = (length - rest) * kStretchGain;
                            if (stretch > kMaxPull) stretch = kMaxPull;
                            const float gain = stretch * kPullScale;
                            for (int axis = kX; axis <= kZ; ++axis) pull[axis] = d[axis] * gain + pull[axis];
                        }
                        weight = weight * 0.5f;
                    }
                    restLength += 4;
                } while (--count > 0);
            }

            float velocity[3], position[3];
            for (int axis = kX; axis <= kZ; ++axis)
                velocity[axis] = weight * pull[axis] + load<float>(p + kVelocity + 4 * axis);
            for (int axis = kZ; axis >= kX; --axis) store<float>(p + kVelocity + 4 * axis, velocity[axis]);
            for (int axis = kX; axis <= kZ; ++axis)
                position[axis] = load<float>(p + 4 * axis) + load<float>(p + kVelocity + 4 * axis);
            for (int axis = kZ; axis >= kX; --axis) store<float>(p + 4 * axis, position[axis]);
            for (int axis = kZ; axis >= kX; --axis) store<float>(p + kNext + 4 * axis, load<float>(p + 4 * axis));
        }
        if (!(--remaining > 0)) break;
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0CB1BE, goal_net_update_slots, game::match::goal_net_update_slots)
