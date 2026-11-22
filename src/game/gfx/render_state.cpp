// The graphics library's render state block and the setters that edit it.
//
// The setters write into one fixed block; a "dirty" bit in its first word tells the flush routine which parts to
// send to the hardware (0x10: colours, offset and blend factors; 0x08: the scale pair).
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

// --- Render state block (0x0C361F3C) ----------------------------------------------------

constexpr uint32_t kDirtyColors = 0x10;
constexpr uint32_t kDirtyScale = 0x08;

// Other fixed library globals returned by the getters.
constexpr uint32_t kViewMatrixCopy = 0x0C362248;    // the matrix gfx_save_matrix_pair stores a second time
constexpr uint32_t kFocalLengthCopy = 0x0C36228C;   // 320 / tan(fov / 2), stored by the field-of-view setter
constexpr uint32_t kMatrixBlock = 0x0C361FBC;
constexpr uint32_t kModeFlags = 0x0C361F6C;

// Draw rectangle (four floats).
constexpr uint32_t kDrawRect = 0x0C2E4A8C;

// Sprite layer table: pointer to an array of 12-byte SpriteLayerEntry records.
constexpr uint32_t kSpriteLayerTable = 0x0C362324;

SpriteLayerEntry sprite_entry(int32_t index) {
    return SpriteLayerEntry(load<uint32_t>(kSpriteLayerTable) +
                            SpriteLayerEntry::kBytes * static_cast<uint32_t>(index));
}

float clamp01(float value) {
    if (0.0f > value) return 0.0f;
    if (value > 1.0f) return 1.0f;
    return value;
}

const RenderState render_state(RenderState::kAddress);

void mark_dirty(uint32_t bits) { render_state.set_flags(render_state.flags() | bits); }

}  // namespace

// Stores the draw rectangle: the arguments land at +0, +8, +4 and +12 (first, third, second, fourth).
void gfx_set_draw_rect(float first, float second, float third, float fourth) {
    const Float4 rect(kDrawRect);
    rect.set_x(first);
    rect.set_y(third);
    rect.set_z(second);
    rect.set_w(fourth);
}

uint32_t gfx_get_view_matrix() { return kViewMatrixCopy; }
float gfx_get_focal_length() { return load<float>(kFocalLengthCopy); }
uint32_t gfx_get_matrix_block() { return kMatrixBlock; }
uint32_t gfx_get_mode_flags() { return load<uint32_t>(kModeFlags); }

// Clamps two floats to 0..1 and stores them as the two blend factors.
void gfx_set_blend_pair_clamped(float first, float second) {
    const float a = clamp01(first), b = clamp01(second);
    render_state.set_blend_first(a);
    render_state.set_blend_second(b);
    mark_dirty(kDirtyColors);
}

void gfx_set_blend_clamped(float value) {
    render_state.set_blend_second(clamp01(value));
    mark_dirty(kDirtyColors);
}

// Stores a colour (three floats clamped to 0..1) at +116/+124/+120.
void gfx_set_color_rgb01(float first, float second, float third) {
    render_state.set_colour_first(clamp01(first));
    render_state.set_colour_second(clamp01(second));
    render_state.set_colour_third(clamp01(third));
    mark_dirty(kDirtyColors);
}

// The same for the second colour triple at +100/+108/+104.
void gfx_set_color_alt_rgb01(float first, float second, float third) {
    render_state.set_mask_colour_first(clamp01(first));
    render_state.set_mask_colour_second(clamp01(second));
    render_state.set_mask_colour_third(clamp01(third));
    mark_dirty(kDirtyColors);
}

// Sets the second colour triple to 0/1 from a 3-bit mask (bit 2 -> first, bit 1 -> second, bit 0 -> third);
// a zero mask means all three on.
void gfx_set_color_mask3(uint32_t mask) {
    float first = 1.0f, second = 1.0f, third = 1.0f;
    if (mask != 0) {
        first = (mask & 4) ? 1.0f : 0.0f;
        second = (mask & 2) ? 1.0f : 0.0f;
        third = (mask & 1) ? 1.0f : 0.0f;
    }
    render_state.set_mask_colour_first(first);
    render_state.set_mask_colour_second(second);
    render_state.set_mask_colour_third(third);
    mark_dirty(kDirtyColors);
}

