// The texture memory allocator: two banks of blocks, each with a list of allocated blocks and a list of free
// ones, and the per-slot texture registers.
//
// A bank (20-byte records at 0C18AE1C, index 0 or 1) holds the head/tail of its allocated list (+0/+4), the
// head/tail of its free list (+8/+12) and its free byte count (+16). Blocks are 24-byte records taken from a pool
// (tex_claim_free_slot); free blocks next to each other are merged when one is freed.
#include "abi.h"
#include "guest.h"
#include "texture_uploads.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kBanks = 0x0C18AE1C, kBankBytes = 20;
constexpr uint32_t kListRemove = 0x0C0565F2;      // util_list_remove_node(head, tail, node)
constexpr uint32_t kListInsertFront = 0x0C0565B2; // util_list_insert_front(head, tail, node)
constexpr uint32_t kFindBankBlock = 0x0C0563E0;   // tex_find_bank_block(address, &bank) -> block or 0
constexpr uint32_t kBankFreeBlock = 0x0C05641C;   // tex_bank_free_block(bank, block) below

class Bank : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t used_head() const { return at(0); }    // allocated list: head pointer (+0) and tail pointer (+4)
    uint32_t used_tail() const { return at(4); }
    uint32_t free_head() const { return at(8); }    // free list: head pointer (+8) and tail pointer (+12)
    uint32_t free_tail() const { return at(12); }
    uint32_t first_free() const { return load<uint32_t>(at(8)); }
    int32_t free_bytes() const { return load<int32_t>(at(16)); }
    void set_free_bytes(int32_t v) const { store<int32_t>(at(16), v); }
};

Bank bank_at(uint32_t index) { return Bank(kBanks + static_cast<uint32_t>(static_cast<int16_t>(index)) * kBankBytes); }

class Block : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint16_t flags() const { return load<uint16_t>(at(0)); }   // kBlock* below
    void set_flags(uint16_t v) const { store<uint16_t>(at(0), v); }
    uint32_t previous() const { return load<uint32_t>(at(4)); }
    uint32_t next() const { return load<uint32_t>(at(8)); }    // list links: previous at +4, next at +8
    uint32_t start() const { return load<uint32_t>(at(12)); }   // texture memory address of the block
    void set_start(uint32_t v) const { store<uint32_t>(at(12), v); }
    int32_t size() const { return load<int32_t>(at(16)); }
    void set_size(int32_t v) const { store<int32_t>(at(16), v); }
    uint32_t owner() const { return load<uint32_t>(at(20)); }
    void set_owner(uint32_t v) const { store<uint32_t>(at(20), v); }   // the texture descriptor using it
};

constexpr uint16_t kBlockUsedRecord = 0x01;   // the pool record is in use
constexpr uint16_t kBlockPaired = 0x02;  // the texture also has a block at the mirrored address of the other bank
constexpr uint16_t kBlockAllocated = 0x04;
constexpr uint16_t kBlockBank0 = 0x20, kBlockBank1 = 0x40;
constexpr uint32_t kOwnerBlockAddress = 28;  // texture descriptor field receiving the block's address

// The first free block of `bank` that ends where `block` starts or starts where it ends, or 0.
uint32_t adjacent_free_block(Bank bank, Block block) {
    for (uint32_t node = bank.first_free(); node != 0; node = Block(node).next()) {
        const Block candidate(node);
        if (static_cast<uint32_t>(block.size()) + block.start() == candidate.start()) return node;
        if (static_cast<uint32_t>(candidate.size()) + candidate.start() == block.start()) return node;
    }
    return 0;
}

// Hands `block` to `owner`: records the block's start in the descriptor and the owner in the block.
void give_block(Block block, uint32_t owner) {
    store<uint32_t>(owner + kOwnerBlockAddress, block.start());
    block.set_owner(owner);
}

// Marks `block` allocated in bank `bank_index`.
void mark_allocated(Block block, uint32_t bank_index) {
    block.set_flags(block.flags() | (static_cast<int16_t>(bank_index) == 0 ? kBlockBank0 : kBlockBank1));
    block.set_flags(block.flags() | kBlockAllocated);
}

}  // namespace

