// One-field getters, setters and predicates on player-related records.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTeamPointer = 0xD00;  // pointer to the team record, in the record the caller passes

constexpr uint32_t kPoseSize = 0x45;      // floats in a pose block
constexpr uint32_t kPoseSource = 0x194;   // pose block that is subtracted from...
constexpr uint32_t kPoseBase = 0x80;      // ...this one,
constexpr uint32_t kPoseDelta = 0x35C;    // and the difference is stored here

}  // namespace

// True when the byte at +0x2FE of the record that +4 points to is at least 0x47 (71).
bool byte_0x2fe_at_least_71(uint32_t record) {
    constexpr uint32_t kThresholdByte = 0x2FE;
    constexpr uint32_t kThreshold = 71;
    const uint32_t target = load<uint32_t>(record + 4);
    return load<uint8_t>(target + kThresholdByte) >= kThreshold;
}

// Stores a float at +0x4A4 and clears bit 0x100 of the flags word at +0x18.
void set_value_0x4a4_clear_flag_0x100(uint32_t record, float value) {
    constexpr uint32_t kFlagsOffset = 0x18;
    constexpr uint32_t kClearMask = 0xFFFFFEFF;  // everything but bit 0x100
    store<float>(record + 0x4A4, value);
    store<uint32_t>(record + kFlagsOffset, load<uint32_t>(record + kFlagsOffset) & kClearMask);
}

// Stores two floats at +0x494 and +0x498.
void set_pair_0x494(uint32_t record, float first, float second) {
    store<float>(record + 0x494, first);
    store<float>(record + 0x498, second);
}

// An empty action: always reports 1.
int32_t always_one() { return 1; }

// The 16-bit value (word at +0x84 plus a half turn).
uint32_t angle16_biased(uint32_t record) {
    constexpr uint32_t kHalfTurn = 0x8000;
    return (load<uint32_t>(record + 0x84) + kHalfTurn) & 0xFFFF;
}

// True when the signed half-word at +0x7C of the team record (pointer at +0xD00) is at least 0x3FFF in magnitude.
bool turning_fast(uint32_t record) {
    constexpr uint32_t kTurnRateOffset = 0x7C;
    constexpr int32_t kFastTurn = 0x3FFF;
    const uint32_t team = load<uint32_t>(record + kTeamPointer);
    const int32_t rate = load<int16_t>(team + kTurnRateOffset);
    const int32_t magnitude = (rate >= 0 ? rate : -rate) & 0xFFFF;
    return magnitude >= kFastTurn;
}

// delta[i] = source[i] - base[i] over the 0x45 floats of a pose block.
void pose_diff(uint32_t record) {
    for (uint32_t i = 0; i < kPoseSize; ++i) {
        const float source = load<float>(record + kPoseSource + 4 * i);
        const float base = load<float>(record + kPoseBase + 4 * i);
        store<float>(record + kPoseDelta + 4 * i, source - base);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C09CB84, player_target_action_code_ge_71, game::player::byte_0x2fe_at_least_71)
VS2_GAME_FUNCTION(0x0C0AA4F4, player_pose_diff, game::player::pose_diff)
VS2_GAME_FUNCTION(0x0C0DAE38, player_set_value_4a4_clear_flag_100, game::player::set_value_0x4a4_clear_flag_0x100)
VS2_GAME_FUNCTION(0x0C0DAE46, player_set_pair_0x494, game::player::set_pair_0x494)
VS2_GAME_FUNCTION(0x0C0DECCC, player_action_always_one, game::player::always_one)
VS2_GAME_FUNCTION(0x0C0E4EEC, player_get_angle16_biased, game::player::angle16_biased)
VS2_GAME_FUNCTION(0x0C0E50C4, player_is_turning_fast, game::player::turning_fast)
