// Out-of-play detection on the match world: the ball's last step (from the
// previous ball sample to the current one) is tested against the goal lines
// (x = +-52.614) and the touch lines (z = +-34.114). It mirrors gfx's
// ball_check_out_of_play, but works on the world record's ball samples and
// records the result in the world's out-of-play block.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kIsNan = 0x0C072CC0;              // math_is_nan(f)
constexpr uint32_t kOutOfPlayHold = 0x0C2E4720;      // u32: nonzero keeps a ball beyond the line unrecorded

// The match world (the object the event ring lives in; event_ring.cpp).
class OutOfPlayWorld : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t current_sample() const { return load<uint32_t>(at(0x3898)); }    // ball position x/y/z at +8
    uint32_t previous_sample() const { return load<uint32_t>(at(0x389C)); }
    uint32_t owner_group() const { return load<uint32_t>(at(0x38B4)); }       // side of the last touch
    int32_t out_state() const { return load<int32_t>(at(kOutState)); }
    int16_t kind_word() const { return load<int16_t>(at(0x3B20)); }           // event kind bits

    static constexpr uint32_t kOutKind = 0x399C;      // 1 touch line, 2 / 3 goal line
    static constexpr uint32_t kGoalSide = 0x39A0;     // 0: the +x goal, 1: the -x one
    static constexpr uint32_t kOutState = 0x39A4;     // -2 while in play, then the owner group
    static constexpr uint32_t kOutPoint = 0x39A8;     // crossing point x, y, z
};

constexpr int32_t kInPlay = -2;
constexpr int16_t kKindWordGoalBit = 0x80;            // lets any goal-line crossing count as a goal
constexpr int16_t kPhaseOpenPlay = 2;                 // match state +0x10

constexpr float kGoalLineX = 0x1.A4E9A2p+5f;          // 52.614 (0x425274D1)
constexpr float kTouchLineZ = 0x1.10E9A2p+5f;         // 34.114 (0x420874D1)
constexpr float kCrossbarHeight = 0x1.3851EAp+1f;     // 2.44 as the game stores it (0x401C28F5)
constexpr float kPostZ = 0x1.D47AE0p+1f;              // 3.66 as the game stores it (0x406A3D70)

struct Point {
    float x, y, z;
};

Point sample_position(uint32_t sample) {
    return {load<float>(sample + 8), load<float>(sample + 12), load<float>(sample + 16)};
}

// True when the step from `from` to `to` reaches the line at +limit or -limit, in the original's test order.
bool crosses(float from, float to, float limit) {
    if (limit > from && !(limit > to)) return true;
    if (!(from > -limit)) return false;
    return !(to > -limit);
}

void record_out(uint32_t world, int32_t kind, const Point& point) {
    const OutOfPlayWorld view(world);
    store<int32_t>(world + OutOfPlayWorld::kOutKind, kind);
    store<uint32_t>(world + OutOfPlayWorld::kOutState, view.owner_group());
    store<float>(world + OutOfPlayWorld::kOutPoint, point.x);
    store<float>(world + OutOfPlayWorld::kOutPoint + 4, point.y);
    store<float>(world + OutOfPlayWorld::kOutPoint + 8, point.z);
}

}  // namespace

// match_check_ball_out_of_play: while the ball is in play, records where its last step left
// the pitch. A goal-line crossing (or any step while the world's kind word is
// set) is interpolated to the line, the fraction clamped to [0, 1] with NaN
// taken as 1; a ball found beyond a goal line without crossing it is recorded
// at its position in open play unless 0C2E4720 holds it. Goal-line exits are
// kind 2 or 3 by the line and the side of the last touch, and inside the goal
// mouth (or with kind bit 0x80) also record which goal. A touch-line crossing
// (from the previous z to the goal-line point's z, or the current z) then
// overrides it as kind 1 at the current position.
void check_ball_out_of_play(ContextPointer context, uint32_t worldAddress) {
    const OutOfPlayWorld world(worldAddress);
    if (world.out_state() != kInPlay) return;

    const Point from = sample_position(world.previous_sample());
    const Point to = sample_position(world.current_sample());
    const Point step{to.x - from.x, to.y - from.y, to.z - from.z};

    Point exit{0.0f, 0.0f, to.z};
    bool goalLine = false;
    if (world.kind_word() != 0 || crosses(from.x, to.x, kGoalLineX)) {
        exit.x = to.x > 0.0f ? kGoalLineX : -kGoalLineX;
        float t = (exit.x - from.x) / step.x;
        if (t > 1.0f) {
            t = 1.0f;
        } else {
            // Saved r11..r13, fr12..fr15, pr and 32 bytes of locals.
            GuestFrame frame(64);
            if (call_game<int32_t>(kIsNan, t) != 0) {
                t = 1.0f;
            } else if (0.0f > t) {
                t = 0.0f;
            }
        }
        exit.y = t * step.y + from.y;
        exit.z = t * step.z + from.z;
        goalLine = true;
    } else if (!(kGoalLineX > to.x && to.x > -kGoalLineX)) {
        const uint32_t matchState = load<uint32_t>(context.address + 0x34);
        if (load<int16_t>(matchState + 0x10) == kPhaseOpenPlay && load<uint32_t>(kOutOfPlayHold) == 0) {
            exit = to;
            goalLine = true;
        }
    }

    if (goalLine) {
        const bool ownerZero = world.owner_group() == 0;
        const bool kind2 = exit.x > 0.0f ? ownerZero : !ownerZero;
        record_out(worldAddress, kind2 ? 2 : 3, exit);
        // The kind word is read again for each test, as the original does.
        const bool mouth = world.kind_word() == 0 && !(exit.y > kCrossbarHeight) && !(std::fabs(exit.z) > kPostZ);
        if (mouth || (world.kind_word() != 0 && (world.kind_word() & kKindWordGoalBit) == kKindWordGoalBit)) {
            store<uint32_t>(worldAddress + OutOfPlayWorld::kGoalSide, exit.x > 0.0f ? 0u : 1u);
        }
    }

    if (crosses(from.z, exit.z, kTouchLineZ)) record_out(worldAddress, 1, to);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C07321C, match_check_ball_out_of_play, game::match::check_ball_out_of_play)