// Resets the texture registers of slot `index` (60-byte records at *0C1BE578): a slot with a handle gets the
// defaults of the template slot 0C1ABFE4, one without is recomputed from its size and format
// (tex_slot_compute_regs). MACL is saved and restored around the slot address multiplication.
void tex_slot_clear(int32_t index) {
    constexpr uint32_t kSlotTable = 0x0C1BE578, kSlotBytes = 60, kSlotHandle = 40;
    constexpr uint32_t kTemplateSlot = 0x0C1ABFE4, kRegisterA = 48, kRegisterB = 52;
    constexpr uint32_t kComputeRegisters = 0x0C025470;  // tex_slot_compute_regs(slot)
    const uint32_t slot = static_cast<uint32_t>(index) * kSlotBytes + load<uint32_t>(kSlotTable);
    if (load<uint32_t>(slot + kSlotHandle) == 0) {
        tail_call_game(kComputeRegisters, slot);
        return;
    }
    store<uint32_t>(slot + kRegisterA, load<uint32_t>(kTemplateSlot + kRegisterA));
    store<uint32_t>(slot + kRegisterB, load<uint32_t>(kTemplateSlot + kRegisterB));
}

// Allocates `size` bytes (rounded up to 32) for the texture descriptor `owner` from the free list of bank
// `bank_index`: the first free block large enough is taken whole when it fits exactly, otherwise split (a new
// block record takes its first `size` bytes). Returns 0, or 3 when no block is large enough or no block record is
// left.
int32_t tex_bank_alloc_block(uint32_t bank_index, int32_t size, uint32_t owner) {
    constexpr uint32_t kClaimRecord = 0x0C056560;  // tex_claim_free_slot() -> block record or 0
    constexpr int32_t kAlignment = 32;
    constexpr int32_t kNoMemory = 3;
    constexpr uint32_t kFrameBytes = 36;  // seven saved registers, pr and one local
    GuestFrame frame(kFrameBytes);
    // The remainder as C computes it (negative for a negative size).
    const int32_t remainder = size >= 0 ? (size & (kAlignment - 1)) : -((-size) & (kAlignment - 1));
    if (remainder != 0) size += kAlignment - remainder;
    const Bank bank = bank_at(bank_index);

    uint32_t found = 0;
    for (uint32_t node = bank.first_free(); node != 0; node = Block(node).next()) {
        if (Block(node).size() >= size) {
            found = node;
            break;
        }
    }
    if (found == 0) return kNoMemory;
    const Block free_block(found);

    if (free_block.size() == size) {
        call_game(kListRemove, bank.free_head(), bank.free_tail(), found);
        call_game(kListInsertFront, bank.used_head(), bank.used_tail(), found);
        give_block(free_block, owner);
        free_block.set_flags(kBlockUsedRecord);
        mark_allocated(free_block, bank_index);
        bank.set_free_bytes(bank.free_bytes() - free_block.size());
        return 0;
    }

    const uint32_t record = call_game<uint32_t>(kClaimRecord);
    if (record == 0) return kNoMemory;
    const Block block(record);
    block.set_start(free_block.start());
    block.set_size(size);
    free_block.set_size(free_block.size() - size);
    free_block.set_start(free_block.start() + static_cast<uint32_t>(size));
    store<uint32_t>(frame[0], bank.address());
    call_game(kListInsertFront, bank.used_head(), bank.used_tail(), record);
    give_block(block, owner);
    mark_allocated(block, bank_index);
    bank.set_free_bytes(bank.free_bytes() - block.size());
    return 0;
}

