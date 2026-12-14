// The matrix that flattens a model onto the ground along a slanted direction (planar shadows).
#include "abi.h"
#include "camera/aim_state.h"
#include "math/current_matrix.h"
#include "math/fsca.h"

namespace vs2::game::camera {

// mtx_build_ground_projection(height, x, z): makes the current matrix
//     Translate(x, 0.04 - 0.005 * height, z) * Ry(heading) * Scale(1, 0, 1 / cos(elevation)) * Rx(elevation)
//     * Ry(-heading) * Translate(-x, 0, 0) * Translate(0, 0, -z)
// with the 16-bit heading and elevation at 0C2E4946 / 0C2E4944: it squashes y to zero along the direction the two
// angles describe, onto a plane just above the ground (lifted slightly less for higher objects). The scale
// 1 / cos(elevation) - written as 1 / sin(16384 - elevation), as the original computes it - is also handed to
// gfx_set_ctx_1.
void build_ground_projection(float height, float x, float z) {
    constexpr uint32_t kSetScale = 0x0C02B420;                            // gfx_set_ctx_1(scale)
    constexpr float kLiftBase = 0x1.47AE14p-5f;      // 0.04 (0x3D23D70A)
    constexpr float kLiftPerHeight = 0x1.47AE14p-8f; // 0.005 (0x3BA3D70A)
    constexpr uint32_t kQuarterTurn = 16384;
    math::require_single_moves("camera build_ground_projection entered with FPSCR.SZ=1");
    const AimBlock& aim = aim_block("mtx_build_ground_projection");
    const uint16_t heading = aim.pitch(), elevation = aim.yaw();   // the aim angles at 0C2E4946 / 0C2E4944

    float* m = math::current_matrix();
    for (int i = 0; i < 16; ++i) m[i] = i % 5 == 0 ? 1.0f : 0.0f;
    math::store_column(m, 3, math::transform(m, {x, kLiftBase - height * kLiftPerHeight, z, 1.0f}));
    math::rotate_current_y(heading);

    // The squash: the columns scaled by (1, 0, 1 / cos(elevation)).
    uint32_t angle = kQuarterTurn - elevation;
    const float stretch = 1.0f / math::fsca_sin_cos(angle).sin;
    const float scale[3] = {1.0f, 0.0f, stretch};
    for (int column = 0; column < 3; ++column)
        for (int row = 0; row < 4; ++row) m[4 * column + row] *= scale[column];

    math::rotate_current_x(elevation);
    math::rotate_current_y(0u - heading);
    math::translate_current_x(-x);
    math::store_column(m, 3, math::transform(m, {0.0f, 0.0f, -z, 1.0f}));

    angle = kQuarterTurn - elevation;
    g_cpu.fpul = angle;
    const float scaleForDraw = 1.0f / math::fsca_sin_cos(angle).sin;
    GuestFrame frame(48);    // saved r13, fr12..fr15, pr and 24 bytes of locals
    call_game(kSetScale, scaleForDraw);
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C0DCC18, mtx_build_ground_projection, game::camera::build_ground_projection)
