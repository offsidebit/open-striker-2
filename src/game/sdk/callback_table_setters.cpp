// Small library entry points that install a callback in the Kamui state block's callback table
// (sys_table_entry_set_masked, 8-byte entries {function, argument} at state + 564).
#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kKamuiState = 0x0C18B0C8;     // pointer to the Kamui state block
constexpr uint32_t kSetTableEntry = 0x0C049C82;  // sys_table_entry_set_masked(table, index, function, argument)

// Installs `function` (no argument) as entry `index`. The library spills the function into its frame (never read
// back) and keeps pr above it. Returns 0.
int32_t set_callback_entry(uint32_t index, uint32_t function) {
    constexpr uint32_t kFrameBytes = 8;  // the spilled function, pr
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[4], g_cpu.pr);
    store<uint32_t>(frame[0], function);
    call_game(kSetTableEntry, load<uint32_t>(kKamuiState), index, function, 0u);
    return 0;
}

// sdk_table_set_entry_8 / _9: entries 8 and 9 of the callback table.
int32_t set_callback_entry_8(uint32_t function) { return set_callback_entry(8, function); }
int32_t set_callback_entry_9(uint32_t function) { return set_callback_entry(9, function); }

// engine_table_entry_set_call: installs `function` with `argument` as entry 0. Both go through the frame (the
// function is read back from it as the third argument). Returns 0.
int32_t set_callback_entry_0(uint32_t function, uint32_t argument) {
    constexpr uint32_t kFrameBytes = 12;  // function, argument, pr
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[8], g_cpu.pr);
    store<uint32_t>(frame[0], function);
    store<uint32_t>(frame[4], argument);
    call_game(kSetTableEntry, load<uint32_t>(kKamuiState), 0u, load<uint32_t>(frame[0]), argument);
    return 0;
}

}  // namespace
}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C04A03E, sdk_table_set_entry_8, game::sdk::set_callback_entry_8)
VS2_GAME_FUNCTION(0x0C04A058, sdk_table_set_entry_9, game::sdk::set_callback_entry_9)
VS2_GAME_FUNCTION(0x0C049CFE, engine_table_entry_set_call, game::sdk::set_callback_entry_0)
