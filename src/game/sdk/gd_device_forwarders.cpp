// Forwarders to the current disc device object (the word at 0C18A508; siblings gd_dev_call_54 / gd_dev_call_3c in
// engine/system_calls.cpp): they pass the caller's argument registers on unchanged.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kDevicePointer = 0x0C18A508;   // word: the current disc device object, 0 when none
constexpr uint32_t kMethod20 = 20;             // device object: function words
constexpr uint32_t kMethod48 = 48;             // returns an open file handle or 0 (asset_load.cpp, soft_reset.cpp)
constexpr uint32_t kDeviceRegister = 14;          // the original keeps the device in r14 across the call

}  // namespace

// gd_dev_call_14_and_clear_current @0C021DA6: when there is a current device, calls its function at +20 with the
// argument registers as given (r14 holding the device) and then clears the current device word.
void device_call_20_then_clear(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    GuestFrame frame(8);   // r14 and pr
    const uint32_t device = load<uint32_t>(kDevicePointer);
    if (device == 0) return;
    {
        const LentRegister held(kDeviceRegister, device);
        call_game(load<uint32_t>(device + kMethod20), a, b, c, d);
    }
    store<uint32_t>(kDevicePointer, 0);
}

// gd_dev_call_30 @0C021E78: tail-calls the current device's function at +48 with the argument registers as given;
// 0 when there is no device.
uint32_t device_call_48(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    const uint32_t device = load<uint32_t>(kDevicePointer);
    if (device == 0) return 0;
    return tail_call_game<uint32_t>(load<uint32_t>(device + kMethod48), a, b, c, d);
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C021DA6, gd_dev_call_14_and_clear_current, game::sdk::device_call_20_then_clear)
VS2_GAME_FUNCTION(0x0C021E78, gd_dev_call_30, game::sdk::device_call_48)
