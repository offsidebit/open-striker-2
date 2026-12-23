// Sending the render state's view settings (offset vector, mask colour and blend factors) to the drawing context;
// run by gfx_flush_dirty_state when the view dirty bits (0x30) are set.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "gfx/records.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

// Library setters called from here (all take the drawing context entry 0 where they take an index).

float clamp_to_one(float value) { return value > 1.0f ? 1.0f : value; }   // NaN passes through

}  // namespace

// The offset vector is stored as entry 0's vector and, turned into view space by the model matrix (as a direction,
// w = 0) after the object transforms are refreshed under that matrix, becomes the viewport rectangle argument.
// The mask colour plus the first blend factor, each clamped to 1, is stored as a (0, r, g, b) vector and as the
// colour triple; the second blend factor, clamped to 1, is the active value and scales the unclamped mask colour
// for the luma setter. Finally both clip planes are set to -1.
void gfx_apply_view_state() {
    vector_unit::require_single_moves("gfx_apply_view_state entered with FPSCR.SZ=1");
    constexpr int32_t kEntry = 0;
    constexpr uint32_t kFrameBytes = 92;   // r11-r13, fr12-fr15, pr and 60 bytes of locals
    constexpr uint32_t kOffsetInView = 16, kColour = 28;   // locals: vec3, then vec4
    const RenderState state(RenderState::kAddress);
    GuestFrame frame(kFrameBytes);
    const uint32_t viewOffset = frame[kOffsetInView], colour = frame[kColour];

    call::gfx_set_entry_flag(kEntry, 2);
    call::gfx_set_slot_mask(kEntry, 1);
    call::gfx_store_entry(kEntry, state.offset_x(), state.offset_y(), state.offset_z());

    call::gfx_mtx_push(0);
    vector_unit::load_matrix(state.model_matrix());
    call::object_transforms_update();
    const vector_unit::Vec4 offset =
        vector_unit::transform({state.offset_x(), state.offset_y(), state.offset_z(), 0.0f});
    store<float>(viewOffset + 8, offset.z);
    store<float>(viewOffset + 4, offset.y);
    store<float>(viewOffset + 0, offset.x);
    call::gfx_set_viewport_rect(viewOffset);
    call::gfx_mtx_pop(1);

    const float active = clamp_to_one(state.blend_second());
    // The original also clamps a copy of the first blend factor here and compares it with the active value, but
    // re-reads the factor unclamped and never uses the comparison.
    const float blend = state.blend_first();
    const float first = clamp_to_one(state.mask_colour_first() + blend);
    const float third = clamp_to_one(state.mask_colour_third() + blend);
    const float second = clamp_to_one(state.mask_colour_second() + blend);
    store<float>(colour + 0, 0.0f);
    store<float>(colour + 4, first);
    store<float>(colour + 8, third);
    store<float>(colour + 12, second);
    call::gfx_store_vec4(kEntry, colour);
    call::gfx_store_vec3_and_copy(first, third, second);
    call::gfx_set_active_ctx(active);

    store<float>(colour + 4, state.mask_colour_first() * active);
    store<float>(colour + 8, state.mask_colour_third() * active);
    store<float>(colour + 12, state.mask_colour_second() * active);
    call::gfx_set_color_luma(colour);
    constexpr float kClipPlane = -1.0f;
    call::gfx_set_clip_planes(kClipPlane, kClipPlane);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C114894, gfx_apply_view_state, game::gfx::gfx_apply_view_state)
