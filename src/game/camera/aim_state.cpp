// The camera's aim block: host copy and its guest mirror (see aim_state.h).
#include "camera/aim_state.h"

#include "camera/bridge.h"
#include "guest.h"

namespace vs2::game::camera {
namespace {

// Guest home of the block.
constexpr uint32_t kPresetFlag = 0x0C2E48F8;   // u8
constexpr uint32_t kHeading = 0x0C2E48FA;      // u16
constexpr uint32_t kElevation = 0x0C2E48FC;    // u16
constexpr uint32_t kDirection = 0x0C2E4900;    // 3 floats
constexpr uint32_t kRowsAddress = 0x0C2E490C;  // 4 rows of 3 floats (AimBlock::kRows)
constexpr uint32_t kRowSize = 12;
constexpr uint32_t kYaw = 0x0C2E4944;          // u16
constexpr uint32_t kPitch = 0x0C2E4946;        // u16

AimBlock g_block;
bool g_loaded = false;

bool same_float(float host, uint32_t address) { return float_bits(host) == load<uint32_t>(address); }

}  // namespace

AimBlock::Row AimBlock::row(int32_t index) const {
    if (index >= 0 && index < kRows) return rows_[index];
    const uint32_t entry = kRowsAddress + kRowSize * static_cast<uint32_t>(index);
    return {load<float>(entry), load<float>(entry + 4), load<float>(entry + 8)};
}

void AimBlock::set_preset_flag(int8_t value) {
    presetFlag_ = value;
    store<uint8_t>(kPresetFlag, static_cast<uint8_t>(value));
}

void AimBlock::set_heading(uint16_t value) {
    heading_ = value;
    store<uint16_t>(kHeading, value);
}

void AimBlock::set_elevation(uint16_t value) {
    elevation_ = value;
    store<uint16_t>(kElevation, value);
}

void AimBlock::set_direction(float x, float y, float z) {
    direction_[0] = x;
    direction_[1] = y;
    direction_[2] = z;
    store<float>(kDirection, x);
    store<float>(kDirection + 4, y);
    store<float>(kDirection + 8, z);
}

void AimBlock::set_row(int index, const Row& value) {
    rows_[index] = value;
    const uint32_t entry = kRowsAddress + kRowSize * static_cast<uint32_t>(index);
    store<float>(entry, value.x);
    store<float>(entry + 4, value.height);
    store<float>(entry + 8, value.z);
}

void AimBlock::set_yaw(uint16_t value) {
    yaw_ = value;
    store<uint16_t>(kYaw, value);
}

void AimBlock::set_pitch(uint16_t value) {
    pitch_ = value;
    store<uint16_t>(kPitch, value);
}

void AimBlock::pull() {
    presetFlag_ = load<int8_t>(kPresetFlag);
    heading_ = load<uint16_t>(kHeading);
    elevation_ = load<uint16_t>(kElevation);
    for (int axis = 0; axis < 3; ++axis) direction_[axis] = load<float>(kDirection + 4 * axis);
    for (int index = 0; index < kRows; ++index) {
        const uint32_t entry = kRowsAddress + kRowSize * static_cast<uint32_t>(index);
        rows_[index] = {load<float>(entry), load<float>(entry + 4), load<float>(entry + 8)};
    }
    yaw_ = load<uint16_t>(kYaw);
    pitch_ = load<uint16_t>(kPitch);
}

const char* AimBlock::drifted() const {
    if (presetFlag_ != load<int8_t>(kPresetFlag)) return "preset flag";
    if (heading_ != load<uint16_t>(kHeading)) return "heading";
    if (elevation_ != load<uint16_t>(kElevation)) return "elevation";
    for (int axis = 0; axis < 3; ++axis)
        if (!same_float(direction_[axis], kDirection + 4 * axis)) return "direction";
    for (int index = 0; index < kRows; ++index) {
        const uint32_t entry = kRowsAddress + kRowSize * static_cast<uint32_t>(index);
        if (!same_float(rows_[index].x, entry) || !same_float(rows_[index].height, entry + 4) ||
            !same_float(rows_[index].z, entry + 8))
            return "rows";
    }
    if (yaw_ != load<uint16_t>(kYaw)) return "yaw";
    if (pitch_ != load<uint16_t>(kPitch)) return "pitch";
    return nullptr;
}

AimBlock& aim_block(const char* who) { return bridge_enter(g_block, g_loaded, "aim block", who); }

}  // namespace vs2::game::camera
