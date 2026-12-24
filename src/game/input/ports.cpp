// The controller and memory card slots: what is in them and whether it is ready.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "input/functions.h"
#include "records.h"
#include "sdk/functions.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kPortIndexTable = 0x0C12A8D0;       // one word per slot: the Maple port number
constexpr uint32_t kPortInfoTable = 0x0C362338;        // 40-byte records, one per slot
constexpr uint32_t kPortInfoStride = 40;

}  // namespace

// Calls maple_get_request_entry and returns its result.
uint32_t touch_request_entry(uint32_t index) {
    return call::maple_get_request_entry(index);
}

// True when the port slot's entry is valid (first byte nonzero) and the
// request entry's first word has bit 1 set.
int port_is_ready(uint32_t slot) {
    const uint32_t port = bus::load<uint32_t>(kPortIndexTable + 4 * slot);
    const uint32_t entry = call::maple_get_port_entry(port);
    const uint32_t request = call::maple_get_request_entry(port);
    if (bus::load<int8_t>(entry) == 0) return 0;
    return (bus::load<uint32_t>(request) & 2) != 0 ? 1 : 0;
}

// Like port_is_ready, but additionally requires that claiming the port
// (0x0C03D8F4) reports 0.
int port_can_start(uint32_t slot) {
    const uint32_t port = bus::load<uint32_t>(kPortIndexTable + 4 * slot);
    const uint32_t entry = call::maple_get_port_entry(port);
    const uint32_t request = call::maple_get_request_entry(port);
    if (bus::load<int8_t>(entry) == 0) return 0;
    if (call::maple_device_entry_byte12_get(port) != 0) return 0;
    return (bus::load<uint32_t>(request) & 2) != 0 ? 1 : 0;
}

// Address of the 40-byte info record of slot `slot`.
uint32_t port_info_record(uint32_t slot) { return slot * kPortInfoStride + kPortInfoTable; }

// Reads the device info bytes of `port` and unpacks them into the output
// record: halfwords at +0 (byte0 + 1), +2 ((byte1 + 1) * 32), +4 (high nibble
// of byte2), bytes at +6 (bits 6-7 of byte3) and +7 (bit 5 of byte3).
// Returns 0, or -1 when the device returns no data.
int port_read_info(ScreenInfo& output, uint32_t info) {
    const uint32_t data_address = call::kdDevGetFD(info, 4u);
    if (data_address == 0) return -1;
    const DeviceInfoBytes data(data_address);
    output.first = static_cast<uint16_t>(data.byte(0) + 1);
    output.bytes = static_cast<uint16_t>((data.byte(1) + 1) << 5);
    output.third = static_cast<uint16_t>((data.byte(2) >> 4) & 0xF);
    output.fourth = static_cast<uint8_t>((data.byte(3) >> 6) & 0x3);
    output.fifth = static_cast<uint8_t>((data.byte(3) >> 5) & 0x1);
    return 0;
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C031102, maple_touch_request_entry, game::input::touch_request_entry)
VS2_GAME_FUNCTION(0x0C03F238, io_port_is_ready, game::input::port_is_ready)
VS2_GAME_FUNCTION(0x0C03F278, io_port_can_start, game::input::port_can_start)
VS2_GAME_FUNCTION(0x0C1233B4, pad_port_get, game::input::port_info_record)
VS2_GAME_FUNCTION(0x0C031522, pad_read_port_info_from_kddevgetfd, game::input::port_read_info)
