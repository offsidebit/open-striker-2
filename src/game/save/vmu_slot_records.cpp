// Two small writers of VMU slot records: the 32-byte header copy of a slot record (128 bytes each at 0C1B2550)
// and the card slot handler that records three values in a card slot record (76 bytes each at 0C34E548).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {

// Copies the 32 bytes at `source` into slot `slot`'s record at +76. Returns what the original leaves in r0: the
// end of the source.
uint32_t save_set_slot_params(uint32_t slot, uint32_t source) {
    constexpr uint32_t kSlotRecords = 0x0C1B2550;
    constexpr uint32_t kHeaderOffset = 76;
    constexpr int32_t kHeaderBytes = 32;
    constexpr uint32_t kLoopHead = 0x0C032C96;
    uint32_t destination = kSlotRecords + (slot << 7) + kHeaderOffset;
    for (int32_t copied = 1;; ++copied) {
        store<uint8_t>(destination++, load<uint8_t>(source++));
        if (copied >= kHeaderBytes) break;
        loop_back_edge(kLoopHead);
    }
    return source;
}

// The card slot handler (registered by system_setup): stores `a` at +16, `b` at +8 and `c` at +12 of card slot
// `slot`'s record. The original keeps MACL (it saves it around its multiplication). Returns 0.
int32_t save_store_vmu_record_76(uint32_t slot, uint32_t a, uint32_t b, uint32_t c) {
    constexpr uint32_t kCardSlots = 0x0C34E548;
    constexpr uint32_t kRecordBytes = 76;
    const uint32_t record = kCardSlots + slot * kRecordBytes;
    store<uint32_t>(record + 8, b);
    store<uint32_t>(record + 12, c);
    store<uint32_t>(record + 16, a);
    return 0;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C032C7C, save_set_slot_params, game::save::save_set_slot_params)
VS2_GAME_FUNCTION(0x0C1223CA, save_store_vmu_record_76, game::save::save_store_vmu_record_76)
