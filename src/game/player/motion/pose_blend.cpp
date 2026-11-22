// Fading out a pose offset. When a player's animation is switched, the difference between the old and the new
// pose is saved (+860.., by player_pose_diff); while the blend clock runs, a shrinking share of it is added back to
// the pose floats so the switch does not jump.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

// Player record.
constexpr uint32_t kBlendClock = 72;      // u16: whole frames; with the high byte of +74 an 8.8 fixed-point clock
constexpr uint32_t kBlendClockFraction = 74;
constexpr uint32_t kBlendStart = 76;      // s16: frame the blend started at
constexpr uint32_t kBlendLength = 78;     // s16: frames
constexpr uint32_t kPoseFloats = 128;     // the pose: 27 floats, 12 bytes not blended, then 39 floats
constexpr uint32_t kSavedOffsets = 860;   // the saved offsets, laid out like the pose
constexpr int32_t kFirstRun = 27, kSecondRun = 39;
constexpr uint32_t kSkippedBytes = 12;

constexpr float kTwoToThe32 = 0x1p32f;

// `float FPUL` of the original treats the value as signed; it adds 2^32 to negative ones to read them unsigned.
float unsigned_to_float(uint32_t value) {
    float result = static_cast<float>(static_cast<int32_t>(value));
    if (static_cast<int32_t>(value) < 0) result = result + kTwoToThe32;
    return result;
}

// pose[i] += offset[i] * weight over the two runs of pose floats (sub_0c0aa516).
void add_weighted_offsets(uint32_t player, float weight) {
    uint32_t pose = player + kPoseFloats;
    uint32_t offset = player + kSavedOffsets;
    for (int32_t i = 0; i < kFirstRun; ++i, pose += 4, offset += 4) {
        store<float>(pose, load<float>(offset) * weight + load<float>(pose));
    }
    pose += kSkippedBytes;
    offset += kSkippedBytes;
    for (int32_t i = 0; i < kSecondRun; ++i, pose += 4, offset += 4) {
        store<float>(pose, load<float>(offset) * weight + load<float>(pose));
    }
}

}  // namespace

// player_pose_add_fading_offset @0C0AA548: while the clock is before the blend's end, adds the saved offsets
// weighted by 1 - elapsed / length.
void pose_add_fading_offset(uint32_t player) {
    const uint32_t length = static_cast<uint32_t>(load<int16_t>(player + kBlendLength)) << 8;
    const uint32_t start = static_cast<uint32_t>(load<int16_t>(player + kBlendStart)) << 8;
    const uint32_t clock = (static_cast<uint32_t>(load<uint16_t>(player + kBlendClock)) << 8) |
                           (load<uint16_t>(player + kBlendClockFraction) >> 8);
    if (clock >= length + start) return;
    const float elapsed = unsigned_to_float(clock - start);
    const float fraction = elapsed / unsigned_to_float(length);
    add_weighted_offsets(player, 1.0f - fraction);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0AA548, player_pose_add_fading_offset, game::player::pose_add_fading_offset)
