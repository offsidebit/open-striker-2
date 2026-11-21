// Follow step towards an event point shifted by 0.6 along the step's heading: starting 15 events past the track
// counter (or at the end of the track when that is sooner) it walks forward until the shifted point is within 0.9
// (0.81 squared) of the event point, or the event points start moving away, or the track ends. The event reached is
// then accepted when it is within 2 (4 squared) of the player: it becomes the follow target (+144) and the target and
// speed level are refreshed. Returns 1 when a target was set, else 0. The context (r14) is the match context, whose
// +4 word is the event track (counter at +4, end at +8, and a word at +24 that must be set to search at all).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kEventPoint = 0x0C070F2E;          // match_event_get_xz(track, index, &x, &z)
constexpr uint32_t kOffsetByAngle = 0x0C0A46E0;       // math_offset_point_by_angle(step, &x, &z, x, z, distance)
constexpr uint32_t kRefreshTarget = 0x0C0A2E9A;       // ai_follow_refresh_target(step)
constexpr uint32_t kStoreSpeedLevel = 0x0C0A2008;     // ai_store_speed_level(step)

constexpr uint32_t kContextTrack = 4;
constexpr uint32_t kTrackCounter = 4, kTrackEnd = 8, kTrackReady = 24;
constexpr uint32_t kStepPlayer = 0, kStepFollowIndex = 144;
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;   // floats

constexpr int32_t kLookAhead = 15;
constexpr float kOffsetDistance = 0x1.333332p-1f;     // 0.6
constexpr float kMatchSquared = 0x1.9eb85p-1f;        // 0.81
constexpr float kAcceptSquared = 4.0f;

constexpr uint32_t kFrameBytes = 36 + 24;             // saved registers plus six floats
constexpr uint32_t kEventX = 0, kEventZ = 4;          // the event point being tested
constexpr uint32_t kShiftedX = 8, kShiftedZ = 12;     // the player's point shifted along the heading
constexpr uint32_t kFinalX = 16, kFinalZ = 20;        // the event point of the chosen index

// Squared distance of two points, summed as the original's dot product (the first point minus the second).
float distance_squared(float ax, float az, float bx, float bz) {
    g_cpu.fr.f[4] = ax - bx;
    g_cpu.fr.f[5] = az - bz;
    g_cpu.fr.f[6] = 0.0f;
    g_cpu.fr.f[7] = 0.0f;
    op_fipr(&g_cpu, 1, 1);
    return g_cpu.fr.f[7];
}

}  // namespace

int32_t follow_event_offset_try(uint32_t step, ContextPointer context) {
    GuestFrame frame(kFrameBytes);
    const uint32_t track = load<uint32_t>(context.address + kContextTrack);
    const int32_t end = static_cast<int32_t>(load<uint32_t>(track + kTrackEnd));
    int32_t index = static_cast<int32_t>(load<uint32_t>(track + kTrackCounter)) + kLookAhead;
    if (index > end) index = end;
    const uint32_t player = load<uint32_t>(step + kStepPlayer);

    if (load<uint32_t>(load<uint32_t>(context.address + kContextTrack) + kTrackReady) == 0) {
        index = 0;
    } else {
        call_game<void>(kEventPoint, load<uint32_t>(context.address + kContextTrack), static_cast<uint32_t>(index),
                        frame[kEventX], frame[kEventZ]);
        call_game<void>(kOffsetByAngle, step, frame[kShiftedX], frame[kShiftedZ], load<float>(player + kPlayerX),
                        load<float>(player + kPlayerZ), kOffsetDistance);
        float current = distance_squared(load<float>(frame[kShiftedX]), load<float>(frame[kShiftedZ]),
                                         load<float>(frame[kEventX]), load<float>(frame[kEventZ]));
        float previous = current;
        // The first pass looks at the starting index again before it moves on.
        while (current > kMatchSquared && !(current > previous) && index < end) {
            const int32_t looked = index++;
            previous = current;
            call_game<void>(kEventPoint, load<uint32_t>(context.address + kContextTrack),
                            static_cast<uint32_t>(looked), frame[kEventX], frame[kEventZ]);
            current = distance_squared(load<float>(frame[kShiftedX]), load<float>(frame[kShiftedZ]),
                                       load<float>(frame[kEventX]), load<float>(frame[kEventZ]));
        }
    }

    call_game<void>(kEventPoint, load<uint32_t>(context.address + kContextTrack), static_cast<uint32_t>(index),
                    frame[kFinalX], frame[kFinalZ]);
    const float distance = distance_squared(load<float>(player + kPlayerX), load<float>(player + kPlayerZ),
                                            load<float>(frame[kFinalX]), load<float>(frame[kFinalZ]));
    if (!(kAcceptSquared > distance)) return 0;
    store<uint32_t>(step + kStepFollowIndex, static_cast<uint32_t>(index));
    call_game<void>(kRefreshTarget, step);
    call_game<void>(kStoreSpeedLevel, step);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A3648, ai_follow_event_offset_try, game::player::follow_event_offset_try)
