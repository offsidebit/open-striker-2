// Maple device information of the Katana SDK's peripheral library (libshinobi kdDev*).
//
// A device-information block starts with the word of the functions the device supports (one bit per function, the
// first function in bit 31) followed by one function-data word per supported function, in bit order from bit 31
// down.
#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {

// kdDevGetFD: the address of the function-data word of `function` (a single function bit) in the device-information
// block `info`, or 0 when the device does not support that function.
uint32_t kd_dev_get_fd(uint32_t info, uint32_t function) {
    constexpr int32_t kFunctionBits = 32;
    constexpr uint32_t kFirstFunction = 0x80000000;
    const uint32_t supported = load<uint32_t>(info);
    uint32_t dataWord = info + 4;
    uint32_t bit = kFirstFunction;
    for (int32_t i = 0; i < kFunctionBits; ++i, bit >>= 1) {
        if ((supported & bit) == 0) continue;
        if (function == bit) return dataWord;
        dataWord += 4;
    }
    return 0;
}

// kdDevGetControllerInfo: stores the controller function-data word of the device `info` (the buttons and axes it
// has) in `result`, its four bytes read in big-endian order. Returns 0, or -1 when the device is not a controller.
int32_t kd_dev_get_controller_info(uint32_t result, uint32_t info) {
    constexpr uint32_t kGetFunctionData = 0x0C0313DA;   // kdDevGetFD(info, function)
    constexpr uint32_t kControllerFunction = 1;
    constexpr uint32_t kFrameBytes = 12;                // pr and the two spilled arguments
    GuestFrame frame(kFrameBytes);
    const uint32_t data = call_game<uint32_t>(kGetFunctionData, info, kControllerFunction);
    if (data == 0) return -1;
    uint32_t value = 0;
    for (uint32_t i = 0; i < 4; ++i) value = value << 8 | load<uint8_t>(data + i);
    store<uint32_t>(result, value);
    return 0;
}

// kdDevGetVibrationInfo: stores the first two bytes of the vibration function-data word of the device `info` in
// `result` as two words (+0 and +4). Returns 0, or -1 when the device has no vibration function.
int32_t kd_dev_get_vibration_info(uint32_t result, uint32_t info) {
    constexpr uint32_t kGetFunctionData = 0x0C0313DA;   // kdDevGetFD(info, function)
    constexpr uint32_t kVibrationFunction = 0x100;
    constexpr uint32_t kFrameBytes = 12;                // pr and the two spilled arguments
    GuestFrame frame(kFrameBytes);
    const uint32_t data = call_game<uint32_t>(kGetFunctionData, info, kVibrationFunction);
    if (data == 0) return -1;
    store<uint32_t>(result, load<uint8_t>(data));
    store<uint32_t>(result + 4, load<uint8_t>(data + 1));
    return 0;
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C0313DA, kdDevGetFD, game::sdk::kd_dev_get_fd)
VS2_GAME_FUNCTION(0x0C03140A, kdDevGetControllerInfo, game::sdk::kd_dev_get_controller_info)
VS2_GAME_FUNCTION(0x0C031612, kdDevGetVibrationInfo, game::sdk::kd_dev_get_vibration_info)
