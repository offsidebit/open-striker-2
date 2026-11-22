// Position of a pair-table row of a player: the midpoint of its two slots, in the plane and in three dimensions.
#include <cstdint>
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

// Pair table shared with pair_metric (ai/state.cpp), see player.h.
constexpr uint32_t kPairTable = refs::kPairTable;
constexpr uint32_t kSlotMaskTable = refs::kSlotMaskTable;
constexpr uint32_t kPlayerSlotMask = 0x20;       // word in the player: bit set of active slots
constexpr uint32_t kSlotArray = refs::kSlotArray;
constexpr uint32_t kSlotStride = refs::kSlotStride;
constexpr uint32_t kSlotX = 0x30;
constexpr uint32_t kSlotZ = 0x38;

}  // namespace

// Midpoint (x, z) of the two slots of a pair-table row, or the single slot's position when both indices are equal.
// Returns 0 when the player's slot mask does not include the row's second slot.
int32_t pair_midpoint(uint32_t player, uint32_t pairIndex, uint32_t outX, uint32_t outZ) {
    constexpr float kHalf = 0.5f;
    const uint32_t row = kPairTable + pairIndex * 8;
    const uint32_t first = load<uint32_t>(row);
    const uint32_t second = load<uint32_t>(row + 4);
    if ((load<uint32_t>(kSlotMaskTable + second * 4) & load<uint32_t>(player + kPlayerSlotMask)) == 0) return 0;
    const uint32_t slotA = player + kSlotArray + first * kSlotStride;
    float x = load<float>(slotA + kSlotX);
    float z = load<float>(slotA + kSlotZ);
    if (first != second) {
        const uint32_t slotB = player + kSlotArray + second * kSlotStride;
        x = (x + load<float>(slotB + kSlotX)) * kHalf;
        z = (z + load<float>(slotB + kSlotZ)) * kHalf;
    }
    store<float>(outX, x);
    store<float>(outZ, z);
    return 1;
}

// The same pair-table lookup in three dimensions: (x, y, z) of the row's first slot, or the midpoint of both slots
// when they differ; the third output pointer is the caller's fifth argument. Returns 0 (writing nothing) when the
// player's slot mask does not include the row's second slot.
int32_t pair_midpoint3(uint32_t player, uint32_t pairIndex, uint32_t outX, uint32_t outY) {
    constexpr float kHalf = 0.5f;
    constexpr uint32_t kSlotY = 0x34;
    const uint32_t outZ = stack_argument(0);
    const uint32_t row = kPairTable + pairIndex * 8;
    const uint32_t second = load<uint32_t>(row + 4);
    if ((load<uint32_t>(kSlotMaskTable + second * 4) & load<uint32_t>(player + kPlayerSlotMask)) == 0) return 0;
    const uint32_t first = load<uint32_t>(row);
    const uint32_t slotA = player + kSlotArray + first * kSlotStride;
    float x = load<float>(slotA + kSlotX);
    float y = load<float>(slotA + kSlotY);
    float z = load<float>(slotA + kSlotZ);
    if (first != second) {
        const uint32_t slotB = player + kSlotArray + second * kSlotStride;
        x = (x + load<float>(slotB + kSlotX)) * kHalf;
        y = (y + load<float>(slotB + kSlotY)) * kHalf;
        z = (z + load<float>(slotB + kSlotZ)) * kHalf;
    }
    store<float>(outX, x);
    store<float>(outY, y);
    store<float>(outZ, z);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07BD98, ai_pair_midpoint, game::player::pair_midpoint)
VS2_GAME_FUNCTION(0x0C07BCC0, ai_pair_midpoint3, game::player::pair_midpoint3)
