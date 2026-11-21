// Per-part settings of a player's animation record: a mask of body-part groups (the same kind of group bits as the
// pose copy of the animation probe uses, e.g. 0x80000000, 0x04000000, 0x02000000) with three 16-bit values and a
// float. What the values mean for the parts is not established.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {

// Stores the part mask (+0x54), the three 16-bit values (+0x58, +0x5A, and the fifth argument, a stack word, at
// +0x5C) and the float (+0x60), in that order.
void player_set_part_values(uint32_t record, uint32_t mask, uint32_t first, uint32_t second, float value) {
    constexpr uint32_t kMask = 0x54;
    constexpr uint32_t kFirst = 0x58, kSecond = 0x5A, kThird = 0x5C;  // 16-bit
    constexpr uint32_t kValue = 0x60;
    const uint16_t third = stack_argument<uint16_t>(0);
    store<uint32_t>(record + kMask, mask);
    store<uint16_t>(record + kFirst, static_cast<uint16_t>(first));
    store<uint16_t>(record + kSecond, static_cast<uint16_t>(second));
    store<uint16_t>(record + kThird, third);
    store<float>(record + kValue, value);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DAE1E, player_set_part_values, game::player::player_set_part_values)
