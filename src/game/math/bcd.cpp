// Binary-coded decimal.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::math {
namespace {}  // namespace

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

// The packed decimal of `value` (one decimal digit per nibble, lowest first): the inverse of math_bcd_to_int. The
// digits come from math_mod_int / math_div_int by 10 until the quotient is 0 (so 0 gives 0, and a negative value
// gives the remainders' two's-complement digits, as in the original). MACL is saved and restored around the digit
// multiplications, as the original does.
int32_t math_int_to_bcd(int32_t value) {
    constexpr int32_t kDecimalBase = 10;
    constexpr uint32_t kNibbleBits = 4;
    const SavedMacl savedMacl;
    uint32_t bcd = 0, weight = 1;   // 32-bit wrapping arithmetic, as the original's
    do {
        bcd += multiply_32(static_cast<uint32_t>(game_mod(value, kDecimalBase)), weight);
        value = game_div(value, kDecimalBase);
        weight <<= kNibbleBits;
    } while (value != 0);
    return static_cast<int32_t>(bcd);
}

}  // namespace vs2::game::math

VS2_GAME_FUNCTION(0x0C092FD6, math_bcd_to_int, game::math::math_bcd_to_int)
VS2_GAME_FUNCTION(0x0C09300E, math_bcd_time_div_mod, game::math::math_int_to_bcd)
