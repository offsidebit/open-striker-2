// The Katana SDK's system configuration (libshinobi syCfg*): settings the boot ROM keeps in the system information
// block in low P1 memory (8C000068 + 16 .. + 23), which the game keeps in step with block 5 of flash partition 2.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kConfigHandle = 0x0C18A5B0;     // u32, set by option_set_handle; 0 before it
constexpr uint32_t kSoundMode = 0x8C00007E;        // byte 6 of the settings (system information block +22)
constexpr uint32_t kConfigSync = 0x0C03737C;       // sys_cfg_sync_flash_block5(mask, handle) -> -1 on failure
constexpr uint32_t kSyncSoundModeByte = 1u << 1;   // mask bit 1: write settings byte 6 to flash
constexpr int32_t kFailed = -1;

}  // namespace

// syCfgSetSoundMode: sets the console's sound mode (0 or 1) and writes it to flash. Returns 0, or -1 without a
// configuration handle, for any other mode, or when the flash write fails. The byte is stored before the flash
// write is attempted, so it stays set even when that fails.
int32_t sy_cfg_set_sound_mode(uint32_t mode) {
    GuestFrame frame(4);   // the return address
    if (load<uint32_t>(kConfigHandle) == 0) return kFailed;
    if (mode != 0 && mode != 1) return kFailed;
    store<uint8_t>(kSoundMode, static_cast<uint8_t>(mode));
    const int32_t result = call_game<int32_t>(kConfigSync, kSyncSoundModeByte, load<uint32_t>(kConfigHandle));
    return result == kFailed ? kFailed : 0;
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C023D20, syCfgSetSoundMode, game::sdk::sy_cfg_set_sound_mode)
