// Maps a follow allowance (a distance in the original's units) to an index of the match's event track: the track
// entry, between the counter and the end of the track, whose point is `allowance` away from the step's player. The
// search bisects between the two ends, following whichever side the distances to the player rise on; the result is 0
// when even the best entry is more than 1 beyond the allowance. Used by the follow-candidate cost code.
// The context (r14) is the match context, whose +4 word is the event track (counter at +4, end at +8).
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kEventPoint = 0x0C070F2E;          // match_event_get_xz(track, index, &x, &z)

constexpr uint32_t kContextTrack = 4;
constexpr uint32_t kTrackCounter = 4, kTrackEnd = 8;
constexpr uint32_t kStepPlayer = 0;
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;  // floats

constexpr float kTinySquared = 0x1.ad7f28p-24f;       // below this a squared distance counts as zero
constexpr float kSlack = 1.0f;                        // how far beyond the allowance a point may still be taken
constexpr int32_t kMinimumSpan = 2;

constexpr uint32_t kFrameBytes = 44 + 28;             // saved registers plus the point buffers
constexpr uint32_t kMidX = 0, kMidZ = 4;
constexpr uint32_t kHighX = 8, kHighZ = 12;
constexpr uint32_t kLowX = 16, kLowZ = 20;

// Squared distance from the player to a point, summed as the original's dot product.
float distance_squared(float playerX, float playerZ, float x, float z) {
    g_cpu.fr.f[4] = playerX - x;
    g_cpu.fr.f[5] = playerZ - z;
    g_cpu.fr.f[6] = 0.0f;
    g_cpu.fr.f[7] = 0.0f;
    op_fipr(&g_cpu, 1, 1);
    return g_cpu.fr.f[7];
}

// Distance from a squared distance (zero when it is below the tiny limit) less the allowance.
float excess_over(float squared, float allowance) {
    const float distance = kTinySquared > squared ? 0.0f : std::sqrt(squared);
    return distance - allowance;
}

}  // namespace

int32_t follow_track_index_for_allowance(uint32_t step, float allowance, ContextPointer context) {
    GuestFrame frame(kFrameBytes);
    const float allowanceSquared = allowance * allowance;
    const uint32_t track = load<uint32_t>(context.address + kContextTrack);
    int32_t high = static_cast<int32_t>(load<uint32_t>(track + kTrackEnd));
    int32_t low = static_cast<int32_t>(load<uint32_t>(track + kTrackCounter));
    const uint32_t player = load<uint32_t>(step + kStepPlayer);
    const float playerX = load<float>(player + kPlayerX);
    const float playerZ = load<float>(player + kPlayerZ);
    const auto point_distance = [&](int32_t index, uint32_t x, uint32_t z) {
        const uint32_t current = load<uint32_t>(context.address + kContextTrack);
        call_game<void>(kEventPoint, current, static_cast<uint32_t>(index), x, z);
        return distance_squared(playerX, playerZ, load<float>(x), load<float>(z));
    };

    if (high - low < kMinimumSpan) {
        // A track too short to search: the end entry, when it is close enough.
        const float squared = point_distance(high, frame[kHighX], frame[kHighZ]);
        return excess_over(squared, allowance) > kSlack ? 0 : high;
    }

    if (((high - low) & 1) != 0) ++low;
    const float lowSquared = point_distance(low, frame[kLowX], frame[kLowZ]);
    const float highSquared = point_distance(high, frame[kHighX], frame[kHighZ]);
    // True when the low end is farther from the player than the high end (distances fall along the track).
    const bool falling = lowSquared > highSquared;

    int32_t mid = (low + high) / 2;
    float midSquared = point_distance(mid, frame[kMidX], frame[kMidZ]);
    while (high - low > kMinimumSpan) {
        const bool moveLow = falling ? midSquared > allowanceSquared : allowanceSquared > midSquared;
        if (moveLow) {
            low = mid;
        } else {
            high = mid;
        }
        mid = (low + high) / 2;
        midSquared = point_distance(mid, frame[kMidX], frame[kMidZ]);
    }
    return excess_over(midSquared, allowance) > kSlack ? 0 : mid;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A2AD8, ai_follow_track_index_for_allowance, game::player::follow_track_index_for_allowance)
