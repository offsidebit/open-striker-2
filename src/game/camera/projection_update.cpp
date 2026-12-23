// Rebuilding the camera's projection matrix.
#include "abi.h"
#include "camera/functions.h"
#include "gfx/functions.h"
#include "math/current_matrix.h"

namespace vs2::game::camera {

// camera_update_projection: with the current matrix saved and matrix stack 3 selected, the identity is turned into
// the perspective of the camera record 0C361F3C (gfx_set_perspective(+48, +64, +56, +60)) and copied to the record's
// projection matrix (+192, 16 floats); then stack 1 is selected again and the saved matrix restored (a tail call).
void update_projection() {
    constexpr uint32_t kCamera = 0x0C361F3C;
    constexpr uint32_t kProjectionMatrix = 192;
    constexpr uint32_t kProjectionStack = 3, kViewStack = 1;
    {
        GuestFrame frame(8);    // saved r13 and pr
        call::gfx_mtx_push(0u);
        call::camera_select_matrix_stack(kProjectionStack);
        math::require_single_moves("camera update_projection with FPSCR.SZ=1");
        float* m = math::current_matrix();
        for (int i = 0; i < 16; ++i) m[i] = i % 5 == 0 ? 1.0f : 0.0f;
        call::gfx_set_perspective(load<float>(kCamera + 64), load<float>(kCamera + 56), load<float>(kCamera + 60),
                                  load<uint32_t>(kCamera + 48));
        const float* projection = math::current_matrix();
        for (int i = 15; i >= 0; --i) store<float>(kCamera + kProjectionMatrix + 4 * i, projection[i]);
        call::camera_select_matrix_stack(kViewStack);
    }
    call::gfx_mtx_pop.tail(1u);
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C1147FC, camera_update_projection, game::camera::update_projection)
