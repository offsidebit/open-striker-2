// Interpolation helpers of the HUD's fades: a 16-bit value moved from `to` towards `from` by the 8.8 weight a record
// keeps at +4, the same for 8-bit values, and a two-term float blend.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {

// hud_word_diff_packed: to + (from - to) * weight / 256, with the 16-bit values zero-extended, the weight the u16
// at record + 4 and the division rounded towards zero (the original adds 255 to a negative product before shifting).
// MACL is saved and restored.
uint32_t blend_word(uint32_t record, uint32_t from, uint32_t to) {
    constexpr uint32_t kNegativeRound = 255;
    SavedMacl savedMacl;
    const uint32_t base = to & 0xFFFF;
    const uint32_t difference = (from & 0xFFFF) - base;
    const uint32_t weight = load<uint16_t>(record + 4);
    int32_t product = static_cast<int32_t>(multiply_32(difference, weight));
    if (product < 0) product = static_cast<int32_t>(static_cast<uint32_t>(product) + kNegativeRound);
    return static_cast<uint32_t>(product >> 8) + base;
}

// hud_word_diff_high_byte: the same for two bytes, as the high bytes of 16-bit values; returns the blended byte.
uint32_t blend_byte(uint32_t record, uint32_t from, uint32_t to) {
    constexpr uint32_t kBlendWord = 0x0C093750;   // hud_word_diff_packed(record, from, to), above
    GuestFrame frame(12);   // saved pr and 8 bytes of locals (the two bytes)
    const uint32_t blended =
        call_game<uint32_t>(kBlendWord, record, static_cast<uint32_t>(from & 0xFF) << 8, static_cast<uint32_t>(to & 0xFF) << 8);
    return (blended & 0xFFFF) >> 8;
}

// hud_float_fmac_return: a * c + b * d (each product rounded, then the sum).
float blend_floats(float a, float b, float c, float d) {
    const float second = b * d;
    return c * a + second;
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C093750, hud_word_diff_packed, game::hud::blend_word)
VS2_GAME_FUNCTION(0x0C093772, hud_word_diff_high_byte, game::hud::blend_byte)
VS2_GAME_FUNCTION(0x0C093796, hud_float_fmac_return, game::hud::blend_floats)
