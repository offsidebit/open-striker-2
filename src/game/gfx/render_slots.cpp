// The 16 render slots (176-byte records at 0C1AC6B4: an s16 dirty word at +0, a four-float vector at +20).
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {

// For each of the 16 slots: copies its dirty word to the int table 0C1AD1C4 and its vector to the shadow table
// 0C1AD204 (16 bytes a slot), reloads the vector from 0C18A850 (gfx_store_vec4) and clears the dirty word; then
// clears 0C18A78C. MACL is saved and restored, as in the original.
void gfx_refresh_slots() {
    constexpr uint32_t kSlotCount = 16;
    constexpr uint32_t kDirtyShadow = 0x0C1AD1C4, kVectorShadow = 0x0C1AD204, kVectorBytes = 16;
    constexpr uint32_t kDefaultVector = 0x0C18A850, kRefreshPending = 0x0C18A78C;
    constexpr uint32_t kStoreVector = 0x0C0283D0;   // gfx_store_vec4(slot, source)
    constexpr uint32_t kFrameBytes = 36;            // seven saved registers, pr and MACL
    const SavedMacl saved_macl;
    GuestFrame frame(kFrameBytes);
    for (uint32_t i = 0; i < kSlotCount; ++i) {
        const TableEntry slot(multiply_32(TableEntry::kBytes, i) + TableEntry::kAddress);
        store<int32_t>(kDirtyShadow + 4 * i, slot.dirty_word());
        for (uint32_t word = 0; word < 4; ++word) {   // bit copies, as fmov.s does
            store<uint32_t>(kVectorShadow + kVectorBytes * i + 4 * word, slot.vector_word(word));
        }
        call_game(kStoreVector, i, kDefaultVector);
        slot.set_flag_0x00(0);
    }
    store<uint32_t>(kRefreshPending, 0);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C028510, gfx_refresh_slots, game::gfx::gfx_refresh_slots)
