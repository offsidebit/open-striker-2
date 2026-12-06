// The Kamui callback table's defaults: sys_table_entry_set_masked (engine/interrupts.cpp) calls this when it is
// asked to install no function, to put the library's own empty callback back into the entry. Only the function
// word of the 8-byte entry {function, argument} at state + 564 is written.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {

// Restores the default function of entry `index` (0..8; any other index leaves the table alone) of the callback
// table of the Kamui state block `state`. Returns what the original leaves in r0: the entry's offset in the
// block, or `index` when nothing was written.
uint32_t restore_default_callback(uint32_t state, uint32_t index) {
    constexpr uint32_t kTable = 564, kEntryBytes = 8;
    // The defaults: the empty render-done and list-done callbacks, the empty `rts` fragments around them, the
    // empty wait callback, and the PVR register-0x40 switch.
    constexpr uint32_t kDefaults[] = {
        0x0C04A072,   // km_render_done_callback
        0x0C04A076,   // gfx_unused_code_rts_render_done_plus4
        0x0C04A07A,   // gfx_unused_code_rts_render_done_plus8
        0x0C04A0A0,   // gfx_unused_code_rts_list_done_minus8
        0x0C04A0A4,   // gfx_unused_code_rts_list_done_minus4
        0x0C04A0A8,   // km_list_done_callback
        0x0C04A0AC,   // gfx_unused_code_rts_list_done_plus4
        0x0C04A0B0,   // pvr_wait_callback
        0x0C04A0B4,   // gfx_pvr_set_reg_0x40_dispatch
    };
    if (index >= sizeof kDefaults / sizeof kDefaults[0]) return index;
    const uint32_t offset = kTable + kEntryBytes * index;
    store<uint32_t>(state + offset, kDefaults[index]);
    return offset;
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C049B78, sdk_select_by_index_0_3, game::sdk::restore_default_callback)
