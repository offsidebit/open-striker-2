// The view direction set from two angles, or from one of the preset views.
#include "abi.h"
#include "camera/aim_state.h"
#include "math/current_matrix.h"

namespace vs2::game::camera {

// cam_set_view_offsets(heading, elevation, preset): preset 0 stores the two 16-bit angles (0C2E48FA, 0C2E48FC) and
// clears the preset flag (0C2E48F8); a preset n copies the 4 x 3 floats of entry n - 1 of the table 0C17BBA0 to
// 0C2E490C and uses the angles 0 and 24576 with the flag set. The current matrix becomes Ry(heading) * Rx(elevation),
// its -z axis is stored as the view direction (0C2E4900) and passed to gfx_set_offset_vec3, and the display block's
// float +128 (context +36) to gfx_set_blend_clamped.
void set_view_angles(ContextPointer context, uint32_t heading, uint32_t elevation, uint32_t preset) {
    constexpr uint32_t kPresets = 0x0C17BBA0;         // 48-byte entries of 4 rows of x, y, z
    constexpr uint32_t kPresetSize = 48, kRowSize = 12;
    constexpr uint32_t kPresetElevation = 24576;
    constexpr uint32_t kSetOffset = 0x0C114C2C;       // gfx_set_offset_vec3(x, y, z)
    constexpr uint32_t kSetBlend = 0x0C114A72;        // gfx_set_blend_clamped(value)
    constexpr uint32_t kCtxDisplayBlock = 36, kDisplayBlend = 128;
    math::require_single_moves("camera set_view_angles with FPSCR.SZ=1");
    AimBlock& aim = aim_block("cam_set_view_offsets");

    if (preset != 0) {
        const uint32_t entry = kPresets + (preset - 1) * kPresetSize;
        for (int row = 0; row < AimBlock::kRows; ++row) {
            const uint32_t from = entry + static_cast<uint32_t>(row) * kRowSize;
            aim.set_row(row, {load<float>(from), load<float>(from + 4), load<float>(from + 8)});
        }
        heading = 0;
        elevation = kPresetElevation;
        aim.set_preset_flag(1);
    } else {
        aim.set_preset_flag(0);
    }
    aim.set_heading(static_cast<uint16_t>(heading));
    aim.set_elevation(static_cast<uint16_t>(elevation));

    float* m = math::current_matrix();
    for (int i = 0; i < 16; ++i) m[i] = i % 5 == 0 ? 1.0f : 0.0f;
    math::rotate_current_y(static_cast<uint32_t>(static_cast<int16_t>(aim.heading())));
    math::rotate_current_x(static_cast<uint32_t>(static_cast<int16_t>(aim.elevation())));
    const math::Vec4 forward = math::transform(m, {0.0f, 0.0f, -1.0f, 0.0f});
    aim.set_direction(forward.x, forward.y, forward.z);

    GuestFrame frame(36);    // saved r9..r12, pr and 16 bytes of locals
    call_game(kSetOffset, aim.direction(0), aim.direction(1), forward.z);
    call_game(kSetBlend, load<float>(load<uint32_t>(context.address + kCtxDisplayBlock) + kDisplayBlend));
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C0DE00A, cam_set_view_offsets, game::camera::set_view_angles)
