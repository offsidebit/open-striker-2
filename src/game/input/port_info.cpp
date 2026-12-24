// Decoding the three-byte controller information block of a port into its five fields.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "input/functions.h"
#include "records.h"
#include "sdk/functions.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kInfoKind = 2;
constexpr int32_t kNoDevice = -1;

constexpr uint32_t kLowNibbleMask = 0xF;
constexpr uint32_t kRowScale = 5;      // second field is (byte + 1) * 32
constexpr uint32_t kFlagShift = 7;

}  // namespace

// Writes five halfwords to `out` from the info bytes of the device behind `request`: (b0 + 1), (b1 + 1) * 32,
// the high and low nibbles of b2, and bit 7 of b3. Returns 0, or -1 when there is no such device.
int32_t read_port_info(StorageInfo& out, uint32_t request) {
    const uint32_t info_address = call::kdDevGetFD(request, kInfoKind);
    if (info_address == 0) return kNoDevice;
    const DeviceInfoBytes info(info_address);
    out.partitions = static_cast<uint16_t>(info.byte(0) + 1);
    out.blockBytes = static_cast<uint16_t>((info.byte(1) + 1) << kRowScale);
    out.writePhases = static_cast<uint16_t>((info.byte(2) >> 4) & kLowNibbleMask);
    out.readPhases = static_cast<uint16_t>(info.byte(2) & kLowNibbleMask);
    out.removable = static_cast<uint16_t>((info.byte(3) >> kFlagShift) & 1);
    return 0;
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C031454, pad_read_port_info_five_fields, game::input::read_port_info)
