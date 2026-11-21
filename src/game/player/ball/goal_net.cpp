// The goal nets. While the moving object (the ball) is near a goal mouth, its step from the previous position
// (+0x20) to the current one (+0x2C) is tested against the three nets of that goal:
//
// * the roof, the plane y = 2.44 (the crossbar's height) between 52.375 and 53.875 along x and inside the posts
//   (|z| <= 3.66);
// * the side net, the plane z = post z, behind the goal line (|x| >= 52.375), below the crossbar's height and
//   below the back net's slope;
// * the back net, an inclined plane standing on the ground at goal line + ground depth and reaching the
//   crossbar's height at goal line + top depth. The ball's positions are turned into that plane's frame (the
//   distance across the net and the distance up along it) with the angle of the net's slope.
//
// The bounds come from match_step_moving_object, mirrored onto the ball's side of the pitch: goal line 52.375,
// top depth 1.5, ground depth 2.44, post z 3.66.
//
// A crossing of a net starts a contact: the ball record keeps the contact's kind (+15128), its side (+15132: 1
// when the ball came from inside the goal, 2 from outside) and a small push away from the net (+15116..+15124,
// 0.05 along the axis the net faces), and every contact event goes into a 16-entry log (+14772, count +15112):
// a touch, then - while the ball moves the way the push points - a rebound, and a release once the ball is back
// on the push's side of the net. How the log is used is not verified here.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kX = 0, kY = 1, kZ = 2;

class NetBall : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    float previous(uint32_t axis) const { return load<float>(at(0x20 + 4 * axis)); }
    float current(uint32_t axis) const { return load<float>(at(0x2C + 4 * axis)); }
    uint32_t ring_index() const { return load<uint32_t>(at(0x08)); }      // the match event ring's end index
    uint32_t heading() const { return load<uint32_t>(at(0x4C)); }         // binary angle in a word
    float speed() const { return load<float>(at(0x50)); }                 // along the heading
    float vertical_speed() const { return load<float>(at(0x54)); }        // by its use with the roof's push
    // Two words that are -2 for none: an outward crossing (from inside the goal) counts only while one is set.
    int32_t mark_a() const { return load<int32_t>(at(14700)); }
    int32_t mark_b() const { return load<int32_t>(at(14752)); }
    uint32_t log_entry(int32_t index) const { return at(14772 + 20 * static_cast<uint32_t>(index)); }
    uint32_t log_count_address() const { return at(15112); }              // signed byte, at most 15
    uint32_t push_address(uint32_t axis) const { return at(15116 + 4 * axis); }
    float push(uint32_t axis) const { return load<float>(push_address(axis)); }
    uint32_t contact_kind_address() const { return at(15128); }
    int32_t contact_kind() const { return load<int32_t>(contact_kind_address()); }
    uint32_t contact_side_address() const { return at(15132); }
    int32_t contact_side() const { return load<int32_t>(contact_side_address()); }
};

// A contact log entry (20 bytes).
struct LogEntry {
    static constexpr uint32_t kKind = 0;        // byte: the net
    static constexpr uint32_t kSide = 1;        // byte: kInside or kOutside
    static constexpr uint32_t kPhase = 2;       // byte: kTouch, kRebound or kRelease
    static constexpr uint32_t kRingIndex = 4;   // word: the ball's ring index at the event
    static constexpr uint32_t kPush = 8;        // three floats
};

// Contact kinds (+15128, the log's kind byte).
constexpr uint8_t kNoContact = 0;
constexpr uint8_t kRoof = 1;
constexpr uint8_t kSideNetCrossed = 2;   // the side net of a ball whose x and z have opposite signs
constexpr uint8_t kSideNetSame = 3;      // ... and of one whose x and z have the same sign
constexpr uint8_t kBackNet = 4;
// Contact sides.
constexpr uint8_t kInside = 1, kOutside = 2;
// Log phases.
constexpr uint8_t kTouch = 1, kRebound = 2, kRelease = 3;
constexpr int8_t kLastLogIndex = 15;
constexpr uint32_t kLogIndexMask = 15;
constexpr int32_t kNone = -2;

