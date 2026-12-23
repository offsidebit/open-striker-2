// Forwarders to the current disc device object (the word at 0C18A508; siblings gd_dev_call_54 / gd_dev_call_3c in
// engine/system_calls.cpp).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kDevicePointer = 0x0C18A508;   // word: the current disc device object, 0 when none
constexpr uint32_t kMethod20 = 20;             // device object: function words; +20 is gdfs_shutdown_close_all
constexpr uint32_t kMethod48 = 48;             // returns an open file handle or 0 (asset_load.cpp, soft_reset.cpp)
constexpr uint32_t kDeviceRegister = 14;          // the original keeps the device in r14 across the call

}  // namespace

// gd_dev_call_14_and_clear_current @0C021DA6: when there is a current device, calls its function at +20
// (r14 holding the device) and then clears the current device word.
void device_shut_down() {
    GuestFrame frame(8);   // r14 and pr
    const uint32_t device = load<uint32_t>(kDevicePointer);
    if (device == 0) return;
    {
        const LentRegister held(kDeviceRegister, device);
        call_game(load<uint32_t>(device + kMethod20));
    }
    store<uint32_t>(kDevicePointer, 0);
}

// gd_dev_call_30 @0C021E78: tail-calls the current device's function at +48; 0 when there is no device.
uint32_t device_open_request() {
    const uint32_t device = load<uint32_t>(kDevicePointer);
    if (device == 0) return 0;
    return tail_call_game<uint32_t>(load<uint32_t>(device + kMethod48));
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C021DA6, gd_dev_call_14_and_clear_current, game::sdk::device_shut_down)
VS2_GAME_FUNCTION(0x0C021E78, gd_dev_call_30, game::sdk::device_open_request)
