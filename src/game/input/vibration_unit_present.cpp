// Whether a maple unit is a vibration unit (Puru Puru pack).
#include "abi.h"
#include "guest.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kRequestEntry = 0x0C031102;   // maple_touch_request_entry(unit) -> the unit's device record
constexpr uint32_t kVibrationFunction = 0x100;   // function bit of the device word (+0)

}  // namespace

// vibration_unit_present @0C036F2C: 1 when the device word of `unit` has the vibration function bit, else 0. The
// original keeps pr and the unit in its frame across the call.
int32_t vibration_unit_present(uint32_t unit) {
    GuestFrame frame(8);
    store<uint32_t>(frame[4], g_cpu.pr);
    store<uint32_t>(frame[0], unit);
    const uint32_t device = call_game<uint32_t>(kRequestEntry, unit);
    return (load<uint32_t>(device) & kVibrationFunction) != 0 ? 1 : 0;
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C036F2C, vibration_unit_present, game::input::vibration_unit_present)
