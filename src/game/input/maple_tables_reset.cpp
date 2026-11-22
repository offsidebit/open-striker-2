// Resetting the maple port tables with interrupts masked (run by game_main_init).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kResetTables = 0x0C031D40;    // maple_reset_tables(context, buffer a, buffer b)
constexpr uint32_t kResetArgument = 0x0C3623D8;  // word: the caller's argument, kept for later
constexpr uint32_t kBufferA = 0x0C285CCB;        // both buffers rounded down to 32 bytes
constexpr uint32_t kBufferB = 0x0C291CEA;
constexpr uint32_t kBufferAlignment = ~31u;
constexpr uint32_t kImaskBits = 0xF0;
constexpr uint32_t kImaskFourteen = 0xE0;        // interrupt level 14

}  // namespace

// maple_tables_reset_masked @0C1232C0: at interrupt level 14, stores `argument` and resets the tables; then lowers
// the interrupt level to 0 (it does not restore the previous level).
void tables_reset_masked(uint32_t argument) {
    GuestFrame frame(20);   // pr and 16 bytes of locals
    const uint32_t masked = (get_sr(&g_cpu) & ~kImaskBits) | kImaskFourteen;
    store<uint32_t>(kResetArgument, argument);
    set_sr(&g_cpu, masked);
    call_game(kResetTables, 0, kBufferA & kBufferAlignment, kBufferB & kBufferAlignment);
    set_sr(&g_cpu, get_sr(&g_cpu) & ~kImaskBits);
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C1232C0, maple_tables_reset_masked, game::input::tables_reset_masked)
