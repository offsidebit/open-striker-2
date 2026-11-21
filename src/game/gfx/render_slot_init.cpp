// Initial contents of the 16 render slots (176-byte records at 0C1AC6B4).
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::gfx {

// Fills every render slot with the 176-byte default record at 0C18A794, then clears the refresh-pending word
// 0C18A78C. Callers do not use the result.
void gfx_init_slots() {
    constexpr uint32_t kSlotCount = 16;
    constexpr uint32_t kDefaultSlot = 0x0C18A794;
    constexpr uint32_t kRefreshPending = 0x0C18A78C;
    for (uint32_t slot = TableEntry::kAddress; slot < TableEntry::kAddress + kSlotCount * TableEntry::kBytes;
         slot += TableEntry::kBytes) {
        copy_words_unrolled(slot, kDefaultSlot, TableEntry::kBytes);
    }
    store<uint32_t>(kRefreshPending, 0);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0281C0, gfx_init_slots, game::gfx::gfx_init_slots)