// Like tex_bank_alloc_block, for the two other descriptor kinds `kind` (sign-extended halfword): 8 records the
// block's start at the descriptor's +28, 0x2000 at its first word, and the block gets that kind as a flag (no
// bank flag). Returns 0, or 3 when no block is large enough, no block record is left or `kind` is neither - in
// that last case only after the block has been taken (as in the original).
int32_t tex_bank_alloc_kind_block(uint32_t bank_index, int32_t size, uint32_t owner, uint32_t kind) {
    constexpr uint32_t kClaimRecord = 0x0C056560;  // tex_claim_free_slot() -> block record or 0
    constexpr int32_t kAlignment = 32;
    constexpr int32_t kNoMemory = 3;
    constexpr int16_t kKindAt28 = 8, kKindAtStart = 0x2000;  // also the block flags they set
    constexpr uint32_t kFrameBytes = 36;  // seven saved registers, pr and one local
    GuestFrame frame(kFrameBytes);
    const int32_t remainder = size >= 0 ? (size & (kAlignment - 1)) : -((-size) & (kAlignment - 1));
    if (remainder != 0) size += kAlignment - remainder;
    const Bank bank = bank_at(bank_index);

    uint32_t found = 0;
    for (uint32_t node = bank.first_free(); node != 0; node = Block(node).next()) {
        if (Block(node).size() >= size) {
            found = node;
            break;
        }
    }
    if (found == 0) return kNoMemory;
    const Block free_block(found);
    const int16_t descriptor_kind = static_cast<int16_t>(kind);

    // Hands `block` to the owner as `descriptor_kind` says; false for an unknown kind.
    const auto give_by_kind = [&](Block block) {
        if (descriptor_kind == kKindAt28) {
            give_block(block, owner);
            block.set_flags(block.flags() | kKindAt28);
        } else if (descriptor_kind == kKindAtStart) {
            store<uint32_t>(owner, block.start());
            block.set_owner(owner);
            block.set_flags(block.flags() | kKindAtStart);
        } else {
            return false;
        }
        return true;
    };

    if (free_block.size() == size) {
        call_game(kListRemove, bank.free_head(), bank.free_tail(), found);
        call_game(kListInsertFront, bank.used_head(), bank.used_tail(), found);
        free_block.set_flags(kBlockUsedRecord);
        if (!give_by_kind(free_block)) return kNoMemory;
        free_block.set_flags(free_block.flags() | kBlockAllocated);
        bank.set_free_bytes(bank.free_bytes() - free_block.size());
        return 0;
    }

    const uint32_t record = call_game<uint32_t>(kClaimRecord);
    if (record == 0) return kNoMemory;
    const Block block(record);
    block.set_start(free_block.start());
    block.set_size(size);
    free_block.set_size(free_block.size() - size);
    free_block.set_start(free_block.start() + static_cast<uint32_t>(size));
    store<uint32_t>(frame[0], bank.address());
    call_game(kListInsertFront, load<uint32_t>(frame[0]), bank.used_tail(), record);
    if (!give_by_kind(block)) return kNoMemory;
    block.set_flags(block.flags() | kBlockAllocated);
    bank.set_free_bytes(bank.free_bytes() - block.size());
    return 0;
}

// Returns `block` of bank `bank_index` to the bank's free list: unlinks it from the allocated list, adds its size
// to the free byte count, then merges it with every adjacent free block (the merged-away record is released).
// Returns 0.
int32_t tex_bank_free_block(uint32_t bank_index, uint32_t block_address) {
    constexpr uint32_t kReleaseRecord = 0x0C05658C;  // tex_release_slot(record)
    constexpr uint32_t kFrameBytes = 32;  // six saved registers, pr and one local
    GuestFrame frame(kFrameBytes);
    Block block(block_address);
    block.set_flags(block.flags() & static_cast<uint16_t>(~kBlockAllocated));
    const Bank bank = bank_at(bank_index);
    call_game(kListRemove, bank.used_head(), bank.used_tail(), block_address);
    bank.set_free_bytes(bank.free_bytes() + block.size());

    uint32_t neighbour = adjacent_free_block(bank, block);
    while (neighbour != 0) {
        const Block merged(neighbour);
        if (merged.start() == block.start() + static_cast<uint32_t>(block.size())) {
            merged.set_start(block.start());  // the freed block lies just before its neighbour
            merged.set_size(merged.size() + block.size());
        } else {
            merged.set_size(merged.size() + block.size());
        }
        call_game(kReleaseRecord, block.address());
        call_game(kListRemove, bank.free_head(), bank.free_tail(), neighbour);
        block = merged;
        neighbour = adjacent_free_block(bank, block);
    }
    store<uint32_t>(frame[0], bank.address());
    call_game(kListInsertFront, bank.free_head(), bank.free_tail(), block.address());
    return 0;
}

