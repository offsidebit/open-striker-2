// The 64-block usage bitmap of the palette/part texture area: four halfwords at 0C1AC020, bit n of halfword k
// marking block 16 * k + n used. Texture entries (8-byte records in the table *0C20E198) record the first block
// (+0) and the block count (+3) of what they hold.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kBlockBitmap = 0x0C1AC020;   // 4 halfwords, 16 blocks each
constexpr uint32_t kBitmapRows = 4, kRowBlocks = 16;
constexpr uint32_t kEntryTable = 0x0C20E198;    // word: the 8-byte texture entries
constexpr uint32_t kRowCarry = 0x10000;         // a bit shifted past the halfword

// Entry fields: +0 first block (signed halfword), +2 byte, +3 block count, +4 use count (signed halfword), +6
// halfword.
constexpr uint32_t kEntryFirst = 0, kEntryByte = 2, kEntryBlocks = 3, kEntryUses = 4, kEntryLast = 6;
constexpr uint32_t kFullScanMode = 16;

// Blocks of 16 bytes needed for `bytes`, rounded up (arithmetic shift, as the original's shad).
int32_t block_count(uint32_t bytes) { return static_cast<int32_t>(bytes + 15) >> 4; }

}  // namespace

// tex_find_free_block_run: the first block of a free run for `bytes`, or -1.
//
// Mode 16 walks all 64 blocks row by row, counting free blocks in a row: a used block resets the count, the first
// free block of a run records its index, and a count that reaches the need ends that row (the next row goes on
// counting from where it is - the original does not stop there either). Any other mode only looks for a row whose
// first `need` bits are all clear and takes its first block. Leaves the last cmp/ge (count >= need) in T.
int32_t find_free_block_run(uint32_t mode, uint32_t bytes) {
    const int32_t need = block_count(bytes);
    int32_t found = -1, run = 0;
    if (mode == kFullScanMode) {
        for (uint32_t row = 0;;) {
            const uint32_t word = kBlockBitmap + 2 * row;
            uint32_t bit = 1, index = row * kRowBlocks;
            for (uint32_t column = 0;;) {
                if ((static_cast<uint32_t>(load<int16_t>(word)) & bit) != 0) {
                    run = 0;
                } else {
                    if (run++ == 0) found = static_cast<int32_t>(index);
                    if (run >= need) break;
                }
                ++column;
                bit += bit;
                ++index;
                if (static_cast<int32_t>(column) >= static_cast<int32_t>(kRowBlocks)) break;
                loop_back_edge(0x0C025784);
            }
            if (static_cast<int32_t>(++row) >= static_cast<int32_t>(kBitmapRows)) break;
            loop_back_edge(0x0C025774);
        }
    } else {
        const uint32_t mask = op_shad(1, static_cast<uint32_t>(need)) - 1;
        const uint32_t end = kBlockBitmap + 2 * kBitmapRows;
        uint32_t index = 0;
        for (uint32_t word = kBlockBitmap; word < end;) {
            if ((static_cast<uint32_t>(load<int16_t>(word)) & mask) == 0) {
                found = static_cast<int32_t>(index);
                run = need;
                break;
            }
            word += 2;
            index += 16;
            if (word >= end) break;
            loop_back_edge(0x0C0257D6);
        }
    }
    g_cpu.t = run >= need;
    if (run < need) found = -1;
    return found;
}

// tex_mark_block_run_used: sets the bits of the blocks a texture of `bytes` takes from block `first` on.
void mark_block_run_used(uint32_t first, uint32_t bytes) {
    GuestFrame frame(12);   // r14, and two locals: the size and the first block's row
    store<uint32_t>(frame[0], bytes);
    const uint32_t row = op_shad(first, static_cast<uint32_t>(-4));
    store<uint32_t>(frame[4], row);
    uint32_t bit = op_shad(1, first & 15);
    int32_t count = block_count(load<uint32_t>(frame[0]));
    uint32_t word = kBlockBitmap + 2 * row;
    for (;;) {
        const bool more = count > 0;
        --count;
        if (!more) break;
        loop_back_edge(0x0C025860);
        store<uint16_t>(word, static_cast<uint16_t>(static_cast<uint32_t>(load<int16_t>(word)) | bit));
        bit += bit;
        if (static_cast<int32_t>(bit) >= static_cast<int32_t>(kRowCarry)) {
            bit = 1;
            word += 2;
        }
    }
    g_cpu.t = 0;   // the last cmp/pl failed
}

// tex_free_entry_blocks: releases texture entry `index`: a use count above 1 only drops by one; otherwise the
// entry is cleared (first block, +2 and +6 to -1, use count 0) and the bits of its blocks in the bitmap are freed.
// Leaves the last comparison in T (1 after a decrement, 0 after the clearing loop).
void free_entry_blocks(uint32_t index) {
    GuestFrame frame(8);   // r14, and the first block's row at frame[0]
    const uint32_t entry = load<uint32_t>(kEntryTable) + 8 * index;
    if (load<int16_t>(entry + kEntryUses) > 1) {
        store<uint16_t>(entry + kEntryUses, static_cast<uint16_t>(load<int16_t>(entry + kEntryUses) - 1));
        g_cpu.t = 1;
        return;
    }
    int32_t count = load<uint8_t>(entry + kEntryBlocks);
    const uint32_t first = static_cast<uint32_t>(load<int16_t>(entry + kEntryFirst));
    store<uint16_t>(entry + kEntryLast, 0xFFFF);
    store<uint16_t>(entry + kEntryFirst, 0xFFFF);
    store<uint8_t>(entry + kEntryByte, 0xFF);
    store<uint16_t>(entry + kEntryUses, 0);
    uint32_t bit = op_shad(1, first & 15);
    const uint32_t row = op_shad(first, static_cast<uint32_t>(-4));
    store<uint32_t>(frame[0], row);
    uint32_t word = kBlockBitmap + 2 * row;
    for (;;) {
        const bool more = count > 0;
        --count;
        if (!more) break;
        loop_back_edge(0x0C0256D0);
        const uint32_t bits = static_cast<uint32_t>(load<int16_t>(word)) & ~bit;
        bit += bit;
        store<uint16_t>(word, static_cast<uint16_t>(bits));
        if (bit == kRowCarry) {
            word += 2;
            bit = 1;
        }
    }
    g_cpu.t = 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C025750, tex_find_free_block_run, game::gfx::find_free_block_run)
VS2_GAME_FUNCTION(0x0C025810, tex_mark_block_run_used, game::gfx::mark_block_run_used)
VS2_GAME_FUNCTION(0x0C025680, tex_free_entry_blocks, game::gfx::free_entry_blocks)
