// Small engine services: callback list tables, memory pools, random numbers,
// timer reads and byte helpers.
#include <cstdint>

#include "abi.h"
#include "engine/engine.h"
#include "engine/functions.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::engine {
namespace {

// --- callback list table (0x0C1AA948) ---
constexpr uint32_t kCallbackHeads = 0x0C1AA948;     // 13 list heads, one word each
constexpr int kCallbackHeadCount = 13;
constexpr uint32_t kCallbackFreeList = 0x0C1AA97C;  // word: first free node
constexpr uint32_t kCallbackNodes = 0x0C1AA980;     // pool of 16-byte nodes
constexpr int kCallbackNodeCount = 0xCF;
constexpr uint32_t kCallbackNodeSize = 16;

// --- memory pools ---
constexpr uint32_t kPoolControl = 0x0C20E180;  // control block
constexpr uint32_t kPoolABase = 0x0C1BEB88;    // word: base of the first pool
constexpr uint32_t kPoolBBase = 0x0C1BEC48;    // word: base of the second pool
constexpr uint32_t kPoolAlignMask = 31;        // pool sizes are rounded up to 32 bytes

// --- misc ---
constexpr uint32_t kCopySourcePointer = 0x0C20F398;  // word holding the source address
constexpr uint32_t kCopyDestination = 0x0C1AC11C;
constexpr int kCopyWordCount = 5;
constexpr uint32_t kTimerCounter0 = 0xFFD8000C;  // TMU TCNT0
constexpr uint32_t kRandomState = 0x0C18A77C;
constexpr uint32_t kRandomMultiplier = 0x41C64E6D;
constexpr uint32_t kRandomIncrement = 12345;
constexpr uint32_t kRandomMask = 0x7FFF;
constexpr uint32_t kFunctionTable = 0x0C12A518;
constexpr uint32_t kWordTable = 0x0C1B19D8;  // 32 words
constexpr uint32_t kWordTableEntries = 32;

// Block-count tables.
constexpr uint32_t kBlockTableA = 0x0C18A588;
constexpr uint32_t kBlockTableB = 0x0C18A598;
constexpr int32_t kBlockPadding = 0x80;
constexpr uint32_t kBlockBytesMask = 0x1FF;  // 512-byte blocks
constexpr int kBlockShift = 9;
constexpr int32_t kBlockError = -256;
constexpr uint32_t kBlockTableLimit = 3;

}  // namespace

// Empties the 13 list heads and links the 207 nodes into a free list. The
// word after the last node gets a zero at +4 (one node past the pool), as the
// original does.
void callback_table_init() {
    for (int i = 0; i < kCallbackHeadCount; ++i) bus::store<uint32_t>(kCallbackHeads + 4 * i, 0);
    bus::store<uint32_t>(kCallbackFreeList, kCallbackNodes);
    uint32_t node = kCallbackNodes;
    for (int i = 0; i < kCallbackNodeCount; ++i) {
        CallbackNode(node).set_next(node + kCallbackNodeSize);
        node += kCallbackNodeSize;
    }
    CallbackNode(node).set_next(0);
}

// Finds the row of the interrupt event table (13 rows of 8 bytes: event id halfword, list index byte at +2,
// interrupt mask word at +4) whose id equals `event`; 0 when none does.
uint32_t irq_find_slot(int16_t event) {
    constexpr uint32_t kEventTable = 0x0C18A510;
    constexpr uint32_t kEventRows = 13, kEventRowSize = 8;
    uint32_t row = kEventTable;
    for (uint32_t i = 0; i < kEventRows; ++i, row += kEventRowSize) {
        if (bus::load<int16_t>(row) == event) return row;
    }
    return 0;
}

// Runs irq_vsync_init, then records where the second half of the exception vector area starts (VBR + 0x800,
// read after the init) at 0C1AB690.
void irq_store_vbr_table_base() {
    constexpr uint32_t kVectorTableBase = 0x0C1AB690;
    constexpr uint32_t kVectorTableOffset = 0x800;
    call::irq_vsync_init();
    bus::store<uint32_t>(kVectorTableBase, g_cpu.vbr + kVectorTableOffset);
}

