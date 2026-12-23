// The address of the BIOS system information block, for the sys_cfg_read_flash_byte_* helpers: only once
// sys_bios_read_info has read it without an error.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"

namespace vs2::game::engine {

// sys_bios_read_info(); when that returns 0, continues into sys_bios_call_3 (a tail call) for the block's address;
// otherwise returns 0.
uint32_t sys_info_block_if_ready() {
    uint32_t status;
    {
        GuestFrame frame(4);   // pr
        status = call::sys_bios_read_info();
    }
    if (status != 0) return 0;
    return call::sys_bios_call_3.tail();
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C023ECC, sys_cfg_get_block_info_if_ready, game::engine::sys_info_block_if_ready)
