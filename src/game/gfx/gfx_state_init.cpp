// Initialising the render state block at 0C361F3C (flag word at +0; see also palette_load.cpp).
#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {

// Records `value` at 0C362244, clears the state flags (setting bit 0x8000 when the GD-ROM reports no error),
// registers gfx_apply_dirty_render_state as the frame callback (gfx_forward_reset), refreshes the render slots,
// clears the 129-float table at +260, sets +256 to 600 and +44 to 0, marks the state (bit 0), clears +48 and
// continues into the default view setup at 0C11446C.
void gfx_state_init(uint32_t value) {
    constexpr uint32_t kValue = 0x0C362244;
    const RenderState state(RenderState::kAddress);
    constexpr uint32_t kFlagNoDriveError = 0x8000, kFlagInitialised = 0x01;
    constexpr uint32_t kApplyDirtyState = 0x0C114178;   // gfx_apply_dirty_render_state
    constexpr float kDefaultDistance = 600.0f;
    store<uint32_t>(kValue, value);
    state.set_flags(0);
    {
        GuestFrame frame(12);   // two saved registers and pr
        if (static_cast<int32_t>(call::gd_get_error_code()) == 0) state.set_flags(state.flags() | kFlagNoDriveError);
        call::gfx_forward_reset(kApplyDirtyState);
        call::gfx_refresh_slots();
    }
    for (uint32_t entry = 0; entry < RenderState::kFogTableEntries; ++entry) state.set_fog_table_entry(entry, 0.0f);
    state.set_fog_density(kDefaultDistance);
    state.set_scale_second(0.0f);
    state.set_flags(state.flags() | kFlagInitialised);
    state.set_word_0x30(0);
    call::gfx_set_offset_and_fov.tail();
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C1142D8, gfx_state_init, game::gfx::gfx_state_init)
