// The camera's aim block: the view angles and direction set by cam_set_view_offsets (view_angles.cpp), the four
// aim rows of the preset views, and the two angles camera_aim_at_point leaves for the planar shadows.
//
// The host copy is the source of truth for the camera code. Every write is mirrored at once to the block's guest
// home (0C2E48F8..0C2E4947), field by field with the original's widths, because code outside the camera still
// reads it there: the player shadow and model drawers and the ring drawer read the preset flag, the ground shadow
// drawer reads the two angles, the HUD reads the direction, and the generated originals of the camera functions
// (run by the rewrite checker) read all of it. Nothing outside the camera code writes the block; the audit mode
// (VS2_BRIDGE_AUDIT=1) checks that at every entry and reports the first field that drifted.
//
// The guest copy is read back on first use and, under the rewrite checker or with rewrites disabled, at every entry
// (bridge.h).
#pragma once
#include <cstdint>

namespace vs2::game::camera {

class AimBlock {
public:
    struct Row {
        float x, height, z;
    };
    static constexpr int kRows = 4;

    int8_t preset_flag() const { return presetFlag_; }       // 0C2E48F8: 1 while a preset view is set
    uint16_t heading() const { return heading_; }             // 0C2E48FA
    uint16_t elevation() const { return elevation_; }         // 0C2E48FC
    float direction(int axis) const { return direction_[axis]; }   // 0C2E4900: x, y, z
    uint16_t yaw() const { return yaw_; }                     // 0C2E4944
    uint16_t pitch() const { return pitch_; }                 // 0C2E4946
    // Entry `index` of the 12-byte rows at 0C2E490C. The original indexes them with any signed byte; an index
    // outside the four rows reads whatever the guest holds there.
    Row row(int32_t index) const;

    void set_preset_flag(int8_t value);
    void set_heading(uint16_t value);
    void set_elevation(uint16_t value);
    void set_direction(float x, float y, float z);
    void set_row(int index, const Row& value);
    void set_yaw(uint16_t value);
    void set_pitch(uint16_t value);

    // Refreshes the host copy from the guest one.
    void pull();
    // The first field whose guest copy differs from the host one, or nullptr.
    const char* drifted() const;

private:
    int8_t presetFlag_ = 0;
    uint16_t heading_ = 0, elevation_ = 0;
    float direction_[3] = {};
    Row rows_[kRows] = {};
    uint16_t yaw_ = 0, pitch_ = 0;
};

// The aim block, ready for the bridged function `who` to use (see the file comment for when it is refreshed).
AimBlock& aim_block(const char* who);

}  // namespace vs2::game::camera
