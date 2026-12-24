// The Kamui display-output setting: two words of the library state, and bit 4 of its display flags, which depends
// on the cable the PVR reports.
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kOutputFirst = 0x0C23A884;
constexpr uint32_t kOutputSecond = 0x0C23A880;
constexpr uint32_t kDisplayFlags = 0x0C23A660;
constexpr uint32_t kFlag = 0x10;
constexpr uint32_t kPvrCableMode = 0xA05F689C;   // read as a whole word

}  // namespace

// gfx_store_pair_or_global: stores both arguments; with a zero second argument sets the flag, otherwise sets it
// for the cable modes 4, 5, 6 and 8 and clears it for every other mode. Returns 0.
int32_t set_display_output(uint32_t first, uint32_t second) {
    bus::store<uint32_t>(kOutputFirst, first);
    bus::store<uint32_t>(kOutputSecond, second);
    if (second == 0) {
        bus::store<uint32_t>(kDisplayFlags, bus::load<uint32_t>(kDisplayFlags) | kFlag);
        return 0;
    }
    const uint32_t mode = bus::load<uint32_t>(kPvrCableMode);
    if (mode == 4 || mode == 5 || mode == 6 || mode == 8)
        bus::store<uint32_t>(kDisplayFlags, bus::load<uint32_t>(kDisplayFlags) | kFlag);
    else
        bus::store<uint32_t>(kDisplayFlags, bus::load<uint32_t>(kDisplayFlags) & ~kFlag);
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C04B5C8, gfx_store_pair_or_global, game::gfx::set_display_output)
