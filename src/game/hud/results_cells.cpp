// One line of the results grid: 37 numbered entries in blocks of eight lines on sprite layer 5. A shown entry
// gets its number (two digit sprites), a sprite chosen through the caller's table by the entry's kind byte and a
// sprite listed per kind, all placed with the flag 0x8000; an entry not shown gets three placeholder sprites in
// place of its tens digit and the plainer placement of sprite_layer_free_at_position.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::hud {

// hud_draw_results_cell @0C10A76E: draws entry `index` (37 and above draw nothing) on line index % 8 (the remainder
// as C takes it) of block `block`: y = 2 * line + 16 * block + 16, plus 72 when that is negative. The kind byte of
// the entry (0C2DB6FA + index) is read before the range check, as in the original. With `shown` non-zero: the tens
// digit at x 5 (only for numbers from 10), the units digit at x 7, the kind's sprite through `table` at x 9 and the
// kind's listed sprite at x 11, each placed by sprite_layer_alloc_flags with the flag pushed as its fifth argument
// (the pushes after the tens digit stay on the stack until the end). Otherwise: placeholders 20907, 20905 and 20903
// at x 5, then the units digit, the listed sprite and the kind's sprite, through sprite_layer_free_at_position.
void draw_results_cell(uint32_t table, int32_t index, uint32_t shown, uint32_t block) {
    constexpr uint32_t kAllocFlags = 0x0C122756;     // sprite_layer_alloc_flags(layer, x, y, frame, [stack] flags)
    constexpr uint32_t kFreeSpritesAt = 0x0C12287C;   // sprite_layer_free_at_position(layer, x, y, frame)
    constexpr uint32_t kKinds = 0x0C2DB6FA;          // u8 per entry
    constexpr uint32_t kTensFrames = 0x0C17B550;     // s16 per tens digit, from 1
    constexpr uint32_t kUnitFrames = 0x0C17B53C;     // s16 per units digit
    constexpr uint32_t kKindFrames = 0x0C17B5EC;     // s16, indexed by the table's word for the kind
    constexpr uint32_t kListedFrames = 0x0C17B558;   // u32 per kind
    constexpr uint32_t kLayer = 5, kTensX = 5, kUnitsX = 7, kKindX = 9, kListedX = 11;
    constexpr uint32_t kPlaceholders[] = {20907, 20905, 20903};
    constexpr uint32_t kFlagged = 0x8000;
    constexpr int32_t kEntries = 37, kWrapY = 72, kBase = 10;
    constexpr uint32_t kLineMask = 7, kLineHeight = 2, kBlockHeight = 16, kTop = 16;
    // Saved r8..r13, pr and the table.
    GuestFrame frame(32);

    const uint32_t magnitude = index >= 0 ? static_cast<uint32_t>(index) : 0u - static_cast<uint32_t>(index);
    const uint32_t line = index >= 0 ? magnitude & kLineMask : 0u - (magnitude & kLineMask);
    int32_t y = static_cast<int32_t>(kLineHeight * line + kBlockHeight * block + kTop);
    const uint32_t kind = load<uint8_t>(kKinds + static_cast<uint32_t>(index));
    if (index >= kEntries) return;
    if (y < 0) y += kWrapY;

    const int32_t number = index + 1;
    const uint32_t unitsOffset = 2 * static_cast<uint32_t>(game_mod(number, kBase));
    const uint32_t kindOffset = 4 * kind;
    const auto units_frame = [&] { return static_cast<int32_t>(load<int16_t>(kUnitFrames + unitsOffset)); };
    const auto kind_frame = [&] {
        return static_cast<int32_t>(load<int16_t>(kKindFrames + 2 * load<uint32_t>(table + kindOffset)));
    };
    const auto listed_frame = [&] { return load<uint32_t>(kListedFrames + kindOffset); };
    if (shown != 0) {
        const int32_t tens = game_div(number, kBase) - 1;
        if (tens >= 0) {
            PushedWords flags{kFlagged};
            call_game(kAllocFlags, kLayer, kTensX, static_cast<uint32_t>(y),
                      static_cast<int32_t>(load<int16_t>(kTensFrames + 2 * static_cast<uint32_t>(tens))));
        }
        PushedWords unitsFlags{kFlagged};
        call_game(kAllocFlags, kLayer, kUnitsX, static_cast<uint32_t>(y), units_frame());
        PushedWords kindFlags{kFlagged};
        call_game(kAllocFlags, kLayer, kKindX, static_cast<uint32_t>(y), kind_frame());
        PushedWords listedFlags{kFlagged};
        call_game(kAllocFlags, kLayer, kListedX, static_cast<uint32_t>(y), listed_frame());
        return;
    }
    for (const uint32_t placeholder : kPlaceholders) {
        call_game(kFreeSpritesAt, kLayer, kTensX, static_cast<uint32_t>(y), placeholder);
    }
    call_game(kFreeSpritesAt, kLayer, kUnitsX, static_cast<uint32_t>(y), units_frame());
    call_game(kFreeSpritesAt, kLayer, kListedX, static_cast<uint32_t>(y), listed_frame());
    call_game(kFreeSpritesAt, kLayer, kKindX, static_cast<uint32_t>(y), kind_frame());
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C10A76E, hud_draw_results_cell, game::hud::draw_results_cell)
