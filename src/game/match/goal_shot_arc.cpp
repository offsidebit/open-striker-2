// A goal-of-the-day test on one event of the goal record (see goal_events.cpp for the record's layout): whether
// the ball rose above the arc expected for a shot of the event's distance.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kShotDistance = 0x0C0D8BB0;    // goal_shot_distance(record, index) -> fr0 (reads the context r14)
constexpr uint32_t kLoadFrameState = 0x0C0D09F8;  // replay_read_kind1_record(frame, 0)
constexpr uint32_t kFrameHeight = 0x0C29DD2C;     // float loaded per frame (the ball's height)

constexpr uint32_t kEvents = 0x18, kEventSize = 12;
constexpr uint32_t kEventFrame = 0;               // s16: the capture frame where the event starts

constexpr float kArcScale = 0x1.66ec16p+1f;      // 2.80407977 (0x4033760B)
constexpr float kArcDivisor = 150.0f;
constexpr uint32_t kFrameLoop = 0x0C0DA1B2;       // the original's safe point, taken before every frame

}  // namespace

// goal_replay_shot_distance_check @0C0DA160: (record, index). With d the shot distance of event `index`, the limit is
// (d / 2.804)^2 / 150 + 2.804; returns 1 when the ball's height exceeds it in some frame of the event (from its
// start up to the next event's start), else 0.
int32_t goal_event_above_shot_arc(uint32_t record, int32_t index) {
    GuestFrame frame(36);   // r8..r13, fr15, pr and a local (the event's address)
    const uint32_t event = record + kEvents + static_cast<uint32_t>(index) * kEventSize;
    store<uint32_t>(frame[0], event);
    const float distance = call_game<float>(kShotDistance, record, index);
    float scaled = distance;
    scaled /= kArcScale;
    float limit = scaled;
    limit *= scaled;
    limit /= kArcDivisor;
    limit += kArcScale;
    const uint32_t next = event + kEventSize;
    for (int32_t current = load<int16_t>(load<uint32_t>(frame[0]) + kEventFrame); current < load<int16_t>(next);
         ++current) {
        loop_back_edge(kFrameLoop);
        call_game(kLoadFrameState, current, 0);
        if (load<float>(kFrameHeight) > limit) return 1;
    }
    return 0;
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0DA160, goal_replay_shot_distance_check, game::match::goal_event_above_shot_arc)
