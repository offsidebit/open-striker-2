// A pair record binding two entries of the current object's table (for example the two sides of a contest): the
// indices, the cached entry pointers, and four cleared counter blocks.
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {

// Binds `pair` to entries `first` and `second` of the context object's pointer table (+196): stores both indices,
// caches both entry pointers, clears the two words at +40 and the blocks at +1040, +320, +48 and +496.
void object_pair_init(ContextPointer object, uint32_t pair, uint32_t first, uint32_t second) {
    constexpr uint32_t kEntryTable = 196;
    constexpr uint32_t kFillWords = 0x0C10CD8E;   // mem_fill_u32(destination, value, bytes)
    constexpr uint32_t kFrameBytes = 12;          // saved r12, r13 and pr
    const uint32_t table = object.address + kEntryTable;

    const ObjectPair record(pair);
    record.set_first_index(first);
    record.set_first_entry(load<uint32_t>(table + 4 * first));
    record.set_second_index(second);
    record.set_second_entry(load<uint32_t>(table + 4 * second));
    record.set_word_0x2c(0);
    record.set_word_0x28(0);

    constexpr uint32_t kCounterBlockBytes = 88, kWideBlockBytes = 136;
    GuestFrame frame(kFrameBytes);
    call_game(kFillWords, record.block_0x410(), 0u, kCounterBlockBytes);
    call_game(kFillWords, record.block_0x140(), 0u, kCounterBlockBytes);
    call_game(kFillWords, record.block_0x30(), 0u, kWideBlockBytes);
    call_game(kFillWords, record.block_0x1f0(), 0u, kCounterBlockBytes);
}

// Resets `pair` to entries 0 and 1 of the context object's table, then clears its word blocks at +16 (22 bytes)
// and +760 (280 bytes).
void object_pair_reset(ContextPointer object, uint32_t pair) {
    constexpr uint32_t kPairInit = 0x0C07A86A;    // object_pair_init above
    constexpr uint32_t kFillWords = 0x0C10CD8E;   // mem_fill_u32(destination, value, bytes)
    constexpr uint32_t kFirstBlockBytes = 22, kSecondBlockBytes = 280;
    {
        GuestFrame frame(8);   // saved r13 and pr
        call_game(kPairInit, object, pair, 0u, 1u);
        call_game(kFillWords, ObjectPair(pair).block_0x10(), 0u, kFirstBlockBytes);
    }
    tail_call_game(kFillWords, ObjectPair(pair).block_0x2f8(), 0u, kSecondBlockBytes);   // a tail call in the original
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C07A86A, object_pair_init, game::gfx::object_pair_init)
VS2_GAME_FUNCTION(0x0C07A842, object_pair_reset, game::gfx::object_pair_reset)
