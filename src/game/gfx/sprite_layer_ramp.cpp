// Ramping the six sprite layers' three channel values (sprite_layer_set_position: three integers on a 0..31 scale,
// kept also divided by 31) from a shared level counter, one step per call. The presentation sub-states use them to
// bring the layers in and out (gfx/mode_states.cpp).
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kLevel = 0x0C2E4A88;   // s32: the ramp level

// Sets every layer's three values to value(level), the level read again for each layer, then advances the level
// by 32 / (steps & 0xFF), kept to a byte (through single floats, as math_div_int does).
template <typename Value>
void ramp_layers(uint32_t steps, Value value) {
    constexpr uint32_t kSetLayerValues = 0x0C1226E8;   // sprite_layer_set_position(layer, first, second, third)
    constexpr int32_t kLayers = 6, kFullRange = 32;
    constexpr uint32_t kByteMask = 0xFF;
    const uint8_t increment = static_cast<uint8_t>(game_div(kFullRange, static_cast<int32_t>(steps & kByteMask)));
    {
        GuestFrame frame(24);   // four saved registers, pr and the increment
        for (int32_t layer = 0; layer < kLayers; ++layer) {
            const uint32_t v = value(load<uint32_t>(kLevel));   // 32-bit wrapping, as the original
            call_game(kSetLayerValues, layer, v, v, v);
        }
    }
    store<uint32_t>(kLevel, load<uint32_t>(kLevel) + increment);
}

}  // namespace

// Ramp up: the values run from -31 (level 0) towards 0 (level 31).
void sprite_layers_set_pos_offset(uint32_t steps) {
    constexpr uint32_t kRange = 31;
    ramp_layers(steps, [](uint32_t level) { return level - kRange; });
}

// Ramp down: the values run from 0 (level 0) towards -31 (level 31).
void sprite_layers_set_pos_negated(uint32_t steps) {
    ramp_layers(steps, [](uint32_t level) { return 0 - level; });
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0EC144, sprite_layers_set_pos_offset, game::gfx::sprite_layers_set_pos_offset)
VS2_GAME_FUNCTION(0x0C0EC190, sprite_layers_set_pos_negated, game::gfx::sprite_layers_set_pos_negated)