// Crossing directions along a plane's axis.
constexpr int8_t kUpward = -1;     // from below the plane to on or above it
constexpr int8_t kDownward = 1;    // from above the plane to on or below it

constexpr float kNearGoalLine = 0x1.99165Cp+5f;   // 51.1359177 (0x424C8B2E): closer to the halfway line, no test
constexpr float kNearMouthZ = 0x1.418A86p+2f;     // 5.02407980 (0x40A0C543)
constexpr float kNearMouthY = 0x1.E6EC16p+1f;     // 3.80407977 (0x4073760B)
constexpr float kGoalHeight = 0x1.3851EAp+1f;     // 2.43999982 (0x401C28F5): the crossbar's height
constexpr float kRoofFrontX = 52.375f;            // the roof (and the side net) start here along |x|
constexpr float kRoofBackX = 53.875f;
constexpr float kPostZ = 0x1.D47AE0p+1f;          // 3.65999985 (0x406A3D70)
constexpr float kNetFootClearance = 0x1.999998p-4f;   // 0.099999994 (0x3DCCCCCC)
constexpr float kMinStep = 0x1.5798EEp-27f;       // 1e-8 (0x322BCC77): a smaller step gives the crossing at 0
constexpr float kPushSize = 0x1.999998p-5f;       // 0.049999997 (0x3D4CCCCC)
constexpr float kNegativeZero = -0.0f;

// A crossing point outside the step's span (from `previous` to `current`) is moved to the current position.
float keep_within_step(float point, float current, float previous) {
    if (current > point || point > previous) {
        if (previous > point || point > current) return current;
    }
    return point;
}

// Which way the step from `previous` to `current` crossed the plane at `level`: kUpward, kDownward or 0. A
// crossing from the other side of the plane only counts while no contact is held (`free`); `heldUpward` and
// `heldDownward` count the position alone, for a ball held from inside the goal.
int8_t crossing(float current, float previous, float level, bool free, bool heldUpward, bool heldDownward) {
    int8_t direction = 0;
    if (!(level > current) && ((level > previous && free) || heldUpward)) direction = kUpward;
    if (!(current > level) && ((previous > level && free) || heldDownward)) direction = kDownward;
    return direction;
}

// Whether a crossing went out of the goal, the inside being on the side of `gate` (a coordinate whose sign
// tells the goal's half): upward on the positive side, downward on the negative one.
bool outward(int8_t direction, float gate) {
    return (direction == kUpward && !(0.0f > gate)) || (direction == kDownward && 0.0f > gate);
}

// Counts one more log entry, up to the last one.
void advance_log(const NetBall& ball) {
    const uint32_t count = ball.log_count_address();
    store<int8_t>(count, static_cast<int8_t>(load<int8_t>(count) + 1));
    if (load<int8_t>(count) > kLastLogIndex) store<int8_t>(count, kLastLogIndex);
}

}  // namespace

