// The counterpart of option_set_handle (match/options.cpp): forgets the option handle.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {

// option_clear_handle: stores 0 in the option handle word at 0C18A5B0 and returns 0.
int32_t clear_option_handle() {
    constexpr uint32_t kOptionHandle = 0x0C18A5B0;
    store<uint32_t>(kOptionHandle, 0);
    return 0;
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C023D16, option_clear_handle, game::match::clear_option_handle)
