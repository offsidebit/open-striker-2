// Resetting the view: the current matrix becomes the identity and the camera's defaults are applied.
#include "abi.h"
#include "math/current_matrix.h"

namespace vs2::game::camera {
namespace {

constexpr uint32_t kSaveMatrixPair = 0x0C1143A6;    // gfx_save_matrix_pair(): the current matrix to both slots
constexpr uint32_t kSetFov = 0x0C11476A;            // camera_set_fov(value)
constexpr uint32_t kSetOffset = 0x0C114C2C;         // gfx_set_offset_vec3(x, y, z)
constexpr uint32_t kFlushDirtyState = 0x0C114502;   // gfx_flush_dirty_state()
constexpr uint32_t kDisplayStateStep = 0x0C093C18;  // hud_display_state_step(display block)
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
        call_game(kSaveMatrixPair);
        call_game(kSetFov, kDefaultFov);
        call_game(kSetOffset, 0.0f, 0.0f, 1.0f);
    }
    tail_call_game(kFlushDirtyState);
}

// camera_reset_for_display_block: identity, saved as the view pair, field of view 1, offset vector (1, 0, 0),
// a flush, and then the display block (context +36) takes its step (a tail call).
void reset_for_display_block(ContextPointer context) {
    constexpr uint32_t kFov = 1;
    load_identity();
    {
        GuestFrame frame(kSavedBytes);
        call_game(kSaveMatrixPair);
        call_game(kSetFov, kFov);
        call_game(kSetOffset, 1.0f, 0.0f, 0.0f);
        call_game(kFlushDirtyState);
    }
    tail_call_game(kDisplayStateStep, load<uint32_t>(context.address + kCtxDisplayBlock));
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C08E836, camera_reset_defaults, game::camera::reset_defaults)
VS2_GAME_FUNCTION(0x0C092F84, camera_reset_for_display_block, game::camera::reset_for_display_block)
