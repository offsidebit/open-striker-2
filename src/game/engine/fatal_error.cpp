// The game's fatal-error exit: records the error and where it was raised, shuts the hardware down and leaves
// through the BIOS vector at 8C0000E0.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kErrorCode = 0x0C361F0C;     // word: the first argument
constexpr uint32_t kErrorDetail = 0x0C361F10;   // word: the second argument
constexpr uint32_t kErrorCaller = 0x0C361F14;   // word: the caller's return address
constexpr uint32_t kShutdown = 0x0C10D948;      // engine_close_gd_file_chain (shutdown_hardware)
constexpr uint32_t kBiosExit = 0x0C049570;      // engine_jump_via_8c0000e0 (r4 = 1, r5..r7 as left)

}  // namespace

// fatal_error (code, detail): stores both and the caller's return address, runs the hardware shutdown, then jumps on
// to the BIOS exit with the registers the shutdown left (the exit reads r5..r7 as they are).
void fatal_error(uint32_t code, uint32_t detail) {
    {
        GuestFrame frame(4);   // saved pr
        store<uint32_t>(kErrorCode, code);
        store<uint32_t>(kErrorDetail, detail);
        store<uint32_t>(kErrorCaller, g_cpu.pr);
        call_game(kShutdown);
    }
    tail_call_game(kBiosExit);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C10D9EC, fatal_error, game::engine::fatal_error)
