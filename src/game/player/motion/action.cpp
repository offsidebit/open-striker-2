// Small helpers of the action code: event offsets of an action, the arc check on the facing angle and the speed
// factor of a player.
#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "player/context.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kEventOffsetTable = 0x0C16E060;  // 8 bytes per action code: two floats
constexpr uint32_t kOffsetFunction = 0x0C0F2A02;    // player_action_event_offset(record, code, &x, &y)
constexpr uint32_t kTeamStoredX = 464, kTeamStoredY = 468, kTeamStoredX2 = 456, kTeamStoredY2 = 460;  // floats
constexpr uint32_t kTeamLatch = 185;                // byte in a team record

}  // namespace

// Whether the 16-bit angle difference between `angle` and the record's reference (+0x50 + 4 * team side byte) is
// smaller than the arc `degrees` (clamped to [-90, 90], plus 90) converted to game angle units (65536 / 360).
int32_t player_angle_inside_arc(uint32_t record, uint32_t angle, float side, float degrees) {
    constexpr uint32_t kReferences = 80;           // words, indexed by a side byte
    constexpr uint32_t kSideByteHigh = 58, kSideByteLow = 59;
    constexpr uint32_t kLimitTable = 0x0C1024F0;   // 90.0f, then -90.0f
    const float units = float_from_bits(0x43360B60);  // 182.044434, the game's angle units per degree
    const float zero = 0.0f;
    const uint32_t sideByte = side > zero ? kSideByteHigh : kSideByteLow;
    int32_t difference = static_cast<int16_t>(
        angle - load<uint32_t>(record + kReferences + 4 * static_cast<uint32_t>(load<int8_t>(record + sideByte))));
    if (difference < 0) difference = -difference;
    const uint32_t magnitude = static_cast<uint16_t>(difference);
    const float high = load<float>(kLimitTable);
    const float low = load<float>(kLimitTable + 4);
    float value = degrees;
    if (!(low > high)) {
        if (low > value) {
            value = low;
        } else if (value > high) {
            value = high;
        }
    } else {
        if (high > value) {
            value = high;
        } else if (value > low) {
            value = low;
        }
    }
    value += high;
    value *= units;
    return static_cast<int32_t>(magnitude) < static_cast<int32_t>(op_ftrc(value)) ? 1 : 0;
}

// The x and z offsets of an action's event point for a record: a row of the offset table scaled by the facing sign
// and by the team's size (actions 7 and 8 add half of the record's +52 value first).
void player_action_event_offset(uint32_t record, int32_t code, uint32_t outX, uint32_t outZ, ContextPointer context) {
    constexpr uint32_t kFacing = 32, kTeamByte = 9, kHalfWidth = 52, kTeamSize = 76;
    const MatchContext ctx(context);
    const float sign = load<float>(record + kFacing) > 0.0f ? 1.0f : -1.0f;
    const uint32_t row = kEventOffsetTable + 8 * static_cast<uint32_t>(code);
    float x;
    if (code == 7 || code == 8) {
        const uint32_t team = ctx.team(load<uint8_t>(record + kTeamByte));
        const float base = load<float>(record + kHalfWidth) / (1.0f + 1.0f);
        x = load<float>(row + 4) * load<float>(team + kTeamSize) + base;
    } else {
        const float scale = load<float>(row + 4);
        x = load<float>(ctx.team(load<uint8_t>(record + kTeamByte)) + kTeamSize) * scale;
    }
    store<float>(outX, x);
    store<float>(outZ, load<float>(row) * sign);
}

// Computes the event offset of an action for the record and stores it in the player's team record (+464/+468 and
// +456/+460), together with a latch byte (+185: 1 for actions 1 and 3, 0 for 0, 2 and 4..6).
void player_action_record_event(uint32_t record, uint32_t player, int32_t code, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 20;  // r13, pr and 12 bytes of locals
    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[8], static_cast<uint32_t>(code));
    const uint32_t team = load<uint32_t>(player + Player::kTeamPointer);
    call_game<void>(kOffsetFunction, record, static_cast<uint32_t>(code), frame[0], frame[4], context);
    const int32_t stored = static_cast<int32_t>(load<uint32_t>(frame[8]));
    if (stored == 1 || stored == 3) {
        store<uint8_t>(team + kTeamLatch, 1);
    } else if (stored == 0 || stored == 2 || stored == 4 || stored == 5 || stored == 6) {
        store<uint8_t>(team + kTeamLatch, 0);
    }
    store<float>(team + kTeamStoredX, load<float>(frame[0]));
    store<float>(team + kTeamStoredY, load<float>(frame[4]));
    store<float>(team + kTeamStoredX2, load<float>(frame[0]));
    store<float>(team + kTeamStoredY2, load<float>(frame[4]));
}

// Speed factor of a player: the team's +252 value times (random + 2 when the value is under 20, else random + 1.5),
// limited to 5..100.
float player_speed_factor(uint32_t player) {
    constexpr uint32_t kTeamValue = 252;
    constexpr uint32_t kFrameBytes = 8;  // saved fr15 and pr
    constexpr float kLowValue = 20.0f, kBonusLow = 2.0f, kBonusHigh = 1.5f, kMin = 5.0f, kMax = 100.0f;
    const GuestFrame frame(kFrameBytes);
    const float value = load<float>(load<uint32_t>(player + Player::kTeamPointer) + kTeamValue);
    float bonus;
    float random;
    if (kLowValue > value) {
        random = call::rand_float_abs();
        bonus = kBonusLow;
    } else {
        random = call::rand_float_abs();
        bonus = kBonusHigh;
    }
    float result = value * (random + bonus);
    if (kMin > result) result = kMin;
    if (result > kMax) result = kMax;
    return result;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C102404, player_angle_inside_arc, game::player::player_angle_inside_arc)
VS2_GAME_FUNCTION(0x0C0F2A02, player_action_event_offset, game::player::player_action_event_offset)
VS2_GAME_FUNCTION(0x0C0F2990, player_action_record_event, game::player::player_action_record_event)
VS2_GAME_FUNCTION(0x0C0F9166, player_speed_factor, game::player::player_speed_factor)
