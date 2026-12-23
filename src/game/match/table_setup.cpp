// Two small setup routines of the match code: releasing the slot table block and shuffling the
// 37-byte table of a team record.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match/functions.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kSlotTableBlock = 0x0C1A18E8;   // u32: the block's address, 0 when none is loaded
constexpr uint32_t kSlotTableBase = 0x0C1A18EC;    // u16: first slot of the block, 0xFFFF when none
constexpr uint32_t kBlockSlotCount = 12;           // block: u16 number of slots
constexpr uint16_t kNoBase = 0xFFFF;

constexpr uint32_t kTableOffset = 6142;            // the shuffled bytes, from the record's address
constexpr int32_t kTableSize = 37;
constexpr uint32_t kContextShared = 0x34;          // context: the match state record
constexpr uint32_t kSeedOffset = 44;               // match state: s32 used to seed the shuffle

}  // namespace

// slot_table_release @0C116AA2: when a slot table block is loaded, clears each of its slots
// (kSlotTableBase + i, for the block's slot count), frees the block's asset entry and marks the table
// as empty. The block pointer is re-read on every pass as the original does.
void slot_table_release() {
    GuestFrame frame(20);    // four saved registers and pr
    if (load<uint32_t>(kSlotTableBlock) == 0) return;
    for (int32_t slot = 0;
         slot < static_cast<int32_t>(load<uint16_t>(load<uint32_t>(kSlotTableBlock) + kBlockSlotCount)); ++slot) {
        call::slot_table_clear(static_cast<uint32_t>(load<uint16_t>(kSlotTableBase)) + static_cast<uint32_t>(slot));
    }
    call::asset_free_entry(load<uint32_t>(kSlotTableBlock));
    store<uint32_t>(kSlotTableBlock, 0);
    store<uint16_t>(kSlotTableBase, kNoBase);
}

// match_draw_setup @0C07FAB4: seeds the random generator from the match state and shuffles the 37
// signed bytes at `record + 6142`: every position swaps with a random one (a Fisher-Yates variant
// that picks from the whole table each time).
void match_draw_setup(uint32_t record, ContextPointer context) {
    GuestFrame frame(24);    // six words: r13..r9 and pr
    call::rand_seed(load<uint32_t>(load<uint32_t>(context.address + kContextShared) + kSeedOffset));
    const uint32_t table = record + kTableOffset;
    for (int32_t position = 0; position < kTableSize; ++position) {
        const int32_t pick = game_mod(static_cast<int32_t>(call::rand_next()), kTableSize);
        const int8_t here = load<int8_t>(table + static_cast<uint32_t>(position));
        store<int8_t>(table + static_cast<uint32_t>(position), load<int8_t>(table + static_cast<uint32_t>(pick)));
        store<int8_t>(table + static_cast<uint32_t>(pick), here);
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C116AA2, slot_table_release, game::match::slot_table_release)
VS2_GAME_FUNCTION(0x0C07FAB4, match_shuffle_table_37, game::match::match_draw_setup)
