// Katana SDK (libshinobi) syCfgGetDefaultLanguage: the console's language setting from the boot ROM's system
// information block.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"

namespace vs2::game::sdk {

// syCfgGetDefaultLanguage: (out) -> 0 with the language (the information block's byte +11, sign-extended) in
// `out`; -1 with `out` at 0 when the block cannot be read.
int32_t sy_cfg_get_default_language(int32_t& out) {
    constexpr uint32_t kLanguage = 11;            // s8 in the block
    out = 0;
    const uint32_t block = call::sys_cfg_get_block_info_if_ready();
    if (block == 0) return -1;
    out = load<int8_t>(block + kLanguage);
    return 0;
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C023E32, syCfgGetDefaultLanguage, game::sdk::sy_cfg_get_default_language)
