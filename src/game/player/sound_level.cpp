// A 0..127 sound level derived from a clock-like float and an offset, broadcast to the sound channels.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kClockFloat = 0x0C2E2090;     // float; divided by 256 it is the level before the offset
constexpr uint32_t kLevelCeiling = 0x0C2DB4E2;   // signed byte: the level never exceeds it
constexpr uint32_t kBroadcastA6 = 0x0C12517E;    // snd_broadcast_command_a6(value)
constexpr uint32_t kBroadcast10A5 = 0x0C1250F8;  // snd_broadcast_command_10a5(value), tail-called

}  // namespace

// snd_send_level @0C095178: stores `offset` at +24 of `record`, then sends the level
//   clamp(clamp(clock / 256, 1, 27) - offset + 100, 0, 127), limited to the ceiling byte,
// to the sound channels with both broadcast commands. The original loads a constant 1 into the lower bound
// register and tests it, so only the "lower bound is 1" arm of its code is reachable.
void send_sound_level(uint32_t record, int32_t offset) {
    constexpr float kClockScale = 256.0f;
    constexpr int32_t kBandLow = 1;
    constexpr int32_t kBandHigh = 27;
    constexpr int32_t kLevelBase = 100;
    constexpr int32_t kLevelMax = 127;
    constexpr uint32_t kRecordOffset = 24;

    int32_t band = op_ftrc(load<float>(kClockFloat) / kClockScale);
    if (kBandLow > band) {
        band = kBandLow;
    } else if (!(kBandHigh >= band)) {
        band = kBandHigh;
    }
    const int32_t raw = band - offset + kLevelBase;
    int32_t level = raw < 0 ? 0 : (raw > kLevelMax ? kLevelMax : raw);
    const int32_t ceiling = load<int8_t>(kLevelCeiling);
    store<int32_t>(record + kRecordOffset, static_cast<uint32_t>(offset));
    if (level > ceiling) level = ceiling;
    {
        GuestFrame frame(8);  // saved register and return address
        call_game<void>(kBroadcastA6, static_cast<uint32_t>(level));
    }
    tail_call_game<void>(kBroadcast10A5, static_cast<uint32_t>(level));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C095178, snd_send_level, game::player::send_sound_level)
