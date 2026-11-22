// Drawing a small decimal number from digit sprites: the digits are laid out right to left from the given position,
// each drawn as a unit sprite whose last argument is the sprite scale of that number style.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;   // hud_draw_unit_sprite(asset, x, y, scale)

constexpr int32_t kDigitBase = 10;
constexpr int32_t kHundred = 100;
constexpr float kTensOffset = -16.0f;              // the tens digit sits this far to the left of the ones digit
constexpr float kHundredsOffset = -32.0f;
constexpr float kTwoDigitScale = 0x1.04d55p-9f;    // 0.00199 (0x3B026AA8)
constexpr float kThreeDigitScale = 0x1.0385c4p-9f; // 0.00198 (0x3B01C2E2)
constexpr uint32_t kTwoDigitSprites = 0x0C12DC76;  // s16 sprite numbers of the digits 0..9
constexpr uint32_t kThreeDigitSprites = 0x0C12DE6C;

// The sprite number of `digit` in a table of s16 entries. Like the original it does not clamp the digit: a value
// beyond the style's range (the quotient of a large number) reads past the table.
uint32_t digit_sprite(uint32_t table, int32_t digit) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(table + 2 * static_cast<uint32_t>(digit))));
}

}  // namespace

// competition_draw_two_digit_number @0C080FF0: draws `value` as one or two digits, the ones digit at (x, y) and, above 9, the tens digit
// 16 units to its left. The original keeps its scale and position in fr13..fr15 and restores them before it ends
// with a tail call that draws the ones digit.
void draw_two_digit_number(int32_t value, float x, float y) {
    constexpr uint32_t kFrameBytes = 20;   // saved register, fr13..fr15 and the return address
    uint32_t onesSprite;
    {
        const SavedCalleeSavedFloats savedFloats;
        const GuestFrame frame(kFrameBytes);
        if (value > kDigitBase - 1) {
            call_game<void>(kDrawUnitSprite, digit_sprite(kTwoDigitSprites, game_div(value, kDigitBase)),
                            x + kTensOffset, y, kTwoDigitScale);
        }
        onesSprite = digit_sprite(kTwoDigitSprites, game_mod(value, kDigitBase));
    }
    tail_call_game<void>(kDrawUnitSprite, onesSprite, x, y, kTwoDigitScale);
}

// competition_draw_three_digit_number @0C0860E8: the same for up to three digits (hundreds digit 32 units to the left, above 99; tens
// digit, above 9), with the three-digit style's sprites and scale. It ends with an ordinary call.
void draw_three_digit_number(int32_t value, float x, float y) {
    constexpr uint32_t kFrameBytes = 32;   // four saved registers, fr13..fr15 and the return address
    const SavedCalleeSavedFloats savedFloats;
    const GuestFrame frame(kFrameBytes);
    if (value > kHundred - 1) {
        call_game<void>(kDrawUnitSprite, digit_sprite(kThreeDigitSprites, game_div(value, kHundred)),
                        x + kHundredsOffset, y, kThreeDigitScale);
    }
    if (value > kDigitBase - 1) {
        const int32_t tens = game_mod(game_div(value, kDigitBase), kDigitBase);
        call_game<void>(kDrawUnitSprite, digit_sprite(kThreeDigitSprites, tens), x + kTensOffset, y,
                        kThreeDigitScale);
    }
    call_game<void>(kDrawUnitSprite, digit_sprite(kThreeDigitSprites, game_mod(value, kDigitBase)), x, y,
                    kThreeDigitScale);
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C080FF0, competition_draw_two_digit_number, game::competition::draw_two_digit_number)
VS2_GAME_FUNCTION(0x0C0860E8, competition_draw_three_digit_number, game::competition::draw_three_digit_number)