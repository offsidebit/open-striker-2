// Keeping eight bytes of the BIOS system information block (+16..+23) in step with block 5 of flash partition 2,
// through the flash manager.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "sdk/functions.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kReformat = 0x0C03F968;      // 0C03F968(0) -> 0 on success: run after a bad header
constexpr uint32_t kSysInfo = 0x0C036F18;       // sys_bios_call_3() -> address of the system information block

constexpr uint32_t kPartition = 2, kBlock = 5;
constexpr int32_t kBadHeader = -8, kFailed = -1;
constexpr uint32_t kBusy = 2, kDone = 1;
constexpr uint32_t kSettingsOffset = 16;        // in the system information block
constexpr uint32_t kSettingsBytes = 8;
constexpr uint32_t kSingleByteFields = 4;       // mask bits 0..3: bytes 7, 6, 5, 4; bit 4: bytes 0..3

// Runs the flash manager's current request to its end; true when it succeeded.
bool finish_request() {
    uint32_t status;
    do {
        status = call::flash_manager_status_step();
    } while (status == kBusy);
    return status == kDone;
}

}  // namespace

// sys_cfg_sync_flash_block5: reads block 5 of flash partition 2 (opened with `work_buffer`; a bad header is
// repaired first). With `mask` 0 the block's first eight bytes are copied to the system information block's
// settings; otherwise the fields `mask` selects are copied from the settings into the block, which is written
// back. Returns 0, or -1 when a flash step fails.
int32_t sync_flash_config(uint32_t mask, uint32_t work_buffer) {
    GuestFrame frame(80);   // r11..r14, pr and the 60-byte block buffer
    const uint32_t block = frame[0];
    const int32_t opened = call::flash_manager_open(kPartition, work_buffer);
    if (opened == kBadHeader) {
        if (call_game<uint32_t>(kReformat, 0) != 0) return kFailed;
    } else if (opened != 0) {
        return kFailed;
    }
    if (static_cast<uint32_t>(call::fmMngRead(kBlock, block)) != 0) return kFailed;
    if (!finish_request()) return kFailed;

    const uint32_t settings = call_game<uint32_t>(kSysInfo) + kSettingsOffset;
    if (mask == 0) {
        for (uint32_t i = 0; i < kSettingsBytes; ++i) store<uint8_t>(settings + i, load<uint8_t>(block + i));
        return 0;
    }
    int32_t fields = static_cast<int32_t>(mask);
    for (uint32_t field = 0; field <= kSingleByteFields; ++field, fields >>= 1) {
        if ((fields & 1) == 0) continue;
        const uint32_t last = kSettingsBytes - 1 - field;
        store<uint8_t>(block + last, load<uint8_t>(settings + last));
        if (field == kSingleByteFields) {
            // The last field is the word at bytes 0..3, copied from its top byte down.
            for (uint32_t i = 1; i <= 3; ++i) store<uint8_t>(block + last - i, load<uint8_t>(settings + last - i));
        }
    }
    if (static_cast<uint32_t>(call::fmMngWrite(kBlock, block)) != 0) return kFailed;
    return finish_request() ? 0 : kFailed;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C03737C, sys_cfg_sync_flash_block5, game::engine::sync_flash_config)
