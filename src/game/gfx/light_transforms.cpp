// Bringing the light table into view space. The table at 0C1AC6B4 has 16 entries of 176 bytes; an entry is in use
// when its first halfword is not 0, and holds a direction at +104 and a position at +92 whose transformed copies go
// to +128 and +116.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kLights = 0x0C1AC6B4;
constexpr uint32_t kLightCount = 16, kLightBytes = 176;
constexpr uint32_t kPosition = 92, kViewPosition = 116, kDirection = 104, kViewDirection = 128;
constexpr uint32_t kAmbientDirection = 0x0C18A844, kViewAmbientDirection = 0x0C045CE0;

constexpr uint32_t kMatrixPush = 0x0C0297D0;        // gfx_mtx_push(matrix or 0)
constexpr uint32_t kMatrixPop = 0x0C029780;         // gfx_mtx_pop(levels)
constexpr uint32_t kInvertRigid = 0x0C0288A0;       // gfx_mtx_invert_rigid_from_registers()
constexpr uint32_t kTranspose = 0x0C029F00;         // gfx_mtx_transpose()
constexpr uint32_t kTransformDirection = 0x0C028790;   // gfx_mtx_transform_dir(v, out)
constexpr uint32_t kTransformPoint = 0x0C028730;    // gfx_mtx_transform_point_xyz(point, out)

}  // namespace

// gfx_light_table_transform_entries_to_view_space: with the current matrix pushed and replaced by its (normalised)
// rigid inverse, transforms the direction and the position of every light in use; the matrix is popped by tail
// call. The original keeps five registers and pr on the stack.
void gfx_light_table_transform_entries_to_view_space() {
    {
        GuestFrame frame(24);
        call_game(kMatrixPush, 0u);
        call_game(kInvertRigid);
        for (uint32_t i = 0;;) {
            const uint32_t light = kLights + kLightBytes * i;
            if (load<int16_t>(light) != 0) {
                call_game(kTransformDirection, light + kDirection, light + kViewDirection);
                call_game(kTransformPoint, light + kPosition, light + kViewPosition);
            }
            if (++i >= kLightCount) break;
            loop_back_edge(0x0C028442);
        }
    }
    tail_call_game(kMatrixPop, 1u);
}

// gfx_transform_first_light_and_ambient_dirs: with the current matrix transposed (its rotation inverted), the
// first light's direction and the ambient direction (0C18A844, into 0C045CE0) are transformed; the matrix is
// transposed back by tail call. The frame is pr and the table's address.
void gfx_transform_first_light_and_ambient_dirs() {
    {
        GuestFrame frame(8);
        call_game(kTranspose);
        store<uint32_t>(frame[0], kLights);
        call_game(kTransformDirection, kLights + kDirection, kLights + kViewDirection);
        call_game(kTransformDirection, kAmbientDirection, kViewAmbientDirection);
    }
    tail_call_game(kTranspose);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C028420, gfx_light_table_transform_entries_to_view_space, game::gfx::gfx_light_table_transform_entries_to_view_space)
VS2_GAME_FUNCTION(0x0C028480, gfx_transform_first_light_and_ambient_dirs, game::gfx::gfx_transform_first_light_and_ambient_dirs)
