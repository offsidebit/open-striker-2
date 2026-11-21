// The render state's global colour (0C361F3C + 28..36 as floats, + 24 packed), flushed by the frame code when
// dirty bit 0x08 is set.
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

// Clamps to [0, 1]; NaN passes through unchanged (both comparisons are false).
float clamp_unit(float value) {
    if (0.0f > value) return 0.0f;
    if (value > 1.0f) return 1.0f;
    return value;
}

}  // namespace

// Sets the colour from three components clamped to [0, 1]. Nothing happens when it is unchanged; otherwise the
// floats are stored, the packed 0x00RRGGBB word is rebuilt with 255 (or 240 when state bit 15 is clear) per unit,
// and the colour is marked dirty.
void gfx_set_state_colour(float red, float green, float blue) {
    const RenderState state(RenderState::kAddress);
    constexpr uint32_t kFullRange = 0x8000, kDirtyColour = 0x08;
    constexpr float kFullScale = 255.0f, kReducedScale = 240.0f;
    red = clamp_unit(red);
    green = clamp_unit(green);
    blue = clamp_unit(blue);
    if (state.red() == red && state.green() == green && state.blue() == blue) {
        return;
    }
    const float scale = (state.flags() & kFullRange) ? kFullScale : kReducedScale;
    const float scaledRed = red * scale;
    const float scaledGreen = green * scale;
    state.set_red(red);
    state.set_green(green);
    const uint32_t r = op_ftrc(scaledRed);
    const float scaledBlue = blue * scale;
    state.set_blue(blue);
    const uint32_t g = op_ftrc(scaledGreen);
    const uint32_t b = op_ftrc(scaledBlue);
    state.set_packed_colour((r << 16 | g << 8) | b);
    state.set_flags(state.flags() | kDirtyColour);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C114CF6, gfx_set_state_colour, game::gfx::gfx_set_state_colour)
