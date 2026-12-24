// Small library entry points that install a callback in the Kamui state block's callback table
// (sys_table_entry_set_masked, 8-byte entries {function, argument} at state + 564).
#include "abi.h"
#include "engine/functions.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kKamuiState = 0x0C18B0C8;     // pointer to the Kamui state block

// Installs `function` (no argument) as entry `index`. The library spills the function into its frame (never read
// back) and keeps pr above it. Returns 0.
int32_t set_callback_entry(uint32_t index, uint32_t function) {
    call::sys_table_entry_set_masked(load<uint32_t>(kKamuiState), index, function, 0u);
    return 0;
}

}  // namespace

// sdk_table_set_entry_8 / _9: entries 8 and 9 of the callback table.
int32_t set_callback_entry_8(uint32_t function) { return set_callback_entry(8, function); }
int32_t set_callback_entry_9(uint32_t function) { return set_callback_entry(9, function); }

// engine_table_entry_set_call: installs `function` with `argument` as entry 0. Both go through the frame (the
// function is read back from it as the third argument). Returns 0.
int32_t set_callback_entry_0(uint32_t function, uint32_t argument) {
    const uint32_t keptFunction = function;
    call::sys_table_entry_set_masked(load<uint32_t>(kKamuiState), 0u, keptFunction, argument);
    return 0;
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C04A03E, sdk_table_set_entry_8, game::sdk::set_callback_entry_8)
VS2_GAME_FUNCTION(0x0C04A058, sdk_table_set_entry_9, game::sdk::set_callback_entry_9)
VS2_GAME_FUNCTION(0x0C049CFE, engine_table_entry_set_call, game::sdk::set_callback_entry_0)
