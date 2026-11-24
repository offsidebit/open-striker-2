// Clearing the level meter (level_meter.cpp) at a position: the counterpart of the routine that places it, through
// sprite_layer_free_at_position instead of sprite_layer_alloc.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "hud/records.h"

namespace vs2::game::hud {

// Clears, on sprite layer 0, the meter's frame sprite (18442) at (x, y) and the sprite of `step` (s16 frames at
// 0C1931F4) one frame width (0C1A5AD4) plus 1 to its right. The coordinates and the step are taken as bytes; the
// original keeps them, and the widened x and y, in its 20-byte frame.
void clear_level_meter(uint32_t x, uint32_t y, uint32_t step) {
    constexpr uint32_t kFreeAtPosition = 0x0C12287C;   // sprite_layer_free_at_position(layer, x, y, frame)
    constexpr uint32_t kFrameSprite = 18442;
    constexpr uint32_t kStepSprites = 0x0C1931F4;      // s16 per step
    constexpr uint32_t kFrameLayout = 0x0C1A5AD4;      // layout entry, +4 width
    constexpr uint32_t kLayer = 0;
    uint32_t stepX, stepY, stepSprite;
    {
        GuestFrame frame(24);   // saved pr and 20 bytes of locals
        store<uint8_t>(frame[0], static_cast<uint8_t>(x));
        store<uint8_t>(frame[8], static_cast<uint8_t>(y));
        store<uint8_t>(frame[4], static_cast<uint8_t>(step));
        store<uint32_t>(frame[16], load<uint8_t>(frame[8]));
        store<uint32_t>(frame[12], load<uint8_t>(frame[0]));
        call_game(kFreeAtPosition, kLayer, load<uint32_t>(frame[12]), load<uint32_t>(frame[16]), kFrameSprite);
        stepSprite = static_cast<uint32_t>(
            static_cast<int32_t>(load<int16_t>(kStepSprites + 2 * static_cast<uint32_t>(load<uint8_t>(frame[4])))));
        stepY = load<uint32_t>(frame[16]);
        stepX = load<uint32_t>(frame[12]) + LayoutEntry(kFrameLayout).width() + 1;
    }
    tail_call_game(kFreeAtPosition, kLayer, stepX, stepY, stepSprite);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0CD9B2, hud_clear_level_meter, game::hud::clear_level_meter)
