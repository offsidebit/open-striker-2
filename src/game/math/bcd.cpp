// Binary-coded decimal.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::math {
namespace {

}  // namespace

// The value of the packed decimal `bcd` (one decimal digit per nibble, lowest first). The original saves and
// restores MACL around its digit multiplications, so the caller's MACL is kept.
int32_t math_bcd_to_int(int32_t bcd) {
    constexpr int32_t kNibbleBase = 16;
    constexpr uint32_t kDecimalBase = 10, kDigitMask = 0xF;
    uint32_t value = 0, weight = 1;   // 32-bit wrapping arithmetic, as the original's
    do {
        value += (static_cast<uint32_t>(bcd) & kDigitMask) * weight;
        bcd = game_div(bcd, kNibbleBase);
        weight *= kDecimalBase;
    } while (bcd != 0);
    return static_cast<int32_t>(value);
}

}  // namespace vs2::game::math

VS2_GAME_FUNCTION(0x0C092FD6, math_bcd_to_int, game::math::math_bcd_to_int)
