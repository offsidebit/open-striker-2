// Copies a port's eight saved assignment bytes (saved settings record, eight bytes per port from +2) into
// the live per-port copy at 0C361F18. Called with port 0 and 1 by the main menu, by the slot-entry step, and as the
// tail of save_init_slot_entry (save_entries.cpp), which returns this function's result.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "save/settings_record.h"

namespace vs2::game::save {
namespace {

// Saved settings, 8 assignment bytes per port.
constexpr uint32_t kSavedBytes = kSettingsAddress + offsetof(SettingsRecord, assignments);
constexpr uint32_t kLiveBytes = 0x0C361F18;        // live copy, 8 bytes per port
constexpr uint32_t kBytesPerPort = 8;

}  // namespace

// match_store_stat_bytes(port): copies bytes 0..7 in order. The original loads each byte sign-extended into r0,
// so the value left in r0 (save_init_slot_entry's result) is byte 7, sign-extended.
int32_t copy_port_block(uint32_t port) {
    const uint32_t from = kSavedBytes + port * kBytesPerPort;
    const uint32_t to = kLiveBytes + port * kBytesPerPort;
    int32_t last = 0;
    for (uint32_t i = 0; i < kBytesPerPort; ++i) {
        last = load<int8_t>(from + i);
        store<uint8_t>(to + i, static_cast<uint8_t>(last));
    }
    return last;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C110D84, match_store_stat_bytes, game::save::copy_port_block)
