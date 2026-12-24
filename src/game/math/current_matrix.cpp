// Operations on the graphics library's current matrix that the game's math code performs with the SH-4's vector
// instruction and bank switches.
//
// The current matrix is XMTRX, the back floating-point bank (column-major: element (row r, column c) is m[r + 4 c]).
// `ftrv` multiplies it by a four-component column; the products below use the same terms in the same order (every
// term, zeros included, because a zero times an infinity is still a NaN), so the results are bit-identical.
// `frchg` (FPSCR.FR) exchanges the two banks and `fschg` (FPSCR.SZ) makes `fmov` move register pairs; the routines
// are always entered with SZ = 0 and check it, like the matrix stack (gfx/matrix.cpp).
#include "math/current_matrix.h"

#include <cmath>

#include "gfx/matrix.h"
#include "math/vector.h"

namespace vs2::game::math {
namespace {

float* front_bank() { return g_cpu.fr.f; }

Vec4 column(const float* m, int index) { return {m[4 * index], m[4 * index + 1], m[4 * index + 2], m[4 * index + 3]}; }

void load_matrix(float* m, uint32_t address) {
    for (int i = 0; i < 16; ++i) m[i] = load_float(address + 4 * i);
}

}  // namespace

// current = matrix * current. The original loads the 16 floats with paired moves into the front bank, switches
// banks so that they act as XMTRX for four ftrv over the old matrix's columns, and switches back: the product is
// the same as gfx_mtx_multiply's. The two bank switches and the two size switches cancel, and the front bank is left
// holding the loaded matrix (its first 12 floats; fr12..fr15 are saved and restored).
void multiply_current_paired(uint32_t matrix) {
    require_single_moves("math multiply_current_paired entered with FPSCR.SZ=1");
    float lhs[16];
    load_matrix(lhs, matrix);
    float* m = current_matrix();
    for (int c = 0; c < 4; ++c) store_column(m, c, transform(lhs, column(m, c)));
    float* front = front_bank();
    for (int i = 0; i < 12; ++i) front[i] = lhs[i];
}

// current = current * matrix: each column of the 16 floats of `matrix` is transformed by the current matrix in the
// front bank, then one bank switch makes the product current. The switch is not undone, so FPSCR.FR stays toggled
// and the front bank holds the old matrix; the caller's fr12 survives through FPUL and fr13..fr15 through the stack.
void multiply_current_by_values(const float* rhs) {
    require_single_moves("math multiply_current_by entered with FPSCR.SZ=1");
    float* front = front_bank();
    uint32_t savedFr12To15[4];
    for (int i = 0; i < 4; ++i) savedFr12To15[i] = g_cpu.fr.u[12 + i];
    g_cpu.fpul = savedFr12To15[0];

    const float* m = current_matrix();
    for (int c = 0; c < 4; ++c) store_column(front, c, transform(m, column(rhs, c)));
    set_fpscr(&g_cpu, g_cpu.fpscr ^ FPSCR_FR);    // frchg: the product becomes XMTRX
    for (int i = 0; i < 4; ++i) g_cpu.fr.u[12 + i] = savedFr12To15[i];
}

void multiply_current_by(uint32_t matrix) {
    float rhs[16];
    load_matrix(rhs, matrix);
    multiply_current_by_values(rhs);
}

// Turns the current matrix toward `point` (world coordinates) and stores the point's distance in `outDistance`.
// The point is brought into the matrix's own frame with the inverse rigid transform; with h its distance from the
// local z axis and d its full distance (both 0 below 1e-7 squared), the matrix is first turned about z so that x
// points at the point's projection (new x and y columns from (x/h, y/h) and (-y/h, x/h)), then in the plane of the
// new x column and the z column so that x points at the point itself: x' = (h x + z z) / d, z' = (-z x + h z) / d.
void aim_at_point(uint32_t point, float& outDistance) {
    require_single_moves("math aim_at_point entered with FPSCR.SZ=1");
    constexpr float kMinSquaredLength = 0x1.AD7F28p-24f;    // 1e-7 (bits 0x33D6BF94)

    gfx::push_matrix(0);
    gfx::invert_rigid_matrix();
    const Vec3 world = load_vec3(point);
    const Vec4 local = transform(current_matrix(), {world.x, world.y, world.z, 1.0f});
    gfx::pop_matrix(1);

    const float squaredHorizontal = local.x * local.x + local.y * local.y;
    const float squaredDistance = local.z * local.z + squaredHorizontal;
    // Both tests are "too small", so a NaN goes to the square root.
    const float horizontal = kMinSquaredLength > squaredHorizontal ? 0.0f : std::sqrt(squaredHorizontal);
    const float distance = kMinSquaredLength > squaredDistance ? 0.0f : std::sqrt(squaredDistance);
    outDistance = distance;

    float* m = current_matrix();
    const float cosYaw = local.x / horizontal;
    const float sinYaw = local.y / horizontal;
    const Vec4 xAxis = transform(m, {cosYaw, sinYaw, 0.0f, 0.0f});
    const Vec4 yAxis = transform(m, {-sinYaw, cosYaw, 0.0f, 0.0f});
    store_column(m, 0, xAxis);
    store_column(m, 1, yAxis);

    const float sinPitch = -local.z / distance;
    const float cosPitch = horizontal / distance;
    // Both products use the matrix with its new x and y columns.
    const Vec4 aimedX = transform(m, {cosPitch, 0.0f, -sinPitch, 0.0f});
    const Vec4 aimedZ = transform(m, {sinPitch, 0.0f, cosPitch, 0.0f});
    store_column(m, 0, aimedX);
    store_column(m, 2, aimedZ);
}

}  // namespace vs2::game::math

VS2_GAME_FUNCTION(0x0C029460, math_mtx_multiply_paired, game::math::multiply_current_paired)
VS2_GAME_FUNCTION(0x0C0293C0, math_mtx_postmultiply, game::math::multiply_current_by)
VS2_GAME_FUNCTION(0x0C0A9E8A, mtx_aim_at_point, game::math::aim_at_point)