// Takes a node from the free list and adds `function(argument)` to callback list `list` with `priority` (0 becomes
// 1, anything from 0x10000 on 65535). The node goes after the first node whose priority is at least as high, or at
// the end; into an empty list as its head (a non-empty list never gets a new head). Returns the node's handle
// word (list << 16 | priority), or 0 when no node is free.
uint32_t callback_add(uint32_t list, uint32_t function, uint32_t priority, uint32_t argument) {
    constexpr uint32_t kFunction = 0, kNext = 4, kArgument = 8, kHandle = 12;
    constexpr uint32_t kPriorityLimit = 0x10000, kMaxPriority = 0xFFFF;
    const uint32_t node = bus::load<uint32_t>(kCallbackFreeList);
    if (node == 0) return 0;
    bus::store<uint32_t>(kCallbackFreeList, bus::load<uint32_t>(node + kNext));
    if (priority == 0) priority = 1;
    bus::store<uint32_t>(node + kFunction, function);
    if (priority >= kPriorityLimit) priority = kMaxPriority;
    bus::store<uint32_t>(node + kNext, 0);
    bus::store<uint32_t>(node + kArgument, argument);
    bus::store<uint32_t>(node + kHandle, list << 16 | priority);

    const uint32_t head = kCallbackHeads + 4 * list;
    uint32_t after = bus::load<uint32_t>(head);
    if (after == 0) {
        bus::store<uint32_t>(head, node);
    } else {
        while ((bus::load<uint32_t>(after + kHandle) & 0xFFFF) < priority && bus::load<uint32_t>(after + kNext) != 0) {
            after = bus::load<uint32_t>(after + kNext);
        }
        bus::store<uint32_t>(node + kNext, bus::load<uint32_t>(after + kNext));
        bus::store<uint32_t>(after + kNext, node);
    }
    return bus::load<uint32_t>(node + kHandle);
}

// Data-cache purge of `count` 32-byte blocks. The recompiled port keeps no
// cache, so there is nothing to do.
void cache_purge(uint32_t, uint32_t) {}

// Number of 512-byte blocks for the sum of two table entries and `extra`,
// plus a fixed padding; returns -256 when either index is outside 1..3.
int block_count(uint32_t a, uint32_t b, uint32_t extra) {
    if (a == 0 || a > kBlockTableLimit || b > kBlockTableLimit) return kBlockError;
    const uint32_t total = bus::load<uint32_t>(kBlockTableA + 4 * a) + bus::load<uint32_t>(kBlockTableB + 4 * b) + extra +
                           static_cast<uint32_t>(kBlockPadding);
    const uint32_t remainder = (total & kBlockBytesMask) != 0 ? 1 : 0;
    return static_cast<int>(remainder + (total >> kBlockShift));
}

// Sets up two pools whose sizes are rounded up to 32 bytes: both pools'
// current/limit pointers start at the end of their base.
void mem_pool_init(uint32_t size_a, uint32_t size_b) {
    const uint32_t a = (size_a + kPoolAlignMask) & ~kPoolAlignMask;
    const uint32_t b = (size_b + kPoolAlignMask) & ~kPoolAlignMask;
    const PoolControl pools(kPoolControl);
    pools.set_a_size(a);
    pools.set_allocation_count(0);
    bus::store<uint32_t>(kPoolABase, a);
    pools.set_a_cursor(a);
    pools.set_a_limit(a);
    pools.set_b_size(b);
    bus::store<uint32_t>(kPoolBBase, b);
    pools.set_b_cursor(b);
    pools.set_b_limit(b);
}

// Moves the pool cursors back to the pool bases.
void mem_pool_reset() {
    const PoolControl pools(kPoolControl);
    pools.set_allocation_count(0);
    const uint32_t a = bus::load<uint32_t>(kPoolABase);
    pools.set_a_cursor(a);
    pools.set_a_limit(a);
    const uint32_t b = bus::load<uint32_t>(kPoolBBase);
    pools.set_b_cursor(b);
    pools.set_b_limit(b);
}