void gfx_set_offset_vec3(float x, float y, float z) {
    render_state.set_offset_x(x);
    render_state.set_offset_y(y);
    render_state.set_offset_z(z);
    mark_dirty(kDirtyColors);
}

// Stores the scale pair; nothing happens (and the dirty bit stays clear) when both values are unchanged.
void gfx_set_scale_pair(float first, float second) {
    if (render_state.scale_first() == first && render_state.scale_second() == second) return;
    render_state.set_scale_first(first);
    render_state.set_scale_second(second);
    mark_dirty(kDirtyScale);
}

// Resets the effect colour/fade block: colour bytes to 0xFF, everything else to zero.
void effect_reset_color() {
    constexpr uint8_t kOpaque = 0xFF;
    const EffectColour effect(EffectColour::kAddress);
    effect.set_colour_a(kOpaque);
    effect.set_colour_b(kOpaque);
    effect.set_fade_a(0);
    effect.set_fade_b(0);
    effect.set_word_0x08(0);
    effect.set_word_0x0c(0);
    effect.set_word_0x10(0);
    effect.set_word_0x14(0);
    effect.set_word_0x18(0);
    effect.set_byte_0x1c(0);
}

// Word at +0 of the 12-byte sprite layer entry `index`: the address of the layer record.
uint32_t sprite_layer_get_field0(int32_t index) { return sprite_entry(index).layer(); }

uint32_t sprite_layer_get_field4(int32_t index) { return sprite_entry(index).sprites(); }

// Sprite count of the entry: word at +8.
uint32_t sprite_layer_get_count(int32_t index) { return sprite_entry(index).count(); }

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0ED3D8, gfx_set_draw_rect, game::gfx::gfx_set_draw_rect)
VS2_GAME_FUNCTION(0x0C114238, gfx_get_view_matrix, game::gfx::gfx_get_view_matrix)
VS2_GAME_FUNCTION(0x0C11428E, gfx_get_focal_length, game::gfx::gfx_get_focal_length)
VS2_GAME_FUNCTION(0x0C11442C, gfx_get_matrix_block, game::gfx::gfx_get_matrix_block)
VS2_GAME_FUNCTION(0x0C1147B0, gfx_get_mode_flags, game::gfx::gfx_get_mode_flags)
VS2_GAME_FUNCTION(0x0C114A1C, gfx_set_blend_pair_clamped, game::gfx::gfx_set_blend_pair_clamped)
VS2_GAME_FUNCTION(0x0C114A72, gfx_set_blend_clamped, game::gfx::gfx_set_blend_clamped)
VS2_GAME_FUNCTION(0x0C114A92, gfx_set_color_rgb01, game::gfx::gfx_set_color_rgb01)
VS2_GAME_FUNCTION(0x0C114B22, gfx_set_color_alt_rgb01, game::gfx::gfx_set_color_alt_rgb01)
VS2_GAME_FUNCTION(0x0C114BB2, gfx_set_color_mask3, game::gfx::gfx_set_color_mask3)
VS2_GAME_FUNCTION(0x0C114C2C, gfx_set_offset_vec3, game::gfx::gfx_set_offset_vec3)
VS2_GAME_FUNCTION(0x0C114E4E, gfx_set_scale_pair, game::gfx::gfx_set_scale_pair)
VS2_GAME_FUNCTION(0x0C116C64, effect_reset_color, game::gfx::effect_reset_color)
VS2_GAME_FUNCTION(0x0C12253A, sprite_layer_get_field0, game::gfx::sprite_layer_get_field0)
VS2_GAME_FUNCTION(0x0C12254C, sprite_layer_get_field4, game::gfx::sprite_layer_get_field4)
VS2_GAME_FUNCTION(0x0C122560, sprite_layer_get_count, game::gfx::sprite_layer_get_count)