// Frees the texture block at `address`. A paired block is freed together with its twin at the mirrored address
// of the other bank - unless the twin is still allocated, in which case only the allocated mark is cleared.
// Returns 7 when no block is at `address`, else the result of the last free (0).
int32_t tex_free_block(uint32_t address) {
    constexpr uint32_t kBankDistance = 0x0C18AE10;  // distance between the mirrored addresses of the two banks
    constexpr int32_t kNotFound = 7;
    constexpr uint32_t kFrameBytes = 20;  // two saved registers, pr and two bank-index locals
    GuestFrame frame(kFrameBytes);
    const uint32_t bank = frame[0], twin_bank = frame[4];  // written by tex_find_bank_block (16-bit)
    const uint32_t found = call_game<uint32_t>(kFindBankBlock, address, bank);
    if (found == 0) return kNotFound;
    const Block block(found);
    if ((block.flags() & kBlockPaired) == 0) {
        return call_game<int32_t>(kBankFreeBlock, static_cast<int32_t>(load<int16_t>(bank)), found);
    }
    const uint32_t distance = load<uint32_t>(kBankDistance);
    const uint32_t twin_address = load<int16_t>(bank) == 0 ? distance + address : address - distance;
    const uint32_t twin = call_game<uint32_t>(kFindBankBlock, twin_address, twin_bank);
    if (twin == 0) {
        call_game(kBankFreeBlock, static_cast<int32_t>(load<int16_t>(bank)), found);
        return 0;
    }
    if (Block(twin).flags() & kBlockAllocated) {
        block.set_flags(block.flags() & static_cast<uint16_t>(~kBlockAllocated));
        return 0;
    }
    call_game(kBankFreeBlock, static_cast<int32_t>(load<int16_t>(bank)), found);
    return call_game<int32_t>(kBankFreeBlock, static_cast<int32_t>(load<int16_t>(twin_bank)), twin);
}

// Sorts the block list `head`/`tail` (pointers to its head and tail words) by block start, lowest first: a
// selection sort that moves the highest block of the still unsorted front part after its last node, pass by pass.
// The pass counter lives in the frame, as in the original.
void tex_block_list_sort(uint32_t head, uint32_t tail) {
    constexpr uint32_t kListInsertAfter = 0x0C0565D6;  // util_list_insert_after(tail, node, after)
    constexpr uint32_t kFrameBytes = 36;  // seven saved registers, pr and the pass counter
    GuestFrame frame(kFrameBytes);
    const uint32_t pass = frame[0];
    if (load<uint32_t>(head) == 0) return;
    uint32_t highest = load<uint32_t>(head);
    int32_t count = 0;
    for (uint32_t node = load<uint32_t>(head); node != 0; node = Block(node).next(), ++count) {
        if (static_cast<int32_t>(Block(node).start()) > static_cast<int32_t>(Block(highest).start())) highest = node;
    }
    if (count <= 1) return;
    if (load<uint32_t>(tail) != highest) {
        call_game(kListRemove, head, tail, highest);
        call_game(kListInsertAfter, tail, highest, load<uint32_t>(tail));
    }
    const int32_t passes = count - 2;
    int32_t unsorted = passes;
    store<int32_t>(pass, 0);
    if (passes <= 0) return;
    do {
        uint32_t node = load<uint32_t>(head), highest_here = node;
        for (int32_t step = 0; unsorted > 0 && step < unsorted;) {
            node = Block(node).next();
            if (static_cast<int32_t>(Block(node).start()) > static_cast<int32_t>(Block(highest_here).start())) {
                highest_here = node;
            }
            ++step;
        }
        if (highest_here != node) {
            call_game(kListRemove, head, tail, highest_here);
            call_game(kListInsertAfter, tail, highest_here, node);
        }
        --unsorted;
        store<int32_t>(pass, load<int32_t>(pass) + 1);
    } while (load<int32_t>(pass) < passes);
}

