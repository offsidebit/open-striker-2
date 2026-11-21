// Follow step of an AI slot that tries to latch onto a point of the event track: with the step enabled (byte +80 of
// the step record), looks at up to five candidate samples of a fixed table - one table per side, picked by the
// player's halfword +68 - and takes the first one that lies inside the side rectangle, near enough to the player
// (squared distance up to 4.84) and low enough (y below 0.8), and whose heading from the player stays within 4095 of
// the player's own heading (offset by the table's angle, mirrored by the player's flag bit 1) and within 24575 of the
// step's heading (+132 of its second record). The chosen track index is stored as the follow target (+144) and the
// target and speed level are refreshed. Returns 1 when a sample was taken, else 0.
// The context (r14) is the match context: +4 the track, and its first word is the heading function (atan2 of dx, dz).
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::player {

using gfx::vector_unit::planar_length_squared;
namespace {

constexpr uint32_t kTrackSampleAt = 0x0C071D50;       // match_track_sample_at(track, index, &x, &y, &z (stack))
constexpr uint32_t kInSideRectangle = 0x0C0A206C;     // player_in_side_rectangle(x, z) -> 0/1
constexpr uint32_t kRefreshTarget = 0x0C0A2E9A;       // ai_follow_refresh_target(step)
constexpr uint32_t kStoreSpeedLevel = 0x0C0A2008;     // ai_store_speed_level(step)

// Candidate tables: five entries of { u16 heading offset, u16 track index offset }, one table for each side.
constexpr uint32_t kTableForSide730 = 0x0C13488E;
constexpr uint32_t kTableDefault = 0x0C13487A;
constexpr int16_t kSideSelector = 730;
constexpr uint32_t kCandidateCount = 5;
constexpr uint32_t kEntryHeading = 0, kEntryIndex = 2, kEntrySize = 4;

constexpr uint32_t kStepPlayer = 0, kStepSecond = 4;
constexpr uint32_t kStepEnabled = 80;                 // s8
constexpr uint32_t kStepFollowIndex = 144;            // word: the track index to follow
constexpr uint32_t kSecondHeading = 132;              // s16 of the second record
constexpr uint32_t kPlayerSelector = 68;              // s16
constexpr uint32_t kPlayerFlags = 24;                 // word: bit 1 mirrors the table's heading offset
constexpr uint32_t kPlayerHeading = 44;               // word
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;  // floats
constexpr uint32_t kContextTrack = 4;
constexpr uint32_t kTrackCounter = 4;

constexpr float kLowLimit = 0x1.999998p-1f;           // 0.8 (the game value, one ulp below the nearest float)
constexpr float kNearSquared = 0x1.35c28ap+2f;        // 4.84
constexpr int32_t kHeadingWindow = 4095;
constexpr int32_t kStepWindow = 24575;

constexpr uint32_t kFrameBytes = 36 + 16;             // saved registers plus the sample outputs
constexpr uint32_t kSampleX = 0, kSampleZ = 4, kSampleY = 8;

// |a| of a 16-bit difference, as a 16-bit value.
int32_t absolute_16(int32_t difference) {
    const int32_t signedValue = static_cast<int16_t>(difference);
    return static_cast<uint16_t>(signedValue >= 0 ? signedValue : -signedValue);
}

}  // namespace

int32_t follow_track_sample_try(uint32_t step, ContextPointer context) {
    GuestFrame frame(kFrameBytes);
    const uint32_t player = load<uint32_t>(step + kStepPlayer);
    const uint32_t second = load<uint32_t>(step + kStepSecond);
    if (load<int8_t>(step + kStepEnabled) == 0) return 0;

    bool found = false;
    for (uint32_t candidate = 0; candidate < kCandidateCount && !found; ++candidate) {
        const bool sideSelected = load<int16_t>(player + kPlayerSelector) == kSideSelector;
        const uint32_t table = sideSelected ? kTableForSide730 : kTableDefault;
        const uint32_t entry = table + kEntrySize * candidate;
        const uint32_t track = load<uint32_t>(context.address + kContextTrack);
        {
            PushedWords pushed{frame[kSampleZ]};
            if (call_game<int32_t>(kTrackSampleAt, track, load<uint16_t>(entry + kEntryIndex), frame[kSampleX],
                                   frame[kSampleY]) == 0) {
                continue;
            }
        }
        if (!(kLowLimit > load<float>(frame[kSampleY]))) continue;

        // Squared distance from the player to the sample, summed as the original's dot product.
        const float fromSampleX = load<float>(player + kPlayerX) - load<float>(frame[kSampleX]);
        const float fromSampleZ = load<float>(player + kPlayerZ) - load<float>(frame[kSampleZ]);
        if (planar_length_squared(fromSampleX, fromSampleZ) > kNearSquared) continue;

        const uint32_t inside = call_game<uint32_t>(kInSideRectangle, load<float>(frame[kSampleX]),
                                                    load<float>(frame[kSampleZ])) & 0xFF;
        if (inside != 1) continue;

        const float dx = load<float>(frame[kSampleX]) - load<float>(player + kPlayerX);
        const float dz = load<float>(frame[kSampleZ]) - load<float>(player + kPlayerZ);
        const int32_t heading = static_cast<int16_t>(context_angle(context.address, dx, dz));

        uint32_t offset = load<uint16_t>(entry + kEntryHeading);
        if (((load<uint32_t>(player + kPlayerFlags) >> 1) & 1) != 0) offset = 0u - offset;
        const int32_t aim = heading - static_cast<int32_t>(load<uint32_t>(player + kPlayerHeading) + offset);
        if (absolute_16(aim) > kHeadingWindow) continue;

        const int32_t playerHeading = static_cast<int32_t>(load<uint32_t>(player + kPlayerHeading));
        const int32_t turn = load<int16_t>(second + kSecondHeading) - playerHeading;
        if (absolute_16(turn) > kStepWindow) continue;

        found = true;
        const uint32_t trackNow = load<uint32_t>(context.address + kContextTrack);
        store<uint32_t>(step + kStepFollowIndex,
                        load<uint16_t>(entry + kEntryIndex) + load<uint32_t>(trackNow + kTrackCounter));
    }

    if (!found) return 0;
    call_game<void>(kRefreshTarget, step);
    call_game<void>(kStoreSpeedLevel, step);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A267A, ai_follow_track_sample_try, game::player::follow_track_sample_try)
