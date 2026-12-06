// The pad scan's branch for a port whose request asks for a read (pad_status_scan.cpp, kStateStep28): the pad's
// button words are cleared and the eight bytes the device returned are copied to the port's slot of a table.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kDeviceBytes = 0x0C1C01D0;   // 8 bytes per slot
constexpr uint32_t kSlotBytes = 8;

constexpr uint32_t kPadButtonsLow = 0, kPadButtonsHigh = 4;   // pad record words cleared
constexpr uint32_t kPadRequestStatus = 36;                    // pad record: address of the request's status
constexpr uint32_t kPadDeviceBytes = 40;                      // pad record: address of the slot filled here
constexpr uint32_t kRequestStatusOffset = 20;
constexpr uint32_t kEntryData = 8;                            // port entry: the received block; data from +8

}  // namespace

// engine_state_step_28 @0C03F3A0: (slot, pad, port entry, request). Clears the pad's words +0 and +4, points its
// +36 at the request's status (+20) and its +40 at slot `slot` of 0C1C01D0, and copies the eight bytes from +8 of
// the port entry's received block into that slot, first to last.
void pad_copy_device_bytes(uint32_t slot, uint32_t pad, uint32_t entry, uint32_t request) {
    const uint32_t source = load<uint32_t>(entry + kEntryData) + 8;
    store<uint32_t>(pad + kPadButtonsHigh, 0);
    store<uint32_t>(pad + kPadButtonsLow, 0);
    store<uint32_t>(pad + kPadRequestStatus, request + kRequestStatusOffset);
    const uint32_t destination = kDeviceBytes + (slot << 3);
    store<uint32_t>(pad + kPadDeviceBytes, destination);
    for (uint32_t i = 0; i < kSlotBytes; ++i) store<uint8_t>(destination + i, load<uint8_t>(source + i));
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03F3A0, engine_state_step_28, game::input::pad_copy_device_bytes)
