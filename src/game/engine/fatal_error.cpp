// The game's fatal-error exit: records the error, shuts the hardware down and leaves
// through the BIOS vector at 8C0000E0.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kErrorCode = 0x0C361F0C;     // word: the first argument
constexpr uint32_t kErrorDetail = 0x0C361F10;   // word: the second argument

}  // namespace

// fatal_error (code, detail): stores both, runs the hardware shutdown, then jumps on to the BIOS exit. (The original
// also keeps the caller's return address in the word after them, which nothing reads.)
void fatal_error(uint32_t code, uint32_t detail) {
    {
        GuestFrame frame(4);   // saved pr
        store<uint32_t>(kErrorCode, code);
        store<uint32_t>(kErrorDetail, detail);
        call::engine_close_gd_file_chain();
    }
    call::engine_jump_via_8c0000e0.tail();
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C10D9EC, fatal_error, game::engine::fatal_error)
