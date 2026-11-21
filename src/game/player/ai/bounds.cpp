// Angle and speed bounds the AI uses for a player, chosen by the type (and id) of the entity it drives.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kEntityTypeOffset = 17;      // byte of an entity: type code
constexpr uint32_t kEntityLow = 120;            // float of an entity: lower bound of its range
constexpr uint32_t kEntityHigh = 124;           // float of an entity: upper bound of its range
constexpr int32_t kWideBound = 24575;           // angle bound of the standard sets (3/8 turn - 1)
constexpr int32_t kNarrowBound = 2047;          // angle bound of the small set (1/32 turn - 1)
constexpr float kSpeedBound = 9.0f;
constexpr float kDefaultRatio = 0x1.999998p-4f;  // game value 0.099999994 (one ulp below 0.1f)

// Offsets of the bound record the caller hands in.
constexpr uint32_t kBoundA = 0;                 // word: angle bound
constexpr uint32_t kBoundB = 4;                 // word: second angle bound (rescaled at the end)
constexpr uint32_t kBoundSpeed = 8;             // float
constexpr uint32_t kBoundC = 12;                // word: copy of the angle bound
constexpr uint32_t kBoundD = 16;                // word
constexpr uint32_t kBoundE = 20;                // float

// |value| as 16 bits, the way the original takes it (negative values are negated first).
uint32_t magnitude16(int32_t value) {
    return static_cast<uint32_t>(value >= 0 ? value : -value) & 0xFFFF;
}

}  // namespace

// Fills the bound record `bounds` for the player's entity: types 1, 24 and 26 (and some ids of type 16) get the wide
// bounds with a zero fourth word and a unit fifth float, types 80, 82 and 83 get the small bound in the fourth word and
// the speed bound in the fifth float, other types leave the record alone. Then, whatever the type, the second angle
// bound is replaced when its magnitude, weighted by the entity's range width (0.1 when the range is empty), exceeds
// the first one's: the new value is the first bound divided by that width.
void bounds_by_type(uint32_t player, uint32_t /*unused*/, uint32_t bounds) {
    const uint32_t entity = load<uint32_t>(player);
    const uint32_t type = load<uint8_t>(entity + kEntityTypeOffset);
    bool wide = false, narrow = false;
    if (type == 16) {
        const uint32_t id = load<uint32_t>(load<uint32_t>(player));
        wide = id == 514 || id == 511 || id == 515 || id == 516 || id == 519;
    } else if (type == 1 || type == 26 || type == 24) {
        wide = true;
    } else if (type == 80 || type == 82 || type == 83) {
        narrow = true;
    }
    if (wide) {
        store<uint32_t>(bounds + kBoundC, kWideBound);
        store<uint32_t>(bounds + kBoundA, kWideBound);
        store<uint32_t>(bounds + kBoundB, kNarrowBound);
        store<float>(bounds + kBoundSpeed, kSpeedBound);
        store<uint32_t>(bounds + kBoundD, 0);
        store<float>(bounds + kBoundE, 1.0f);
    } else if (narrow) {
        store<uint32_t>(bounds + kBoundC, kWideBound);
        store<uint32_t>(bounds + kBoundA, kWideBound);
        store<uint32_t>(bounds + kBoundB, kNarrowBound);
        store<float>(bounds + kBoundSpeed, kSpeedBound);
        store<uint32_t>(bounds + kBoundD, kNarrowBound);
        store<float>(bounds + kBoundE, kSpeedBound);
    }

    const uint32_t current = load<uint32_t>(player);
    const float high = load<float>(current + kEntityHigh);
    const float low = load<float>(current + kEntityLow);
    const float ratio = high > low ? high - low : kDefaultRatio;
    const int32_t firstBound = load<int32_t>(bounds + kBoundA);
    const int32_t secondBound = load<int32_t>(bounds + kBoundB);
    const float first = static_cast<float>(static_cast<int32_t>(magnitude16(firstBound)));
    const float second = static_cast<float>(static_cast<int32_t>(magnitude16(secondBound))) * ratio;
    if (second > first) {
        const int32_t value = load<int32_t>(bounds + kBoundA);
        const uint32_t scaled = value >= 0 ? (static_cast<uint32_t>(value) & 0xFFFF)
                                           : 0u - (static_cast<uint32_t>(-value) & 0xFFFF);
        const float quotient = static_cast<float>(static_cast<int32_t>(scaled)) / ratio;
        store<uint32_t>(bounds + kBoundB, op_ftrc(quotient));
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C067E10, ai_bounds_by_type, game::player::bounds_by_type)
