// Asset blocks in memory: relocating the pointers of a freshly loaded block, binding it to a texture bank and
// releasing its entries again.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kRelocatedFlag = 0x80;
constexpr uint32_t kTypeMask = 0xFF00;
constexpr uint32_t kTypeTextureSet = 0x0200;
constexpr uint32_t kAlreadyRelocated = 0xFF000001;
constexpr uint32_t kEntryTaggedFlag = 1;     // low bit of an entry pointer: it refers to a chained block
constexpr uint32_t kSubEntryBytes = 16;
constexpr uint32_t kSubEntryOffsetField = 8;
constexpr uint32_t kBadBlockCode = 153;

constexpr uint32_t kRelocateBlock = 0x0C123930;  // relocate_asset_block(block)
constexpr uint32_t kSetActiveBank = 0x0C0250D0;   // (bank)
constexpr uint32_t kChainResetScales = 0x0C123B00;// (block)
constexpr uint32_t kRelocateEntry = 0x0C123A50;   // (pointer, base)
constexpr uint32_t kBindBlock = 0x0C123B22;       // (block, offset)
constexpr uint32_t kFreeChained = 0x0C03B630;     // (entry)
constexpr uint32_t kFreeEntry = 0x0C03C960;       // (a, b, c) three words of the entry
constexpr uint32_t kLoadEntry = 0x0C03C9C0;       // (word at +4 of the entry, sub-entries, offset)
constexpr uint32_t kParseWrapped = 0x0C03B4D0;    // (entry, sub-entries)
constexpr uint32_t kFatalError = 0x0C10D9EC;      // (return address, code)

// Adds `delta` (or subtracts, with a negative one) to the offset field of every sub-entry record.
void shift_sub_entries(const AssetBlock& block, uint32_t sub_entries, uint32_t delta) {
    for (uint32_t i = 0; i < block.sub_entry_count(); ++i) {
        const uint32_t field = sub_entries + i * kSubEntryBytes + kSubEntryOffsetField;
        store<uint32_t>(field, load<uint32_t>(field) + delta);
    }
}

}  // namespace

// Turns the offsets inside a loaded block into addresses by adding the block's own address to each one that is
// still smaller than it, then sets the relocated flag. Returns 0, or 0xFF000001 when the block was already
// relocated.
uint32_t relocate_asset_block(uint32_t block_address) {
    GuestFrame frame(40);  // seven saved registers, the return address and two locals
    const AssetBlock block(block_address);
    if (block.flags() & kRelocatedFlag) return kAlreadyRelocated;

    store<uint32_t>(block.table_address(), block.table() + block_address);
    store<uint32_t>(block.sub_entries_address(), block.sub_entries() + block_address);
    store<uint32_t>(frame[0], block.table());
    for (uint32_t i = 0; i < block.entry_count(); ++i) {
        const uint32_t slot = load<uint32_t>(frame[0]) + 4 * i;
        if (load<uint32_t>(slot) == 0) continue;
        if (load<uint32_t>(slot) < block_address) store<uint32_t>(slot, load<uint32_t>(slot) + block_address);

        if (load<uint32_t>(slot) & kEntryTaggedFlag) {
            // A tagged entry points into a chained block: untag it, mark the target and reset its scales.
            const uint32_t target = load<uint32_t>(slot) & ~kEntryTaggedFlag;
            store<uint32_t>(slot, target);
            store<uint32_t>(target + 4, load<uint32_t>(target + 4) | kEntryTaggedFlag);
            call_game<void>(kChainResetScales, target);
            continue;
        }

        const uint32_t entry = load<uint32_t>(slot);
        if (load<uint32_t>(entry) != 0 && load<uint32_t>(entry) < block_address) {
            const uint32_t relocated = load<uint32_t>(entry) + block_address;
            store<uint32_t>(entry, relocated);
            call_game<void>(kRelocateEntry, relocated, block_address);
        }
        if (load<uint32_t>(entry + 4) != 0 && load<uint32_t>(entry + 4) < block_address) {
            const uint32_t relocated = load<uint32_t>(entry + 4) + block_address;
            store<uint32_t>(entry + 4, relocated);
            if (load<uint32_t>(relocated) != 0 && load<uint32_t>(load<uint32_t>(entry + 4)) < block_address) {
                const uint32_t target = load<uint32_t>(load<uint32_t>(slot) + 4);
                store<uint32_t>(target, load<uint32_t>(load<uint32_t>(entry + 4)) + block_address);
            }
        }
        if (load<uint32_t>(entry + 8) != 0 && load<uint32_t>(entry + 8) < block_address) {
            const uint32_t relocated = load<uint32_t>(entry + 8) + block_address;
            store<uint32_t>(entry + 8, relocated);
            if (load<uint32_t>(relocated) != 0) {
                const uint32_t target = load<uint32_t>(entry + 8);
                store<uint32_t>(target, load<uint32_t>(target) + block_address);
            }
        }
    }
    store<uint32_t>(block.flags_address(), block.flags() | kRelocatedFlag);
    return 0;
}

