// Katana SDK (libshinobi) syCfgGetDefaultLanguage: the console's language setting from the boot ROM's system
// information block.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {

// syCfgGetDefaultLanguage: (out) -> 0 with the language (the information block's byte +11, sign-extended) stored at
// out; -1 for a null out, or with out left at 0 when the block cannot be read.
int32_t sy_cfg_get_default_language(uint32_t out) {
    constexpr uint32_t kInfoBlock = 0x0C023ECC;   // sys_cfg_get_block_info_if_ready() -> the block, or 0
    constexpr uint32_t kLanguage = 11;            // s8 in the block
    if (out == 0) return -1;
    GuestFrame frame(8);   // r14, pr
    store<uint32_t>(out, 0);
    const uint32_t block = call_game<uint32_t>(kInfoBlock);
    if (block == 0) return -1;
    store<int32_t>(out, load<int8_t>(block + kLanguage));
    return 0;
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C023E32, syCfgGetDefaultLanguage, game::sdk::sy_cfg_get_default_language)
