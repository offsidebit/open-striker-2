// A 16-bit blend of two integers by a ratio of two floats, used by the pose update (0C0F77C0).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "gfx/vector_unit.h"

namespace vs2::game::math {

// util_lerp_u16_by_ratio @0C0F7D22: (a * (total - part) + b * part) / trunc(total), truncated to 16 bits. Its
// register moves are single moves only with FPSCR.SZ = 0, which its one caller (0C0F77C0, audited) always has.
uint32_t lerp_u16_by_ratio(int32_t a, int32_t b, float total, float part) {
    gfx::vector_unit::require_single_moves("util_lerp_u16_by_ratio");
    const float weighted = static_cast<float>(a) * (total - part) + static_cast<float>(b) * part;
    const int32_t divisor = static_cast<int32_t>(op_ftrc(total));
    return static_cast<uint16_t>(op_ftrc(weighted / static_cast<float>(divisor)));
}

}  // namespace vs2::game::math

VS2_GAME_FUNCTION(0x0C0F7D22, util_lerp_u16_by_ratio, game::math::lerp_u16_by_ratio)
