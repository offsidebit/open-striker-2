// Per-axis motion scale factors of the player code.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// The four lookup tables: three entries per team mode for the first two, nine per mode (3x3 by the two keys) for
// the last two.
constexpr uint32_t kTableFirstA = 0x0C16E3BC, kTableFirstB = 0x0C16E3DD;
constexpr uint32_t kTableSecondA = 0x0C16E3FE, kTableSecondB = 0x0C16E461;

constexpr int32_t kScaleFixed = 127;     // table value: use the team's float +320 unchanged
constexpr int32_t kScaleWide = 41;       // table value: use 41.5
constexpr int32_t kScaleTeam = -126;     // table value: use the team's float +364 unchanged
constexpr uint32_t kTeamBase = 3328;

}  // namespace

// Fills the four scale floats of the player's team record (+464, +468, +456, +460) from the speed float (+52) of the
// object `record` points to and four signed table bytes picked by the team's mode byte (+18) and the two key bytes
// (+70/+71) of `keys`. The direction of the object (its byte +58 when the float +32 of `keys` is positive, else +59)
// flips the sign of the two signed scales. A table value of 127 or 41 gives the team float +320 or 41.5 times the
// speed, -126 gives the team float +364 times it, 0 gives zero and any other value multiplies the speed (and the
// sign) by the value itself.
void player_compute_motion_scales(uint32_t keys, uint32_t player) {
    constexpr uint32_t kKeysRecord = 0, kKeysRate = 32, kKeysFirst = 70, kKeysSecond = 71;
    constexpr uint32_t kTeamMode = 18, kRecordForward = 58, kRecordBackward = 59, kRecordSpeed = 52;
    constexpr uint32_t kTeamUnit = 320, kTeamAlt = 364;
    constexpr uint32_t kOutFirst = 464, kOutSecond = 468, kOutThird = 456, kOutFourth = 460;
    constexpr uint32_t kFrameBytes = 16;
    const float kWide = float_from_bits(0x42260000);  // 41.5
    const GuestFrame frame(kFrameBytes);
    const uint32_t team = load<uint32_t>(player + kTeamBase);
    const int32_t mode = load<int8_t>(team + kTeamMode);
    const uint32_t record = load<uint32_t>(keys + kKeysRecord);
    const bool forward = load<float>(keys + kKeysRate) > 0.0f;
    const int8_t direction = load<int8_t>(record + (forward ? kRecordForward : kRecordBackward));
    const uint32_t mode_index = static_cast<uint8_t>(mode);
    const float sign = direction == 0 ? -1.0f : 1.0f;
    const int32_t key_a = load<int8_t>(keys + kKeysFirst);
    const int32_t key_b = load<int8_t>(keys + kKeysSecond);

    // The first two tables are indexed by 3 * mode + key A, the last two by 9 * mode + 3 * key A + key B.
    store<uint32_t>(frame[0], static_cast<uint32_t>(key_a));
    const int32_t first = load<int8_t>(kTableFirstA + 3 * mode_index + static_cast<uint32_t>(key_a));
    const int32_t second = load<int8_t>(kTableFirstB + 3 * mode_index + static_cast<uint32_t>(key_a));
    store<uint32_t>(frame[0], 9 * mode_index);
    const uint32_t cell = 9 * mode_index + static_cast<uint32_t>(3 * key_a + key_b);
    const int32_t third = load<int8_t>(kTableSecondA + cell);
    const int32_t fourth = load<int8_t>(kTableSecondB + cell);
    const float speed = load<float>(record + kRecordSpeed);

    // Scales that follow the plain pattern: 127 and 41 pick a fixed factor, anything else the value itself.
    const auto plain = [&](int32_t value, uint32_t out) {
        if (value == kScaleFixed)
            store<float>(team + out, speed * load<float>(team + kTeamUnit));
        else if (value == kScaleWide)
            store<float>(team + out, speed * kWide);
        else
            store<float>(team + out, speed * static_cast<float>(value));
    };
    // Scales that can go either way: -126 takes the second team float, 0 zeroes, anything else is signed.
    const auto signed_scale = [&](int32_t value, uint32_t out) {
        if (value == kScaleTeam) {
            store<float>(team + out, speed * load<float>(team + kTeamAlt));
        } else if (value == 0) {
            store<float>(team + out, speed * 0.0f);
        } else {
            store<float>(team + out, speed * sign * static_cast<float>(value));
        }
    };
    plain(first, kOutFirst);
    signed_scale(second, kOutSecond);
    plain(third, kOutThird);
    signed_scale(fourth, kOutFourth);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F05A8, player_compute_motion_scales, game::player::player_compute_motion_scales)
