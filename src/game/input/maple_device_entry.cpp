// Small accessors of the Maple driver's device entries (maple_get_device_entry, maple.cpp: the 44-byte entry of a
// port) and the byte-order flag word of its context. The accessors of the jump stubs in engine/jump_thunks.cpp.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kGetDeviceEntry = 0x0C03D868;  // maple_get_device_entry(index) -> the entry's address
constexpr uint32_t kEntryWord32 = 32;
constexpr uint32_t kEntryByte12 = 12;
constexpr uint32_t kEntryByte13 = 13;

}  // namespace

// maple_device_entry_word32_equals @0C03D8D0: 1 when the word at +32 of the device entry equals `value`. The value is
// kept in the original's 4-byte local while the entry lookup runs.
uint32_t device_entry_word32_equals(uint32_t index, uint32_t value) {
    GuestFrame frame(8);   // pr and the local
    store<uint32_t>(frame[0], value);
    const uint32_t entry = call_game<uint32_t>(kGetDeviceEntry, index);
    return load<uint32_t>(entry + kEntryWord32) == load<uint32_t>(frame[0]) ? 1 : 0;
}

// maple_device_entry_byte12_get @0C03D8F4: the byte at +12 of the device entry.
uint32_t device_entry_byte12_get(uint32_t index) {
    GuestFrame frame(4);   // pr
    const uint32_t entry = call_game<uint32_t>(kGetDeviceEntry, index);
    return load<uint8_t>(entry + kEntryByte12);
}

// maple_device_entry_byte13_set @0C03D904: sets the byte at +13 of the device entry to 1 (and returns 1, as the
// original leaves the value in r0).
uint32_t device_entry_byte13_set(uint32_t index) {
    GuestFrame frame(4);   // pr
    const uint32_t entry = call_game<uint32_t>(kGetDeviceEntry, index);
    store<uint8_t>(entry + kEntryByte13, 1);
    return 1;
}

// maple_ctx_load_10c4 @0C03D93E: the byte-order flag word of the Maple context.
uint32_t context_byte_order_flag() { return MapleContext::current().byte_order_flag(); }

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03D8D0, maple_device_entry_word32_equals, game::input::device_entry_word32_equals)
VS2_GAME_FUNCTION(0x0C03D8F4, maple_device_entry_byte12_get, game::input::device_entry_byte12_get)
VS2_GAME_FUNCTION(0x0C03D904, maple_device_entry_byte13_set, game::input::device_entry_byte13_set)
VS2_GAME_FUNCTION(0x0C03D93E, maple_ctx_load_10c4, game::input::context_byte_order_flag)
