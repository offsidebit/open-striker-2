// The view direction set from two angles, or from one of the preset views.
#include "abi.h"
#include "math/current_matrix.h"

namespace vs2::game::camera {

// cam_set_view_offsets(heading, elevation, preset): preset 0 stores the two 16-bit angles (0C2E48FA, 0C2E48FC) and
// clears the preset flag (0C2E48F8); a preset n copies the 4 x 3 floats of entry n - 1 of the table 0C17BBA0 to
// 0C2E490C and uses the angles 0 and 24576 with the flag set. The current matrix becomes Ry(heading) * Rx(elevation),
// its -z axis is stored as the view direction (0C2E4900) and passed to gfx_set_offset_vec3, and the display block's
// float +128 (context +36) to gfx_set_blend_clamped.
void set_view_angles(ContextPointer context, uint32_t heading, uint32_t elevation, uint32_t preset) {
    constexpr uint32_t kPresetFlag = 0x0C2E48F8;      // u8
    constexpr uint32_t kHeading = 0x0C2E48FA, kElevation = 0x0C2E48FC;    // u16 binary angles
    constexpr uint32_t kDirection = 0x0C2E4900;       // x, y, z
    constexpr uint32_t kPresetRows = 0x0C2E490C;      // 4 rows of x, y, z
    constexpr uint32_t kPresets = 0x0C17BBA0;         // 48-byte entries
    constexpr uint32_t kPresetSize = 48, kRows = 4, kRowSize = 12;
    constexpr uint32_t kPresetElevation = 24576;
    constexpr uint32_t kSetOffset = 0x0C114C2C;       // gfx_set_offset_vec3(x, y, z)
    constexpr uint32_t kSetBlend = 0x0C114A72;        // gfx_set_blend_clamped(value)
    constexpr uint32_t kCtxDisplayBlock = 36, kDisplayBlend = 128;
    math::require_single_moves("camera set_view_angles with FPSCR.SZ=1");

    if (preset != 0) {
        const uint32_t entry = kPresets + (preset - 1) * kPresetSize;
        for (uint32_t row = 0; row < kRows; ++row)
            for (uint32_t offset = 0; offset < kRowSize; offset += 4)
                store<uint32_t>(kPresetRows + row * kRowSize + offset,
                                load<uint32_t>(entry + row * kRowSize + offset));
        heading = 0;
        elevation = kPresetElevation;
        store<uint8_t>(kPresetFlag, 1);
    } else {
        store<uint8_t>(kPresetFlag, 0);
    }
    store<uint16_t>(kHeading, static_cast<uint16_t>(heading));
    store<uint16_t>(kElevation, static_cast<uint16_t>(elevation));

    float* m = math::current_matrix();
    for (int i = 0; i < 16; ++i) m[i] = i % 5 == 0 ? 1.0f : 0.0f;
    math::rotate_current_y(static_cast<uint32_t>(load<int16_t>(kHeading)));
    math::rotate_current_x(static_cast<uint32_t>(load<int16_t>(kElevation)));
    const math::Vec4 forward = math::transform(m, {0.0f, 0.0f, -1.0f, 0.0f});
    store<float>(kDirection, forward.x);
    store<float>(kDirection + 4, forward.y);
    store<float>(kDirection + 8, forward.z);

    GuestFrame frame(36);    // saved r9..r12, pr and 16 bytes of locals
    call_game(kSetOffset, load<float>(kDirection), load<float>(kDirection + 4), forward.z);
    call_game(kSetBlend, load<float>(load<uint32_t>(context.address + kCtxDisplayBlock) + kDisplayBlend));
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C0DE00A, cam_set_view_offsets, game::camera::set_view_angles)
