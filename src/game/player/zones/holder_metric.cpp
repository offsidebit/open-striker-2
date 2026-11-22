// A distance-based value relative to the match's owning player (the player whose number is the match state's +0x50).
#include <cmath>
#include <cstdint>
#include <cstring>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;
constexpr uint32_t kCoincidentSquaredBits = 0x33D6BF94;  // 1e-7: squared distances below it count as zero

// The planar distance between two players; the game squares the z difference first.
float distance_between(uint32_t from, uint32_t to) {
    const float dx = load<float>(from + kPlayerX) - load<float>(to + kPlayerX);
    const float dz = load<float>(from + kPlayerZ) - load<float>(to + kPlayerZ);
    const float dzSquared = dz * dz;
    const float squared = dx * dx + dzSquared;
    return float_from_bits(kCoincidentSquaredBits) > squared ? 0.0f : std::sqrt(squared);
}

}  // namespace

// player_owner_value(owner), plus the distance from `second` to the owner when the two players have different slot bytes
// (+0x0C) and `second` is not farther from the owner than `first`; at least 2. The original first compares the owner's
// AI float +0xFC with the second player's AI float +0xF8, but both of its arms do the same thing.
float player_owner_distance_value(uint32_t first, uint32_t second, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 32;  // r11..r13, fr12..fr15 and pr
    constexpr uint32_t kOwnerValue = 0x0C0E45E4;  // player_owner_value(player) -> float
    constexpr uint32_t kStateOwner = 0x50;        // word of the match state: the owning player's number
    constexpr uint32_t kPlayerSlot = 0x0C;        // s8
    constexpr float kMinimum = 2.0f;

    const GuestFrame frame(kFrameBytes);
    const MatchContext match(context);
    const uint32_t owner = match.player(static_cast<int32_t>(load<uint32_t>(match.state() + kStateOwner)));
    const float firstDistance = distance_between(first, owner);
    const float secondDistance = distance_between(second, owner);
    float value;
    if (load<int8_t>(first + kPlayerSlot) == load<int8_t>(second + kPlayerSlot) || secondDistance > firstDistance) {
        value = call_game<float>(kOwnerValue, owner);
    } else {
        // Recomputed, and kept pushed across the call as the original does.
        const float distance = distance_between(second, owner);
        uint32_t bits;
        std::memcpy(&bits, &distance, sizeof bits);
        const PushedWords saved{bits};
        value = distance + call_game<float>(kOwnerValue, owner);
    }
    return kMinimum > value ? kMinimum : value;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DC244, player_owner_distance_value, game::player::player_owner_distance_value)
