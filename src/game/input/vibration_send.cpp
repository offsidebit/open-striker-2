// Starting a vibration: the parameters are sent to the vibration unit of a controller.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "input/functions.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kVibrationFunction = 0x100;
constexpr int32_t kNotVibrationUnit = -2, kSendFailed = -1;

}  // namespace

// vibration_send_params -> 0, -2 when the unit is not a vibration unit, -1 when the command was not accepted. The
// original builds the unit's four condition bytes from the parameters: unit << 4 | flags bit 0; the power in bits 4..6
// (positive) or 0..2 (negative) with the flags' bits 0x88, a power of 1 or -1 doubled without them; the frequency; the
// increment. No device here takes them (device_set_condition). The count is always 1.
int32_t vibration_send_params(uint32_t unit, VibrationParameters& /*parameters*/, uint32_t /*count*/) {
    if (call::vibration_unit_present(unit) == 0) return kNotVibrationUnit;
    const int32_t sent = static_cast<int32_t>(call::maple_mpdrv_extra_call_checked(unit, kVibrationFunction, 0u, 1u));
    return sent < 0 ? kSendFailed : 0;
}

// vibration_start -> -2 when the unit is not a vibration unit, else vibration_send_params.
int32_t vibration_start(uint32_t unit, VibrationParameters& parameters) {
    if (call::vibration_unit_present_stub(unit) == 0) return kNotVibrationUnit;
    return call::vibration_send_params(unit, parameters, 1u);
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C037006, vibration_send_params, game::input::vibration_send_params)
VS2_GAME_FUNCTION(0x0C02418A, vibration_start, game::input::vibration_start)
