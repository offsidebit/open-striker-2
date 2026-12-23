// Clearing of two memory card driver work areas.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "libc/functions.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kWorkBlock = 0x0C1B2550;
constexpr uint32_t kWorkBlockBytes = 1024;
constexpr uint32_t kWorkTables = 0x0C1B4968;
constexpr uint32_t kWorkTablesBytes = 2624;

}  // namespace

// save_clear_1024_block @0C032898: zeroes the 1024-byte block at 0C1B2550; returns 0.
uint32_t clear_work_block() {
    GuestFrame frame(4);   // pr
    call::mem_set_bytes(kWorkBlock, 0u, kWorkBlockBytes);
    return 0;
}

// save_init_work_tables_helper @0C0331A8: zeroes the 2624 bytes at 0C1B4968, then calls the empty hook 0C03ED28;
// returns 0.
uint32_t clear_work_tables() {
    GuestFrame frame(4);   // pr
    call::mem_set_bytes(kWorkTables, 0u, kWorkTablesBytes);
    call::engine_empty_return();
    return 0;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C032898, save_clear_1024_block, game::save::clear_work_block)
VS2_GAME_FUNCTION(0x0C0331A8, save_init_work_tables_helper, game::save::clear_work_tables)
