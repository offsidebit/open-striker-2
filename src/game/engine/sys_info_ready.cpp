// The address of the BIOS system information block, for the sys_cfg_read_flash_byte_* helpers: only once
// sys_bios_read_info has read it without an error.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {

// sys_bios_read_info(0); when that returns 0, continues into sys_bios_call_3 (a tail call, with that 0 still in
// the first argument register) for the block's address; otherwise returns 0.
uint32_t sys_info_block_if_ready() {
    constexpr uint32_t kReadInfo = 0x0C036E74;   // sys_bios_read_info(0) -> 0 when read
    constexpr uint32_t kSysInfo = 0x0C036F18;    // sys_bios_call_3() -> the system information block
    uint32_t status;
    {
        GuestFrame frame(4);   // pr
        status = call_game<uint32_t>(kReadInfo, 0u);
    }
    if (status != 0) return 0;
    return tail_call_game<uint32_t>(kSysInfo, status);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C023ECC, sys_cfg_get_block_info_if_ready, game::engine::sys_info_block_if_ready)
