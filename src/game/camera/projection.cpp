// Projecting world points to the screen with the camera's view matrix.
#include "abi.h"
#include "gfx/matrix.h"
#include "math/current_matrix.h"
#include "math/vector.h"

namespace vs2::game::camera {

using math::load_float;
using math::store_float;
using math::Vec4;

// camera_project_point(view, &screenX, &screenY, x, y, z, depthOffset, focal): the point is transformed by
// Translate(0, 0, depthOffset) * view (the 16 floats at `view`) and divided by its depth: screen = focal * xy / z
// (focal * xy when the depth is zero). Returns the depth. The current matrix is saved and restored around it, but
// the multiply leaves FPSCR.FR toggled (math_mtx_postmultiply).
float project_point(uint32_t view, uint32_t outScreenX, uint32_t outScreenY, float x, float y, float z,
                    float depthOffset, float focal) {
    math::require_single_moves("camera project_point entered with FPSCR.SZ=1");
    gfx::push_matrix(0);

    // The original builds the identity with paired moves into XMTRX, then makes the translation column the
    // identity applied to (0, 0, depthOffset, 1).
    float* m = math::current_matrix();
    for (int i = 0; i < 16; ++i) m[i] = i % 5 == 0 ? 1.0f : 0.0f;
    math::store_column(m, 3, math::transform(m, {0.0f, 0.0f, depthOffset, 1.0f}));
    math::multiply_current_by(view);
    const Vec4 eye = math::transform(math::current_matrix(), {x, y, z, 1.0f});
    gfx::pop_matrix(1);

    float scale = focal;
    if (eye.z != 0.0f) scale = focal / eye.z;
    store_float(outScreenX, eye.x * scale);
    store_float(outScreenY, eye.y * scale);
    return eye.z;
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C10CE0C, camera_project_point, game::camera::project_point)
