// Region tests, code mappings and small clamps used by player and ball logic. Where the original name is only a
// guess the field/zone meaning is stated as unknown.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {

// True when (x, z) lies in the band 38.57 <= |x| <= 52.2 with |z| <= 17.6 (a rectangle off the pitch centre; what it
// stands for in the game is not known).
bool in_side_rectangle(float x, float z) {
    constexpr float kInnerX = 38.56999969482422f;
    constexpr float kHalfWidthZ = 17.599998474121094f;
    constexpr float kOuterX = 52.19999694824219f;
    if (kInnerX > std::fabs(x)) return false;
    if (std::fabs(z) > kHalfWidthZ) return false;
    return !(std::fabs(x) > kOuterX);
}

// Corner-shaped region test: |x| >= 45.013, |z| >= 9.1 and |x| not beyond a limit that shrinks linearly with |z|
// (52.5 - (|z| + 3.785) * 0.198).
bool in_corner_zone(float x, float z) {
    constexpr float kMinX = 45.01287841796875f;
    constexpr float kMinZ = 9.09999942779541f;
    constexpr float kZOffset = 3.7849998474121094f;
    constexpr float kSlope = 0.19815059006214142f;
    constexpr float kMaxX = 52.5f;
    const float absX = std::fabs(x);
    const float absZ = std::fabs(z);
    if (kMinX > absX) return false;
    if (kMinZ > absZ) return false;
    const float shifted = absZ + kZOffset;
    const float limit = kMaxX - shifted * kSlope;
    return !(limit > absX);
}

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

// Maps action code 5, 10, 11 to 1, 2, 3; every other code (4 included) to 0.
uint32_t action_class(uint32_t code) {
    switch (code) {
        case 5: return 1;
        case 10: return 2;
        case 11: return 3;
        default: return 0;
    }
}

// True for action codes 0, 4, 10 and 12.
bool action_is_passive(uint32_t code) { return code == 0 || code == 4 || code == 10 || code == 12; }

// Records an action request in the ball state: clears the word at +0x1DC and sets the one after it to 1, stores the
// three parameters and sets the flag byte at +0x16.
void set_action_request(uint32_t ball, uint32_t code, uint32_t param, uint32_t extra) {
    constexpr uint32_t kRequest = 0x1DC;
    store<uint32_t>(ball + kRequest, 0);
    store<uint32_t>(ball + kRequest + 4, 1);
    store<uint32_t>(ball + kRequest - 4, code);
    store<uint32_t>(ball + kRequest + 8, extra);
    store<uint32_t>(ball + kRequest + 12, param);
    store<uint32_t>(ball + kRequest + 16, param);
    store<uint8_t>(ball + 22, 1);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A206C, player_in_side_rectangle, game::player::in_side_rectangle)
VS2_GAME_FUNCTION(0x0C0A487A, player_in_corner_zone, game::player::in_corner_zone)
VS2_GAME_FUNCTION(0x0C0A878C, player_clamped_fixed_value, game::player::clamped_value)
VS2_GAME_FUNCTION(0x0C0AA7EA, player_update_slot_flag_5e, game::player::update_flag_0x5e)
VS2_GAME_FUNCTION(0x0C0B4344, player_action_class, game::player::action_class)
VS2_GAME_FUNCTION(0x0C0B46E4, player_action_is_passive, game::player::action_is_passive)
VS2_GAME_FUNCTION(0x0C0B5A5A, ball_set_action_request, game::player::set_action_request)
