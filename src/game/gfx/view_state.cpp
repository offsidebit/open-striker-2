// Sending the render state's view settings (offset vector, mask colour and blend factors) to the drawing context;
// run by gfx_flush_dirty_state when the view dirty bits (0x30) are set.
#include <cstdint>

#include "abi.h"
#include "gfx/records.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

// Library setters called from here (all take the drawing context entry 0 where they take an index).
constexpr uint32_t kSetEntryFlag = 0x0C028360;       // gfx_set_entry_flag(entry, value)
constexpr uint32_t kSetSlotMask = 0x0C0284B0;        // gfx_set_slot_mask(entry, value)
constexpr uint32_t kStoreEntry = 0x0C028200;         // gfx_store_entry(entry, x, y, z)
constexpr uint32_t kMatrixPush = 0x0C0297D0;
constexpr uint32_t kMatrixPop = 0x0C029780;
constexpr uint32_t kObjectTransformsUpdate = 0x0C045680;
constexpr uint32_t kSetViewportRect = 0x0C02B6F0;    // gfx_set_viewport_rect(vec3)
constexpr uint32_t kStoreVec4 = 0x0C0283D0;          // gfx_store_vec4(entry, vec4)
constexpr uint32_t kStoreVec3AndCopy = 0x0C02B790;   // gfx_store_vec3_and_copy(x, y, z)
constexpr uint32_t kSetActiveContext = 0x0C02B690;   // gfx_set_active_ctx(value)
constexpr uint32_t kSetColourLuma = 0x0C028380;      // gfx_set_color_luma(vec4)
constexpr uint32_t kSetClipPlanes = 0x0C02B800;      // gfx_set_clip_planes(a, b)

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

    call_game(kSetEntryFlag, kEntry, 2);
    call_game(kSetSlotMask, kEntry, 1);
    call_game(kStoreEntry, kEntry, state.offset_x(), state.offset_y(), state.offset_z());

    call_game(kMatrixPush, 0);
    vector_unit::load_matrix(state.model_matrix());
    call_game(kObjectTransformsUpdate);
    const vector_unit::Vec4 offset =
        vector_unit::transform({state.offset_x(), state.offset_y(), state.offset_z(), 0.0f});
    store<float>(viewOffset + 8, offset.z);
    store<float>(viewOffset + 4, offset.y);
    store<float>(viewOffset + 0, offset.x);
    call_game(kSetViewportRect, viewOffset);
    call_game(kMatrixPop, 1);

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
    call_game(kStoreVec4, kEntry, colour);
    call_game(kStoreVec3AndCopy, first, third, second);
    call_game(kSetActiveContext, active);

    store<float>(colour + 4, state.mask_colour_first() * active);
    store<float>(colour + 8, state.mask_colour_third() * active);
    store<float>(colour + 12, state.mask_colour_second() * active);
    call_game(kSetColourLuma, colour);
    constexpr float kClipPlane = -1.0f;
    call_game(kSetClipPlanes, kClipPlane, kClipPlane);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C114894, gfx_apply_view_state, game::gfx::gfx_apply_view_state)