// Empties both banks: releases every block record of their free and allocated lists, clears the whole block
// record pool (0C20F658, 0x18000 bytes) and the bank headers, then releases every record of the list at 0C18AE44
// (0C056EE0) and clears that list. Returns 0.
int32_t tex_banks_reset() {
    constexpr uint32_t kReleaseRecord = 0x0C05658C;  // tex_release_slot(record)
    constexpr uint32_t kBlockPool = 0x0C20F658, kBlockPoolBytes = 0x00018000, kBlockRecordBytes = 24;
    constexpr uint32_t kOtherList = 0x0C18AE44, kOtherNext = 4;
    constexpr uint32_t kReleaseOther = 0x0C056EE0;  // releases one record of that list
    constexpr uint32_t kBankWords = 5;
    {
        GuestFrame frame(12);  // two saved registers and pr
        const auto release_list = [](uint32_t head) {
            for (uint32_t block = load<uint32_t>(head); block != 0;) {
                const uint32_t next = Block(block).next();
                call_game(kReleaseRecord, block);
                block = next;
            }
        };
        release_list(bank_at(0).free_head());
        release_list(bank_at(0).used_head());
        release_list(bank_at(1).free_head());
        release_list(bank_at(1).used_head());
        for (uint32_t record = kBlockPool; record < kBlockPool + kBlockPoolBytes; record += kBlockRecordBytes) {
            store<uint16_t>(record, 0);
        }
        for (uint32_t bank = 0; bank < 2; ++bank) {
            for (uint32_t word = 0; word < kBankWords; ++word) {
                store<uint32_t>(kBanks + bank * kBankBytes + 4 * word, 0);
            }
        }
        for (uint32_t record = load<uint32_t>(kOtherList); record != 0;) {
            const uint32_t next = load<uint32_t>(record + kOtherNext);
            call_game(kReleaseOther, record);
            record = next;
        }
    }
    store<uint32_t>(kOtherList, 0);
    return 0;
}

// Moves `size` bytes of texture memory from `source` down to `destination` in chunks of at most 2 KB through a
// buffer on the stack: each chunk is read with kmiCopyFromFrameBuffer, the buffer's 64 cache lines are written
// back, and the chunk is DMA-copied to the destination. The buffer address is kept in the frame's first word and
// re-read from there, as in the original.
void tex_move_through_buffer(uint32_t destination, uint32_t source, uint32_t size) {
    constexpr uint32_t kCopyFromFrameBuffer = 0x0C058C42;  // kmiCopyFromFrameBuffer(buffer, source, bytes)
    constexpr uint32_t kWritebackLine = 0x0C058A4E;  // cache_writeback_line(address)
    constexpr uint32_t kDmaCopyBlock = 0x0C058B60;  // ta_dma_copy_block(destination, buffer, bytes)
    constexpr uint32_t kChunkBytes = 2048, kCacheLines = 64, kCacheLineBytes = 32;
    constexpr uint32_t kFrameBytes = 2084;  // seven saved registers, pr, the buffer pointer and the buffer
    GuestFrame frame(kFrameBytes);
    const uint32_t buffer_pointer = frame[0], buffer = frame[4];
    const uint32_t original_destination = destination, original_source = source, original_size = size;
    const auto write_back_buffer = [&] {
        uint32_t line = load<uint32_t>(buffer_pointer);
        for (uint32_t i = kCacheLines; i != 0; --i, line += kCacheLineBytes) call_game(kWritebackLine, line);
    };
    if (size > kChunkBytes) {
        store<uint32_t>(buffer_pointer, buffer);
        do {
            call_game(kCopyFromFrameBuffer, load<uint32_t>(buffer_pointer), source, kChunkBytes);
            write_back_buffer();
            call_game(kDmaCopyBlock, destination, load<uint32_t>(buffer_pointer), kChunkBytes);
            size -= kChunkBytes;
            source += kChunkBytes;
            destination += kChunkBytes;
        } while (size > kChunkBytes);
    }
    store<uint32_t>(buffer_pointer, buffer);
    call_game(kCopyFromFrameBuffer, buffer, source, size);
    write_back_buffer();
    call_game(kDmaCopyBlock, destination, load<uint32_t>(buffer_pointer), size);
    // The renderer's textures decoded at load move with their texels (render/texture_uploads.h).
    render::texture_memory_moved(original_destination, original_source, original_size);
}

