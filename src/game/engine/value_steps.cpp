// Small scalar helpers: stepping a 16-bit value toward a target by a bounded amount, and an unsigned comparison.
#include <cstdint>
#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
// Moves `current` toward `target` by at most `limit` (compared on the signed
// 16-bit difference): returns `target` when it is closer than `limit`,
// otherwise current +/- limit in the direction of the target. All 32 bits of
// the result are significant.
uint32_t step_toward(uint32_t current, uint32_t target, int32_t limit) {
    const int32_t delta = static_cast<int16_t>(target - current);
    const int32_t distance = static_cast<int32_t>(static_cast<uint32_t>(delta >= 0 ? delta : -delta) & 0xFFFF);
    if (distance < limit) return target;
    return delta >= 0 ? current + static_cast<uint32_t>(limit) : current - static_cast<uint32_t>(limit);
}

// Same stepping, with the result truncated to 16 bits.
uint32_t step_toward_u16(uint32_t current, uint32_t target, int32_t limit) {
    return step_toward(current, target, limit) & 0xFFFF;
}

// 1 when b >= a (unsigned), else 0.
int not_greater_u32(uint32_t a, uint32_t b) { return a > b ? 0 : 1; }

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C05ABAA, s16_step_toward, game::engine::step_toward)
VS2_GAME_FUNCTION(0x0C05AB7C, s16_step_toward_masked, game::engine::step_toward_u16)
VS2_GAME_FUNCTION(0x0C0793AE, util_ge_u32, game::engine::not_greater_u32)
