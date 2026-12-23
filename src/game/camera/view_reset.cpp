// Resetting the view: the current matrix becomes the identity and the camera's defaults are applied.
#include "abi.h"
#include "camera/functions.h"
#include "gfx/functions.h"
#include "hud/functions.h"
#include "math/current_matrix.h"

namespace vs2::game::camera {
namespace {

constexpr uint32_t kCtxDisplayBlock = 36;
constexpr uint32_t kSavedBytes = 8;                 // fr15 and pr

// The original writes the identity into XMTRX with paired moves.
void load_identity() {
    math::require_single_moves("camera load_identity entered with FPSCR.SZ=1");
    float* m = math::current_matrix();
    for (int i = 0; i < 16; ++i) m[i] = i % 5 == 0 ? 1.0f : 0.0f;
}

}  // namespace

// camera_reset_defaults: identity, saved as the view pair, field of view 6144, offset vector (0, 0, 1), then the
// dirty graphics state is flushed (a tail call).
void reset_defaults() {
    constexpr uint32_t kDefaultFov = 6144;
    load_identity();
    {
        GuestFrame frame(kSavedBytes);
        call::gfx_save_matrix_pair();
        call::camera_set_fov(kDefaultFov);
        call::gfx_set_offset_vec3(0.0f, 0.0f, 1.0f);
    }
    call::gfx_flush_dirty_state.tail();
}

// camera_reset_for_display_block: identity, saved as the view pair, field of view 1, offset vector (1, 0, 0),
// a flush, and then the display block (context +36) takes its step (a tail call).
void reset_for_display_block(ContextPointer context) {
    constexpr uint32_t kFov = 1;
    load_identity();
    {
        GuestFrame frame(kSavedBytes);
        call::gfx_save_matrix_pair();
        call::camera_set_fov(kFov);
        call::gfx_set_offset_vec3(1.0f, 0.0f, 0.0f);
        call::gfx_flush_dirty_state();
    }
    call::hud_display_state_step.tail(load<uint32_t>(context.address + kCtxDisplayBlock));
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C08E836, camera_reset_defaults, game::camera::reset_defaults)
VS2_GAME_FUNCTION(0x0C092F84, camera_reset_for_display_block, game::camera::reset_for_display_block)