// Releases the entries of a relocated texture-set block: binds its bank, then frees each table entry (chained
// ones through their own routine). A block of another type ends in the fatal-error report (a tail jump that
// passes this function's own return address). Returns 0.
uint32_t release_asset_entries(uint32_t block_address) {
    const AssetBlock block(block_address);
    if (!(block.flags() & kRelocatedFlag)) return 0;
    if ((block.flags() & kTypeMask) != kTypeTextureSet) {
        return tail_call_game<uint32_t>(kFatalError, g_cpu.pr, kBadBlockCode);
    }
    if ((block.bank() | block.sub_bank()) == 0) return 0;

    GuestFrame frame(28);  // six saved registers and the return address
    const uint32_t table = block.table();
    call_game<void>(kSetActiveBank, block.bank());
    for (uint32_t i = 0; i < block.entry_count(); ++i) {
        const uint32_t slot = table + 4 * i;
        if (load<uint32_t>(load<uint32_t>(slot) + 4) & kEntryTaggedFlag) {
            call_game<void>(kFreeChained, load<uint32_t>(slot));
        } else {
            const uint32_t entry = load<uint32_t>(slot);
            call_game<void>(kFreeEntry, load<uint32_t>(entry), load<uint32_t>(entry + 4), load<uint32_t>(entry + 8));
        }
    }
    return 0;
}

// Relocates the block if needed, then binds a block that has no bank yet to bank `bank` and applies `offset`
// to its entries: each tagged entry has the offset added to its sub-entries around the chained parse, each
// other entry is loaded with it. Finally the block's second bank field becomes `bank` + the sub-entry count.
// Returns the relocation result when that was neither 0 nor "already relocated", or when the block was
// already bound; otherwise 0.
uint32_t bind_asset_block(uint32_t block_address, uint32_t offset, uint32_t bank) {
    GuestFrame frame(40);  // seven saved registers, the return address and two locals
    const AssetBlock block(block_address);
    store<uint16_t>(frame[0], static_cast<uint16_t>(bank));
    const uint32_t status = call_game<uint32_t>(kRelocateBlock, block_address);
    if (status != 0 && status != kAlreadyRelocated) return status;
    if ((block.bank() | block.sub_bank()) != 0) return status;

    const uint32_t entries = block.table();
    store<uint32_t>(frame[4], entries);
    const uint32_t sub_entries = block.sub_entries();
    store<uint16_t>(block.bank_address(), static_cast<uint16_t>(static_cast<int16_t>(load<uint16_t>(frame[0]))));
    call_game<void>(kSetActiveBank, block.bank());
    call_game<uint32_t>(kBindBlock, block_address, offset);
    for (uint32_t i = 0; i < block.entry_count(); ++i) {
        const uint32_t slot = load<uint32_t>(frame[4]) + 4 * i;
        if (load<uint32_t>(load<uint32_t>(slot) + 4) & kEntryTaggedFlag) {
            shift_sub_entries(block, sub_entries, offset);
            call_game<void>(kParseWrapped, load<uint32_t>(slot), sub_entries);
            shift_sub_entries(block, sub_entries, 0u - offset);
        } else {
            const uint32_t entry = load<uint32_t>(slot);
            call_game<void>(kLoadEntry, load<uint32_t>(entry + 4), sub_entries, offset);
            const uint32_t again = load<uint32_t>(slot);
            call_game<void>(kFreeEntry, load<uint32_t>(again), load<uint32_t>(again + 4), load<uint32_t>(again + 8));
        }
    }
    const int16_t first_bank = static_cast<int16_t>(load<uint16_t>(frame[0]));
    const int16_t sub_entry_count = static_cast<int16_t>(block.sub_entry_count());
    store<uint16_t>(block.sub_bank_address(), static_cast<uint16_t>(first_bank + sub_entry_count));
    return 0;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C123930, asset_relocate_block, game::engine::relocate_asset_block)
VS2_GAME_FUNCTION(0x0C123680, asset_release_entries, game::engine::release_asset_entries)
VS2_GAME_FUNCTION(0x0C1237C0, asset_bind_block, game::engine::bind_asset_block)