// ball_step_goal_nets: see the file comment.
void step_goal_nets(ContextPointer context, uint32_t objectAddress, float goalLineX, float topDepth,
                    float groundDepth, float postZ) {
    const NetBall ball(objectAddress);
    // r8-r13, fr12-fr15, pr and 80 bytes of locals.
    GuestFrame frame(124);

    // The entry the next event goes to and the one before it (the log wraps for reading).
    int32_t count = load<int8_t>(ball.log_count_address());
    uint32_t entry = ball.log_entry(count);
    uint32_t previousEntry = ball.log_entry(static_cast<int32_t>((count + 255) & kLogIndexMask));
    const auto next_entries = [&]() {
        count = load<int8_t>(ball.log_count_address());
        entry = ball.log_entry(count);
        previousEntry = ball.log_entry(static_cast<int32_t>((count + 255) & kLogIndexMask));
    };

    if (kNearGoalLine > std::fabs(ball.current(kX))) return;
    if (std::fabs(ball.current(kZ)) > kNearMouthZ) return;
    if (ball.current(kY) > kNearMouthY) return;

    // The slope of the back net: the angle of its rise from the foot to the top (the context's angle routine).
    const uint32_t angleRoutine = load<uint32_t>(context.address);
    const uint32_t slope = static_cast<uint16_t>(
        call_game<int32_t>(angleRoutine, context, (topDepth - groundDepth) + kNegativeZero, kGoalHeight));
    const math::SineCosine toNet = math::fsca_sin_cos(0u - slope);
    // Across: the signed distance through the back net (0 on it); along: the distance up the net.
    const auto across = [&](float x, float y) {
        const float fromFoot = (x - goalLineX) - groundDepth;
        return toNet.cos * fromFoot + y * toNet.sin;
    };
    const auto along = [&](float x, float y) {
        const float fromFoot = (x - goalLineX) - groundDepth;
        return toNet.cos * y - fromFoot * toNet.sin;
    };
    const float currentAcross = across(ball.current(kX), ball.current(kY));
    const float currentAlong = along(ball.current(kX), ball.current(kY));
    const float previousAcross = across(ball.previous(kX), ball.previous(kY));
    const float previousAlong = along(ball.previous(kX), ball.previous(kY));

    const auto free = [&]() { return ball.contact_kind() == kNoContact; };
    const auto heldInside = [&]() { return ball.contact_side() == kInside; };
    const auto unmarked = [&]() { return ball.mark_a() == kNone && ball.mark_b() == kNone; };

    uint8_t touched = kNoContact;

    // The roof.
    int8_t roofCrossing = 0;
    if (ball.contact_kind() != kRoof) {
        roofCrossing = crossing(ball.current(kY), ball.previous(kY), kGoalHeight, free(), heldInside(), false);
        if (roofCrossing == kUpward && unmarked()) roofCrossing = 0;
    }
    if (roofCrossing != 0) {
        const float dx = ball.current(kX) - ball.previous(kX);
        const float dz = ball.current(kZ) - ball.previous(kZ);
        const float dy = ball.current(kY) - ball.previous(kY);
        const float t = kMinStep > dy ? 0.0f : (kGoalHeight - ball.previous(kY)) / dy;
        const float crossX = keep_within_step(t * dx + ball.previous(kX), ball.current(kX), ball.previous(kX));
        const float crossZ = keep_within_step(t * dz + ball.previous(kZ), ball.current(kZ), ball.previous(kZ));
        if (!(kRoofFrontX > std::fabs(crossX)) && !(std::fabs(crossX) > kRoofBackX) &&
            !(std::fabs(crossZ) > kPostZ)) {
            touched = kRoof;
            store<uint8_t>(entry + LogEntry::kSide, roofCrossing == kUpward ? kInside : kOutside);
            const float push = static_cast<float>(roofCrossing) * kPushSize;
            store<float>(ball.push_address(kZ), 0.0f);
            store<float>(entry + LogEntry::kPush + 4 * kZ, 0.0f);
            store<float>(ball.push_address(kX), 0.0f);
            store<float>(entry + LogEntry::kPush + 4 * kX, 0.0f);
            store<float>(ball.push_address(kY), push);
            store<float>(entry + LogEntry::kPush + 4 * kY, push);
        }
    }

    // The side net.
    int8_t sideCrossing = 0;
    const int32_t kindBeforeSide = ball.contact_kind();
    if (kindBeforeSide != kSideNetSame && kindBeforeSide != kSideNetCrossed) {
        sideCrossing = crossing(ball.current(kZ), ball.previous(kZ), postZ, free(),
                                heldInside() && !(0.0f > postZ), heldInside() && 0.0f > postZ);
        if (outward(sideCrossing, ball.previous(kZ)) && unmarked()) sideCrossing = 0;
    }
    if (sideCrossing != 0) {
        const float dx = ball.current(kX) - ball.previous(kX);
        const float dy = ball.current(kY) - ball.previous(kY);
        const float dz = ball.current(kZ) - ball.previous(kZ);
        const float t = kMinStep > dz ? 0.0f : (postZ - ball.previous(kZ)) / dz;
        const float crossX = keep_within_step(t * dx + ball.previous(kX), ball.current(kX), ball.previous(kX));
        const float crossY = keep_within_step(t * dy + ball.previous(kY), ball.current(kY), ball.previous(kY));
        if (!(crossY > kGoalHeight) && !(kRoofFrontX > std::fabs(crossX))) {
            // Under the back net's slope: 0.1 at its foot, the crossbar's height (plus 0.1) at its top.
            const float rise = kGoalHeight / (groundDepth - topDepth);
            const float limit = kNetFootClearance - rise * ((crossX - goalLineX) - groundDepth);
            if (!(crossY > limit)) {
                touched = 0.0f > ball.current(kX) * ball.current(kZ) ? kSideNetCrossed : kSideNetSame;
                store<uint8_t>(entry + LogEntry::kSide,
                               outward(sideCrossing, ball.previous(kZ)) ? kInside : kOutside);
                const float push = static_cast<float>(sideCrossing) * kPushSize;
                store<float>(ball.push_address(kY), 0.0f);
                store<float>(entry + LogEntry::kPush + 4 * kY, 0.0f);
                store<float>(ball.push_address(kX), 0.0f);
                store<float>(entry + LogEntry::kPush + 4 * kX, 0.0f);
                store<float>(ball.push_address(kZ), push);
                store<float>(entry + LogEntry::kPush + 4 * kZ, push);
            }
        }
    }

    // The back net, in its own frame: crossing it is crossing across = 0.
    int8_t backCrossing = 0;
    if (ball.contact_kind() != kBackNet) {
        const float previousX = ball.previous(kX);
        backCrossing = crossing(currentAcross, previousAcross, 0.0f, free(), heldInside() && !(0.0f > previousX),
                                heldInside() && 0.0f > previousX);
        if (outward(backCrossing, ball.previous(kX)) && unmarked()) backCrossing = 0;
    }
    if (backCrossing != 0) {
        const float dAlong = currentAlong - previousAlong;
        const float dz = ball.current(kZ) - ball.previous(kZ);
        const float dAcross = currentAcross - previousAcross;
        const float onNet = 0.0f;
        const float t = kMinStep > dAcross ? 0.0f : (onNet - previousAcross) / dAcross;
        const float crossAlong = keep_within_step(t * dAlong + previousAlong, currentAlong, previousAlong);
        const float crossZ = keep_within_step(t * dz + ball.previous(kZ), ball.current(kZ), ball.previous(kZ));
        // Back to the pitch's frame: the crossing's height.
        const math::SineCosine fromNet = math::fsca_sin_cos(slope);
        const float height = crossAlong * fromNet.cos - onNet * fromNet.sin;
        if (ball.mark_a() != kNone || (!(height > kGoalHeight) && !(std::fabs(crossZ) > kPostZ))) {
            touched = kBackNet;
            store<uint8_t>(entry + LogEntry::kSide, outward(backCrossing, ball.previous(kX)) ? kInside : kOutside);
            const float push = static_cast<float>(backCrossing) * kPushSize;
            store<float>(ball.push_address(kX), push);
            store<float>(entry + LogEntry::kPush + 4 * kX, push);
            store<float>(ball.push_address(kZ), 0.0f);
            store<float>(entry + LogEntry::kPush + 4 * kZ, 0.0f);
            store<float>(ball.push_address(kY), 0.0f);
            store<float>(entry + LogEntry::kPush + 4 * kY, 0.0f);
        }
    }

    // A new contact: the touch is logged (its side and push are already in the entry) and held.
    if (touched != kNoContact) {
        store<uint8_t>(entry + LogEntry::kKind, touched);
        store<int32_t>(ball.contact_kind_address(), static_cast<int8_t>(touched));
        store<int32_t>(ball.contact_side_address(), load<int8_t>(entry + LogEntry::kSide));
        store<uint8_t>(entry + LogEntry::kPhase, kTouch);
        store<uint32_t>(entry + LogEntry::kRingIndex, ball.ring_index());
        advance_log(ball);
        next_entries();
    }

    // A rebound, after a touch or a release: the ball moves the way the held contact's push points.
    touched = kNoContact;
    const uint8_t phaseBeforeRebound = load<uint8_t>(previousEntry + LogEntry::kPhase);
    if (phaseBeforeRebound == kTouch || phaseBeforeRebound == kRelease) {
        const int32_t kind = ball.contact_kind();
        if (kind == kRoof) {
            if (ball.push(kY) * ball.vertical_speed() > 0.0f) touched = kRoof;
        } else if (kind == kSideNetSame || kind == kSideNetCrossed) {
            const float speed = ball.speed();
            const float zSpeed = math::fsca_sin_cos(ball.heading()).cos * speed;
            if (ball.push(kZ) * zSpeed > 0.0f) {
                touched = 0.0f > ball.current(kX) * ball.current(kZ) ? kSideNetCrossed : kSideNetSame;
            }
        } else if (kind == kBackNet) {
            const float speed = ball.speed();
            const float xSpeed = math::fsca_sin_cos(ball.heading()).sin * speed;
            if (ball.push(kX) * xSpeed > 0.0f) touched = kBackNet;
        }
    }
    if (touched != kNoContact) {
        store<uint8_t>(entry + LogEntry::kKind, touched);
        store<uint8_t>(entry + LogEntry::kSide, load<uint8_t>(ball.contact_side_address()));
        store<uint8_t>(entry + LogEntry::kPhase, kRebound);
        store<uint32_t>(entry + LogEntry::kRingIndex, ball.ring_index());
        for (uint32_t axis = kX; axis <= kZ; ++axis) {
            store<float>(entry + LogEntry::kPush + 4 * axis, ball.push(axis));
        }
        advance_log(ball);
        next_entries();
    }

    // A release, after a touch or a rebound: the ball is back on the side of the net the push points to.
    touched = kNoContact;
    const uint8_t phaseBeforeRelease = load<uint8_t>(previousEntry + LogEntry::kPhase);
    if (phaseBeforeRelease == kTouch || phaseBeforeRelease == kRebound) {
        const auto pushed_side = [](float push, float position, float level) {
            return (0.0f > push && level > position) || (!(0.0f > push) && position > level);
        };
        const int32_t kind = ball.contact_kind();
        if (kind == kRoof) {
            if (pushed_side(ball.push(kY), ball.current(kY), kGoalHeight)) touched = kRoof;
        } else if (kind == kSideNetSame || kind == kSideNetCrossed) {
            if (pushed_side(ball.push(kZ), ball.current(kZ), postZ)) {
                touched = 0.0f > ball.current(kX) * ball.current(kZ) ? kSideNetCrossed : kSideNetSame;
            }
        } else if (kind == kBackNet) {
            if (pushed_side(ball.push(kX), currentAcross, 0.0f)) touched = kBackNet;
        }
    }
    if (touched != kNoContact) {
        store<int32_t>(ball.contact_kind_address(), kNoContact);
        store<uint8_t>(entry + LogEntry::kKind, touched);
        store<uint8_t>(entry + LogEntry::kSide, load<uint8_t>(ball.contact_side_address()));
        store<int32_t>(ball.contact_side_address(), 0);
        store<uint8_t>(entry + LogEntry::kPhase, kRelease);
        store<uint32_t>(entry + LogEntry::kRingIndex, ball.ring_index());
        for (const uint32_t axis : {kZ, kY, kX}) {
            store<float>(ball.push_address(axis), 0.0f);
            store<float>(entry + LogEntry::kPush + 4 * axis, 0.0f);
        }
        advance_log(ball);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C073996, ball_step_goal_nets, game::player::step_goal_nets)
