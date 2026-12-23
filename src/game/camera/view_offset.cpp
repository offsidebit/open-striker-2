// The camera's view offset: the vector at 0C1BED08 rebuilt from two directions of the camera basis.
#include <cstdint>

#include "abi.h"
#include "camera/functions.h"
#include "gfx/functions.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::camera {
namespace {

constexpr uint32_t kSelectMatrixStack = 0x0C029370;   // camera_select_matrix_stack(stack)
constexpr uint32_t kMatrixTranspose = 0x0C029F00;     // gfx_mtx_transpose() (the current matrix)
constexpr uint32_t kTransformDirection = 0x0C028790;  // gfx_mtx_transform_dir(v, out)
constexpr uint32_t kScaleToLength = 0x0C02A100;       // vec_scale_to_len(out, v; length)

constexpr uint32_t kViewOffset = 0x0C1BED08;          // vec3, and a second vec3 at +16
constexpr uint32_t kSecondVector = 16;
constexpr uint32_t kDirectionA = 0x0C18A8F0;          // vec3 transformed into the view offset
constexpr uint32_t kDirectionB = 0x0C18A8D0;          // vec3 transformed into +16, then added to the view offset
constexpr uint32_t kStackTwo = 2, kStackOne = 1;
constexpr float kOffsetLength = 436.5f;               // 0x43DA4000

}  // namespace

// camera_compute_view_offset_436_5 @0C02BB50: with matrix stack 2 selected and its matrix transposed, transforms
// direction A into the view offset; transposes back, selects stack 1, transposes, transforms direction B into the
// view offset's second vector (+16), adds direction B itself to the view offset component by component, transforms
// the view offset in place, scales it to length 436.5 and transposes the matrix back. The original keeps the view
// offset's address in r14 from the first transform on (its other callee-saved registers hold the routine addresses).
// Its float moves are single moves; its callees (gfx_mtx_transpose, gfx_mtx_transform_dir) already require
// FPSCR.SZ = 0.
void compute_view_offset() {
    gfx::vector_unit::require_single_moves("camera_compute_view_offset_436_5");
    const ContextPointer offset{kViewOffset};
    GuestFrame frame(16);   // saved r14, r13, r12 and pr
    call::camera_select_matrix_stack(kStackTwo);
    call::gfx_mtx_transpose();
    call_game(kTransformDirection, offset, kDirectionA, kViewOffset);
    call_game(kMatrixTranspose, offset);
    call_game(kSelectMatrixStack, offset, kStackOne);
    call_game(kMatrixTranspose, offset);
    call_game(kTransformDirection, offset, kDirectionB, kViewOffset + kSecondVector);
    for (uint32_t component = 0; component < 12; component += 4) {
        store<float>(kViewOffset + component,
                     load<float>(kViewOffset + component) + load<float>(kDirectionB + component));
    }
    call_game(kTransformDirection, offset, kViewOffset, kViewOffset);
    call_game(kScaleToLength, offset, kViewOffset, kViewOffset, kOffsetLength);
    call_game(kMatrixTranspose, offset);
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C02BB50, camera_compute_view_offset_436_5, game::camera::compute_view_offset)