// Copies five words from the block the pointer at 0x0C20F398 designates into 0x0C1AC11C.
void copy_five_words() {
    uint32_t source = bus::load<uint32_t>(kCopySourcePointer);
    uint32_t destination = kCopyDestination;
    for (int i = 0; i < kCopyWordCount; ++i) {
        const uint32_t word = bus::load<uint32_t>(source);
        source += 4;
        bus::store<uint32_t>(destination, word);
        destination += 4;
    }
}

uint32_t read_timer_counter() { return bus::load<uint32_t>(kTimerCounter0); }

// Linear congruential generator; returns bits 16..30 of the new state.
uint32_t random_next() {
    const uint32_t state = bus::load<uint32_t>(kRandomState) * kRandomMultiplier + kRandomIncrement;
    bus::store<uint32_t>(kRandomState, state);
    return (state >> 16) & kRandomMask;
}

void random_seed(uint32_t seed) { bus::store<uint32_t>(kRandomState, seed); }

uint32_t function_table_address() { return kFunctionTable; }

// Stores a word into entry `index` of a 32-entry table; ignores larger indices.
void store_word_by_index(uint32_t index, uint32_t value) {
    if (index > kWordTableEntries - 1) return;
    bus::store<uint32_t>(kWordTable + 4 * index, value);
}

// Lower-case ASCII letters to upper case (the argument is judged as a signed byte,
// but the full register is returned).
uint32_t to_upper_char(uint32_t ch) {
    const int32_t c = static_cast<int8_t>(ch);
    if (c >= 'a' && c <= 'z') ch -= 32;
    return ch;
}

// Forward byte copy; does nothing for counts <= 0.
void copy_bytes(uint32_t source, uint32_t destination, int32_t count) {
    for (; count > 0; --count) {
        const uint8_t byte = bus::load<uint8_t>(source++);
        bus::store<uint8_t>(destination++, byte);
    }
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C021FD0, util_cb_table_init, game::engine::callback_table_init)
VS2_GAME_FUNCTION(0x0C02201A, irq_find_slot, game::engine::irq_find_slot)
VS2_GAME_FUNCTION(0x0C02203A, util_cb_add, game::engine::callback_add)
VS2_GAME_FUNCTION(0x0C0223C8, irq_store_vbr_table_base, game::engine::irq_store_vbr_table_base)
VS2_GAME_FUNCTION(0x0C022670, mem_cache_purge, game::engine::cache_purge)
VS2_GAME_FUNCTION(0x0C0235B8, util_block_count, game::engine::block_count)
VS2_GAME_FUNCTION(0x0C024E80, mem_pool_init, game::engine::mem_pool_init)
VS2_GAME_FUNCTION(0x0C024EC0, mem_pool_reset, game::engine::mem_pool_reset)
VS2_GAME_FUNCTION(0x0C026090, mem_copy5_words, game::engine::copy_five_words)
VS2_GAME_FUNCTION(0x0C026A00, timer_read_tcnt0, game::engine::read_timer_counter)
VS2_GAME_FUNCTION(0x0C027580, rand_next, game::engine::random_next)
VS2_GAME_FUNCTION(0x0C0275C0, rand_seed, game::engine::random_seed)
VS2_GAME_FUNCTION(0x0C03034C, util_get_ptr_table, game::engine::function_table_address)
VS2_GAME_FUNCTION(0x0C03036C, str_toupper_char, game::engine::to_upper_char)
VS2_GAME_FUNCTION(0x0C030380, mem_copy_bytes, game::engine::copy_bytes)
VS2_GAME_FUNCTION(0x0C031786, util_store_word_idx, game::engine::store_word_by_index)
VS2_GAME_FUNCTION(0x0C031D1C, tmr_read_counter0, game::engine::read_timer_counter)
