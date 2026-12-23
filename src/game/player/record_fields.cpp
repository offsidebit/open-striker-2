// One-field getters and setters of player records, and the pose block difference.
#include <cstdint>
#include "abi.h"
#include "guest.h"
#include "last_float.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPoseSize = 0x45;      // floats in a pose block
constexpr uint32_t kPoseSource = 0x194;   // pose block that is subtracted from...
constexpr uint32_t kPoseBase = 0x80;      // ...this one,
constexpr uint32_t kPoseDelta = 0x35C;    // and the difference is stored here

}  // namespace

// A 24-bit value built from half-words at +0x48 and +0x4A (shifted down 8 bits), raised to at least 0x100 and then
// capped at the half-word at +0x46 shifted up 8 bits.
uint32_t clamped_value(uint32_t record) {
    constexpr uint32_t kMinimum = 0x100;
    const uint32_t cap = static_cast<uint32_t>(load<uint16_t>(record + 70)) << 8;
    const uint32_t high = load<uint16_t>(record + 72);
    const uint32_t low = load<uint16_t>(record + 74);
    uint32_t value = ((high << 16) | low) >> 8;
    if (value < kMinimum) value = kMinimum;
    if (value > cap) value = cap;
    return value;
}

// Sets the byte at +0x5E when the byte at +0x0C is below 25 and bit 8 of the word at +0x18 is set; clears it
// otherwise.
void update_flag_0x5e(uint32_t record) {
    constexpr int8_t kLimit = 25;
    constexpr uint32_t kBit = 0x8;
    store<uint8_t>(record + 94, 0);
    if (load<int8_t>(record + 12) >= kLimit) return;
    if ((load<uint32_t>(record + 24) & kBit) != kBit) return;
    store<uint8_t>(record + 94, 1);
}

// Stores a float at +0x4A4 and clears bit 0x100 of the flags word at +0x18.
void set_value_0x4a4_clear_flag_0x100(uint32_t record, float value) {
    constexpr uint32_t kFlagsOffset = 0x18;
    constexpr uint32_t kClearMask = 0xFFFFFEFF;  // everything but bit 0x100
    set_last_float(value);
    store<float>(record + 0x4A4, value);
    store<uint32_t>(record + kFlagsOffset, load<uint32_t>(record + kFlagsOffset) & kClearMask);
}

// Stores two floats at +0x494 and +0x498.
void set_pair_0x494(uint32_t record, float first, float second) {
    store<float>(record + 0x494, first);
    store<float>(record + 0x498, second);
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

VS2_GAME_FUNCTION(0x0C0A878C, player_clamped_fixed_value, game::player::clamped_value)
VS2_GAME_FUNCTION(0x0C0AA7EA, player_update_slot_flag_5e, game::player::update_flag_0x5e)
VS2_GAME_FUNCTION(0x0C0DAE38, player_set_value_4a4_clear_flag_100, game::player::set_value_0x4a4_clear_flag_0x100)
VS2_GAME_FUNCTION(0x0C0DAE46, player_set_pair_0x494, game::player::set_pair_0x494)
VS2_GAME_FUNCTION(0x0C0AA4F4, player_pose_diff, game::player::pose_diff)