// Compacts a bank's texture memory. `free_head`/`free_tail` and `used_head` point to the bank's list words (the
// fourth argument, the allocated list's tail, is not used). Walking both lists in address order, every movable
// allocated block that starts right where a free block ends is moved down to the free block's start
// (tex_move_through_buffer), the free block taking its place after it; the texture descriptors that point into
// the block are updated: one address (+28) for blocks with kSingleOwnerFlags, the table descriptor's base (+8)
// and the +28 address of each of its 16 entries (+12..+72) for kTableOwnerFlags. A free block whose start is not
// 32-byte aligned first gives its unaligned head to a new free record; a free block that then touches the next
// free one absorbs it. Returns 0, or 3 when no block record was available for the split.
int32_t tex_bank_compact(uint32_t free_head, uint32_t free_tail, uint32_t used_head, uint32_t /*used_tail*/) {
    constexpr uint32_t kClaimRecord = 0x0C056560;  // tex_claim_free_slot() -> record or 0
    constexpr uint32_t kReleaseRecord = 0x0C05658C;  // tex_release_slot(record)
    constexpr uint32_t kListInsertAfter = 0x0C0565D6;  // util_list_insert_after(tail, node, after)
    constexpr uint32_t kMoveBlock = 0x0C05664A;  // tex_move_through_buffer(destination, source, size)
    constexpr uint32_t kFrameBytes = 32;  // seven saved registers and pr
    constexpr int32_t kOutOfRecords = 3;
    constexpr uint32_t kAlignMask = 31;
    constexpr uint32_t kTableBase = 8, kTableEntries = 12, kTableEntryBytes = 64;
    constexpr uint16_t kPairedFlag = 0x02;
    // Movable kinds (the second group, tested after the first, wins): flags 0x20/0x40, or 0x80/0x100 on a block
    // without the paired flag (the original tests the paired flag again before 0x100; it cannot change).
    constexpr uint16_t kSingleOwnerAny = 0x20 | 0x40, kSingleOwnerUnpaired = 0x80 | 0x100;
    constexpr uint16_t kTableOwnerAny = 0x200 | 0x400, kTableOwnerUnpaired = 0x800 | 0x1000;
    enum Kind : uint32_t { kFixed = 0, kSingleOwner = 1, kTableOwner = 2 };
    const auto kind_of = [&](Block block) {
        uint32_t kind = kFixed;
        const uint16_t first = block.flags();
        if ((first & kSingleOwnerAny) || (!(first & kPairedFlag) && (first & kSingleOwnerUnpaired)))
            kind = kSingleOwner;
        const uint16_t second = block.flags();
        if ((second & kTableOwnerAny) || (!(second & kPairedFlag) && (second & kTableOwnerUnpaired)))
            kind = kTableOwner;
        return kind;
    };
    const auto starts_after = [](uint32_t a, uint32_t b) {  // signed comparison of the block starts
        return static_cast<int32_t>(Block(a).start()) > static_cast<int32_t>(Block(b).start());
    };
    GuestFrame frame(kFrameBytes);

    uint32_t hole_node = load<uint32_t>(free_head);
    uint32_t used_node = load<uint32_t>(used_head);
    if (hole_node == 0 || used_node == 0) return 0;
    for (;;) {
        const uint32_t kind = kind_of(Block(used_node));
        if (kind != kFixed) {
            const Block hole(hole_node), block(used_node);
            if (static_cast<uint32_t>(hole.size()) + hole.start() == block.start()) {
                if ((hole.start() & kAlignMask) != 0) {  // the original computes the signed remainder mod 32
                    const uint32_t record = call_game<uint32_t>(kClaimRecord);
                    if (record == 0) return kOutOfRecords;
                    const Block head(record);
                    head.set_start(hole.start());
                    hole.set_start((hole.start() + kAlignMask) & ~kAlignMask);
                    const uint32_t cut = hole.start() - head.start();
                    head.set_size(static_cast<int32_t>(cut));
                    hole.set_size(static_cast<int32_t>(static_cast<uint32_t>(hole.size()) - cut));
                    if (hole.previous() == 0) {
                        call_game(kListInsertFront, free_head, free_tail, record);
                    } else {
                        call_game(kListInsertAfter, free_tail, record, hole.previous());
                    }
                }
                call_game(kMoveBlock, hole.start(), block.start(), block.size());
                const uint32_t old_start = block.start(), new_start = hole.start();
                block.set_start(new_start);
                const uint32_t moved_by = old_start - new_start;
                hole.set_start(hole.start() + static_cast<uint32_t>(block.size()));
                if (kind == kSingleOwner) {
                    const uint32_t start = block.start();
                    store<uint32_t>(block.owner() + kOwnerBlockAddress, start);
                } else {
                    const uint32_t word_moved_by = (moved_by >> 2) << 2;
                    const uint32_t start = block.start();
                    store<uint32_t>(block.owner() + kTableBase, start);
                    for (uint32_t offset = 0; offset < kTableEntryBytes; offset += 4) {
                        if (load<uint32_t>(block.owner() + kTableEntries + offset) == 0) continue;
                        const uint32_t entry = load<uint32_t>(block.owner() + kTableEntries + offset);
                        store<uint32_t>(entry + kOwnerBlockAddress,
                                        load<uint32_t>(entry + kOwnerBlockAddress) - word_moved_by);
                    }
                }
                const uint32_t next_hole = hole.next();
                if (next_hole != 0 && static_cast<uint32_t>(hole.size()) + hole.start() == Block(next_hole).start()) {
                    hole.set_size(static_cast<int32_t>(static_cast<uint32_t>(hole.size()) +
                                                       static_cast<uint32_t>(Block(next_hole).size())));
                    call_game(kListRemove, free_head, free_tail, next_hole);
                    call_game(kReleaseRecord, next_hole);
                }
            }
            // Skip the allocated blocks below the free block.
            if (used_node != 0 && starts_after(hole_node, used_node)) {
                do {
                    used_node = Block(used_node).next();
                } while (used_node != 0 && starts_after(hole_node, used_node));
            }
        } else {
            // A fixed block: advance the free list to the first free block at or above it, then the allocated
            // list to the first block at or above that.
            if (hole_node == 0) return 0;
            if (!(static_cast<int32_t>(Block(hole_node).start()) >= static_cast<int32_t>(Block(used_node).start()))) {
                do {
                    hole_node = Block(hole_node).next();
                    if (hole_node == 0) return 0;
                } while (!(static_cast<int32_t>(Block(hole_node).start()) >=
                           static_cast<int32_t>(Block(used_node).start())));
            }
            if (hole_node == 0 || used_node == 0) return 0;
            if (starts_after(hole_node, used_node)) {
                do {
                    used_node = Block(used_node).next();
                    if (used_node == 0) return 0;
                } while (starts_after(hole_node, used_node));
            }
        }
        if (used_node == 0 || hole_node == 0) return 0;
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C025500, tex_slot_clear, game::gfx::tex_slot_clear)
VS2_GAME_FUNCTION(0x0C055FCA, tex_bank_alloc_block, game::gfx::tex_bank_alloc_block)
VS2_GAME_FUNCTION(0x0C05641C, tex_bank_free_block, game::gfx::tex_bank_free_block)
VS2_GAME_FUNCTION(0x0C0552FA, tex_free_block, game::gfx::tex_free_block)
VS2_GAME_FUNCTION(0x0C056740, tex_block_list_sort, game::gfx::tex_block_list_sort)
VS2_GAME_FUNCTION(0x0C054B20, tex_banks_reset, game::gfx::tex_banks_reset)
VS2_GAME_FUNCTION(0x0C05664A, tex_move_through_buffer, game::gfx::tex_move_through_buffer)
VS2_GAME_FUNCTION(0x0C0567EC, tex_bank_compact, game::gfx::tex_bank_compact)
VS2_GAME_FUNCTION(0x0C055DF2, tex_bank_alloc_kind_block, game::gfx::tex_bank_alloc_kind_block)
