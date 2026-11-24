// The corner sprites of the team table screen (hud_table_draw_corners draws their labels).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {

// Allocates the two corner sprites on layer 2 at x 5: frame 21015 at row 52 below the screen origin less the byte
// 0C1A9727, frame 21014 at row 52 below the screen origin; then continues into hud_table_draw_corners(0).
void table_corners_alloc(ContextPointer context) {
    constexpr uint32_t kScreenOriginY = 0x0C12251A;   // gd_status_second_word_get()
    constexpr uint32_t kLayerAlloc = 0x0C122798;      // sprite_layer_alloc(layer, x, y, frame)
    constexpr uint32_t kDrawCorners = 0x0C0CC788;     // hud_table_draw_corners(mode), on the context
    constexpr uint32_t kCornerHeight = 0x0C1A9722 + 5;   // u8 (the original reads it at +5 of 0C1A9722)
    constexpr uint32_t kLayer = 2, kColumn = 5, kRowOffset = 52;
    constexpr uint32_t kUpperFrame = 21015, kLowerFrame = 21014;
    {
        GuestFrame frame(4);   // saved pr
        const uint32_t upper = call_game<uint32_t>(kScreenOriginY) - load<uint8_t>(kCornerHeight) + kRowOffset;
        call_game(kLayerAlloc, kLayer, kColumn, upper, kUpperFrame);
        const uint32_t lower = call_game<uint32_t>(kScreenOriginY) + kRowOffset;
        call_game(kLayerAlloc, kLayer, kColumn, lower, kLowerFrame);
    }
    tail_call_game(kDrawCorners, context, 0u);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0A5E08, hud_table_corners_alloc, game::hud::table_corners_alloc)
