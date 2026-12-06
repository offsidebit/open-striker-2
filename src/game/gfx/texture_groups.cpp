// Texture groups: blocks of texture memory shared by several textures of one size, and the allocator entries that
// place a block at a chosen address or on a 2 KB boundary.
//
// A group is a 76-byte record from the pool at 0C227658 (0x13000 bytes): a halfword of flags (bit 0: record in
// use, bits 12..15: the group's layout code), the next group at +4 (singly linked list headed at 0C18AE44), the
// texture memory address of its block at +8 and one word per slot from +12 (non-zero: slot taken). The layout of
// a size (tex_bank_size_divide) gives the layout code, the bytes of one slot and the number of slots.
//
// The banks are the allocator's (texture_blocks.cpp): 20-byte records at 0C18AE1C with the allocated list at
// +0/+4, the free list at +8/+12 and the free byte count at +16; blocks are 24-byte records {flags, previous,
// next, start, size, owner}.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kGroupPool = 0x0C227658, kGroupPoolBytes = 0x13000, kGroupBytes = 76;
constexpr uint32_t kGroupList = 0x0C18AE44;   // head of the list of groups in use
constexpr uint16_t kGroupInUse = 0x0001;

constexpr uint32_t kBanks = 0x0C18AE1C, kBankBytes = 20;
constexpr uint32_t kBankUsedHead = 0, kBankUsedTail = 4, kBankFreeHead = 8, kBankFreeTail = 12, kBankFreeBytes = 16;
constexpr uint32_t kBlockNext = 8, kBlockStart = 12, kBlockSize = 16, kBlockOwner = 20;
constexpr uint32_t kOwnerAddress = 8;   // texture descriptor word receiving its block's address

constexpr uint32_t kListInsertFront = 0x0C0565B2;   // util_list_insert_front(head, tail, node)
constexpr uint32_t kListInsertAfter = 0x0C0565D6;   // util_list_insert_after(...)
constexpr uint32_t kListRemove = 0x0C0565F2;        // util_list_remove_node(head, tail, node)
constexpr uint32_t kClaimRecord = 0x0C056560;       // tex_claim_free_slot() -> block record or 0
constexpr uint32_t kReleaseRecord = 0x0C05658C;     // tex_release_slot(record)

constexpr int32_t kNoMemory = 3;

// Bank `index` (a sign-extended halfword) as its byte offset in the bank table, and its address.
uint32_t bank_offset(int16_t index) { return static_cast<uint32_t>(static_cast<int32_t>(index)) * kBankBytes; }

// `size` rounded up to 32 bytes the way the C code does it (the remainder of a negative size is negative).
int32_t round_up_32(int32_t size) {
    constexpr int32_t kAlignment = 32;
    const int32_t remainder = size >= 0 ? (size & (kAlignment - 1)) : -((-size) & (kAlignment - 1));
    return remainder != 0 ? size + (kAlignment - remainder) : size;
}

uint32_t block_word(uint32_t block, uint32_t offset) { return load<uint32_t>(block + offset); }
int32_t block_size(uint32_t block) { return load<int32_t>(block + kBlockSize); }

// ORs `bits` into a block's flags (each flag is ORed in by its own read-modify-write, as in the originals).
void or_block_flags(uint32_t block, uint16_t bits) { store<uint16_t>(block, static_cast<uint16_t>(load<uint16_t>(block) | bits)); }

}  // namespace

// tex_bank_head_store (list, group): pushes `group` at the head of the singly linked list whose head word is at
// `list`.
void tex_bank_head_store(uint32_t list, uint32_t group) {
    const uint32_t head = load<uint32_t>(list);
    store<uint32_t>(group + 4, head != 0 ? head : 0);
    store<uint32_t>(list, group);
}

// tex_bank_list_unlink (list, group): removes `group` from the singly linked list headed at `list`. The node whose
// next link is `group` is looked up first; when `group` is not the head, that node's link is replaced (at address
// 4 when there is none, as in the original). Returns that node (what the original leaves in r0), 0 when none.
uint32_t tex_bank_list_unlink(uint32_t list, uint32_t group) {
    uint32_t previous = 0;
    for (uint32_t node = load<uint32_t>(list); node != 0;) {
        if (load<uint32_t>(node + 4) == group) {
            previous = node;
            node = 0;
        } else {
            node = load<uint32_t>(node + 4);
        }
    }
    if (load<uint32_t>(list) == group)
        store<uint32_t>(list, load<uint32_t>(group + 4));
    else
        store<uint32_t>(previous + 4, load<uint32_t>(group + 4));
    return previous;
}

// tex_bank_reset_entry: claims the first unused group record of the pool (its flags become exactly 1) and returns
// it, or 0 when every record is in use.
uint32_t tex_bank_reset_entry() {
    for (uint32_t group = kGroupPool; group < kGroupPool + kGroupPoolBytes; group += kGroupBytes) {
        if ((load<uint16_t>(group) & kGroupInUse) == 0) {
            store<uint16_t>(group, kGroupInUse);
            return group;
        }
    }
    return 0;
}

// tex_banks_reset_range (group): marks the record `group` of the pool unused (clears bit 0 of its flags). The whole
// pool is walked, comparing each record with `group`; the pool's address is parked in the one-word frame.
void tex_banks_reset_range(uint32_t group) {
    constexpr uint16_t kKeep = 0xFFFE;
    GuestFrame frame(4);
    store<uint32_t>(frame[0], kGroupPool);
    for (uint32_t record = kGroupPool; record < kGroupPool + kGroupPoolBytes; record += kGroupBytes) {
        if (record == group) store<uint16_t>(record, static_cast<uint16_t>(load<uint16_t>(record) & kKeep));
    }
}

// tex_bank_size_divide (layout, descriptor): fills the five-word group layout of the texture size at the
// descriptor's +12 (8, 16, 32 or 64; bit 0 of its +24 picks the second variant): {layout code (the group flags'
// bits 12..15), bytes per slot, two words the group code does not read here, slots per group = 2048 / bytes per
// slot (rt_unsigned_div)}. Returns 1, or 0 for any other size (the layout is then left as it was).
int32_t tex_bank_size_divide(uint32_t layout, uint32_t descriptor) {
    constexpr uint32_t kGroupBytesTotal = 2048;
    struct Layout {
        uint32_t code, slotBytes, word8, word12;
    };
    // Rows by size (8, 16, 32, 64), each {bit 0 of +24 clear, set}.
    static constexpr Layout kLayouts[4][2] = {
        {{4096, 128, 32, 3984}, {8192, 128, 32, 4000}},
        {{12288, 128, 64, 4032}, {16384, 128, 96, 4064}},
        {{20480, 256, 256, 4096}, {24576, 512, 352, 3936}},
        {{28672, 1024, 1024, 4096}, {32768, 2048, 1376, 3424}},
    };
    const int32_t size = load<int32_t>(descriptor + 12);
    int row;
    if (size == 8)
        row = 0;
    else if (size == 16)
        row = 1;
    else if (size == 32)
        row = 2;
    else if (size == 64)
        row = 3;
    else {
        g_cpu.t = 0;   // the last comparison (cmp/eq #64)
        return 0;
    }
    const Layout& entry = kLayouts[row][(load<uint32_t>(descriptor + 24) & 1) != 0 ? 1 : 0];
    store<uint32_t>(layout, entry.code);
    store<uint32_t>(layout + 4, entry.slotBytes);
    store<uint32_t>(layout + 8, entry.word8);
    store<uint32_t>(layout + 12, entry.word12);
    store<uint32_t>(layout + 16, game_udiv(kGroupBytesTotal, load<uint32_t>(layout + 4)));
    return 1;
}

// tex_bank_release_slot_block (descriptor): gives back the group slot holding the texture `descriptor`. The group
// is the first of the list at 0C18AE44 with the layout code of the descriptor's size and a taken slot whose address
// (block + slot * bytes per slot) is the descriptor's +28. The slot is cleared; when it was the group's last one,
// the group's block is freed (tex_free_block), the group unlinked and its record released. Returns 0, 7 when no
// group holds the descriptor, or tex_free_block's error.
//
// The layout sits in the original's 20-byte local area; for a size without a layout it keeps whatever the stack
// held there, so the frame depth is the original's.
int32_t tex_bank_release_slot_block(uint32_t descriptor) {
    constexpr uint32_t kSizeLayout = 0x0C056D60;   // tex_bank_size_divide(layout, descriptor)
    constexpr uint32_t kFreeBlock = 0x0C0552FA;    // tex_free_block(address) -> 0 or an error
    constexpr uint32_t kUnlink = 0x0C056F18;       // tex_bank_list_unlink(list, group)
    constexpr uint32_t kReleaseGroup = 0x0C056EE0; // tex_banks_reset_range(group)
    constexpr uint32_t kSlotAddress = 28;          // descriptor word: the texture's address in memory
    constexpr uint32_t kLayoutCodeBits = 0xF000;
    constexpr int32_t kNotFound = 7;
    GuestFrame frame(44);   // r10-r14, pr and the 20-byte layout
    const uint32_t layout = frame[0];
    call_game(kSizeLayout, layout, descriptor);

    uint32_t group = 0, slot = 0;
    uint32_t count = load<uint32_t>(layout + 16);
    for (uint32_t node = load<uint32_t>(kGroupList); node != 0;) {
        if ((load<uint16_t>(node) & kLayoutCodeBits) == load<uint32_t>(layout) && count != 0) {
            uint32_t index = 0;
            do {
                if (load<uint32_t>(node + 12 + 4 * index) != 0) {
                    const uint32_t step = multiply_32(load<uint32_t>(layout + 4) >> 2, index);
                    if ((step << 2) + load<uint32_t>(node + 8) == load<uint32_t>(descriptor + kSlotAddress)) {
                        slot = index;
                        group = node;
                        node = 0;
                        index = count;
                    }
                }
                ++index;
            } while (index < count);
        }
        if (group == 0) node = load<uint32_t>(node + 4);
    }
    if (group == 0) return kNotFound;

    store<uint32_t>(group + 12 + 4 * slot, 0);
    count = load<uint32_t>(layout + 16);
    bool taken = false;
    for (uint32_t index = 0; index < count; ++index) {
        if (load<uint32_t>(group + 12 + 4 * index) != 0) taken = true;
    }
    if (taken) return 0;
    const int32_t error = call_game<int32_t>(kFreeBlock, load<uint32_t>(group + 8));
    if (error != 0) return error;
    call_game(kUnlink, kGroupList, group);
    call_game(kReleaseGroup, group);
    return 0;
}

// tex_bank_list_rebuild (bank, size, owner): allocates `size` bytes (rounded up to 32) for the descriptor `owner`
// from bank `bank`'s free list, preferring a block that starts on a 2 KB boundary or contains a whole 2 KB-aligned
// stretch of the size. Scanning the free blocks large enough (remembering the first one): a block starting on a
// boundary, one whose first boundary is at or past its end, or one whose bytes before the first boundary are
// enough is taken from its start; one with enough bytes from the first boundary on is taken at that boundary
// (tex_bank_list_remove_release, flags 4). Without any of these the first large-enough block is used. A block of
// exactly the size moves to the allocated list; otherwise a new block record is split off its start. The block's
// address goes to the descriptor's +8, the bank flag (0x200 for bank 0, else 0x400) and 4 are set and the bank's
// free count drops. Returns 0, or 3 when nothing fits or no block record is left.
int32_t tex_bank_list_rebuild(uint32_t bank, int32_t size, uint32_t owner) {
    constexpr int32_t kBoundary = 2048;
    constexpr uint32_t kPlaceAt = 0x0C056A12;   // tex_bank_list_remove_release(bank, address, size, owner, flags...)
    constexpr uint16_t kFlagBank0 = 0x200, kFlagOtherBank = 0x400, kFlagAllocated = 0x4;
    enum Choice { kNone, kFromStart, kAtBoundary };
    GuestFrame frame(44);   // r8-r14, pr and three local words
    store<int16_t>(frame[8], static_cast<int16_t>(bank));
    store<uint32_t>(frame[4], owner);
    size = round_up_32(size);
    const uint32_t bankAddress = kBanks + bank_offset(load<int16_t>(frame[8]));

    Choice choice = kNone;
    uint32_t first = 0, found = 0, boundary = 0;
    for (uint32_t node = load<uint32_t>(bankAddress + kBankFreeHead); node != 0;) {
        if (block_size(node) < size) {
            node = block_word(node, kBlockNext);
            continue;
        }
        if (first == 0) first = node;
        const int32_t start = load<int32_t>(node + kBlockStart);
        if (game_mod(start, kBoundary) == 0) {
            boundary = static_cast<uint32_t>(start);
            choice = kFromStart;
        } else {
            store<int32_t>(frame[0], start);
            boundary = (static_cast<uint32_t>(start) + kBoundary) & static_cast<uint32_t>(-kBoundary);
            const int32_t end = start + block_size(node);
            store<int32_t>(frame[0], end);
            if (static_cast<int32_t>(boundary) >= end ||
                static_cast<int32_t>(boundary - static_cast<uint32_t>(load<int32_t>(node + kBlockStart))) >= size) {
                choice = kFromStart;
            } else if (static_cast<int32_t>(static_cast<uint32_t>(end) - boundary) >= size) {
                choice = kAtBoundary;
            } else {
                node = block_word(node, kBlockNext);
                continue;
            }
        }
        found = node;
        break;
    }
    if (choice == kNone && first != 0) {
        found = first;
        choice = kFromStart;
    }
    if (found == 0) return kNoMemory;
    if (choice == kAtBoundary) {
        const PushedWords flags({1, 0});   // stack arguments: no 2 flag, the 4 flag
        return call_game<int32_t>(kPlaceAt, static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(frame[8]))),
                                  boundary, size, load<uint32_t>(frame[4]));
    }

    const uint16_t bankFlag = load<int16_t>(frame[8]) == 0 ? kFlagBank0 : kFlagOtherBank;
    uint32_t block;
    if (block_size(found) == size) {
        block = found;
        call_game(kListRemove, bankAddress + kBankFreeHead, bankAddress + kBankFreeTail, found);
        call_game(kListInsertFront, bankAddress + kBankUsedHead, bankAddress + kBankUsedTail, found);
        store<uint32_t>(load<uint32_t>(frame[4]) + kOwnerAddress, block_word(found, kBlockStart));
        store<uint32_t>(found + kBlockOwner, load<uint32_t>(frame[4]));
        store<uint16_t>(found, 1);
    } else {
        block = call_game<uint32_t>(kClaimRecord);
        if (block == 0) return kNoMemory;
        store<uint32_t>(block + kBlockStart, block_word(found, kBlockStart));
        store<int32_t>(block + kBlockSize, size);
        store<int32_t>(found + kBlockSize, block_size(found) - size);
        store<uint32_t>(found + kBlockStart, block_word(found, kBlockStart) + static_cast<uint32_t>(size));
        store<uint32_t>(frame[0], bankAddress);
        call_game(kListInsertFront, bankAddress + kBankUsedHead, bankAddress + kBankUsedTail, block);
        store<uint32_t>(load<uint32_t>(frame[4]) + kOwnerAddress, block_word(block, kBlockStart));
        store<uint32_t>(block + kBlockOwner, load<uint32_t>(frame[4]));
    }
    or_block_flags(block, bankFlag);
    or_block_flags(block, kFlagAllocated);
    store<int32_t>(bankAddress + kBankFreeBytes, load<int32_t>(bankAddress + kBankFreeBytes) - block_size(block));
    return 0;
}

// tex_bank_list_remove_release (bank, address, size, owner; stack: flag2, flag4): allocates `size` bytes (rounded
// up to 32) at `address` in bank `bank` for the descriptor `owner`. The free block taken is the first one that
// starts at or before `address` and reaches past it and to at least `address` + `size` (the size as given). Taken
// whole when its size is the rounded size; else a new block record is cut off its start (when the block starts at
// `address`) or its end (when it ends at `address` + `size`); else the block is split in three, the middle one
// allocated and the rest a new free block inserted after the free list's tail. The descriptor's +8 receives the
// block's address, the block the owner and the bank flag (0x800 for bank 0, else 0x1000), 2 when the first stack
// argument is non-zero and 4 when the second is; the bank's free count drops. Returns 0, or 3 when no block covers
// the range or no block record is left (a first record claimed for a three-way split is released again).
int32_t tex_bank_list_remove_release(uint32_t bank, uint32_t address, int32_t size, uint32_t owner) {
    constexpr uint16_t kFlagBank0 = 0x800, kFlagOtherBank = 0x1000, kFlag2 = 0x2, kFlag4 = 0x4;
    const uint32_t flag2 = stack_argument(0), flag4 = stack_argument(1);
    GuestFrame frame(48);   // r8-r14, pr and four local words
    store<int16_t>(frame[4], static_cast<int16_t>(bank));
    const int32_t end = static_cast<int32_t>(address + static_cast<uint32_t>(size));
    size = round_up_32(size);
    const uint32_t bankAddress = kBanks + bank_offset(load<int16_t>(frame[4]));

    uint32_t found = 0;
    for (uint32_t node = load<uint32_t>(bankAddress + kBankFreeHead); node != 0; node = block_word(node, kBlockNext)) {
        const int32_t start = load<int32_t>(node + kBlockStart);
        if (start > static_cast<int32_t>(address)) continue;
        if (!(start + block_size(node) > static_cast<int32_t>(address))) continue;
        if (start > end) continue;
        if (!(start + block_size(node) >= end)) continue;
        found = node;
        break;
    }
    if (found == 0) return kNoMemory;

    uint32_t block;
    if (block_size(found) == size) {
        block = found;
        call_game(kListRemove, bankAddress + kBankFreeHead, bankAddress + kBankFreeTail, found);
        call_game(kListInsertFront, bankAddress + kBankUsedHead, bankAddress + kBankUsedTail, found);
        store<uint32_t>(owner + kOwnerAddress, block_word(found, kBlockStart));
        store<uint32_t>(found + kBlockOwner, owner);
        store<uint16_t>(found, 1);
    } else if (block_word(found, kBlockStart) == address) {
        block = call_game<uint32_t>(kClaimRecord);
        if (block == 0) return kNoMemory;
        store<uint32_t>(block + kBlockStart, block_word(found, kBlockStart));
        store<int32_t>(block + kBlockSize, size);
        store<int32_t>(found + kBlockSize, block_size(found) - size);
        store<uint32_t>(found + kBlockStart, block_word(found, kBlockStart) + static_cast<uint32_t>(size));
        store<uint32_t>(frame[0], bankAddress);
        call_game(kListInsertFront, bankAddress + kBankUsedHead, bankAddress + kBankUsedTail, block);
        store<uint32_t>(owner + kOwnerAddress, block_word(block, kBlockStart));
        store<uint32_t>(block + kBlockOwner, owner);
    } else if (static_cast<int32_t>(block_word(found, kBlockStart) + block_word(found, kBlockSize)) == end) {
        block = call_game<uint32_t>(kClaimRecord);
        if (block == 0) return kNoMemory;
        store<int32_t>(found + kBlockSize, block_size(found) - size);
        store<uint32_t>(block + kBlockStart, address);
        store<int32_t>(block + kBlockSize, size);
        store<uint32_t>(frame[0], bankAddress);
        call_game(kListInsertFront, bankAddress + kBankUsedHead, bankAddress + kBankUsedTail, block);
        store<uint32_t>(owner + kOwnerAddress, block_word(block, kBlockStart));
        store<uint32_t>(block + kBlockOwner, owner);
    } else {
        block = call_game<uint32_t>(kClaimRecord);
        if (block == 0) return kNoMemory;
        const uint32_t rest = call_game<uint32_t>(kClaimRecord);
        store<uint32_t>(frame[0], rest);
        if (rest == 0) {
            call_game(kReleaseRecord, block);
            return kNoMemory;
        }
        const int32_t foundSize = block_size(found);
        store<int32_t>(frame[12], foundSize);
        const int32_t before = static_cast<int32_t>(address - block_word(found, kBlockStart));
        store<int32_t>(frame[8], before);
        store<int32_t>(found + kBlockSize, before);
        store<uint32_t>(block + kBlockStart, address);
        store<int32_t>(block + kBlockSize, size);
        call_game(kListInsertFront, bankAddress + kBankUsedHead, bankAddress + kBankUsedTail, block);
        store<uint32_t>(rest + kBlockStart, address + static_cast<uint32_t>(size));
        store<int32_t>(rest + kBlockSize, load<int32_t>(frame[12]) - size - load<int32_t>(frame[8]));
        call_game(kListInsertAfter, bankAddress + kBankFreeTail, rest, load<uint32_t>(bankAddress + kBankFreeTail));
        store<uint32_t>(owner + kOwnerAddress, block_word(block, kBlockStart));
        store<uint32_t>(block + kBlockOwner, owner);
    }
    or_block_flags(block, load<int16_t>(frame[4]) == 0 ? kFlagBank0 : kFlagOtherBank);
    if (flag2 != 0) or_block_flags(block, kFlag2);
    if (flag4 != 0) or_block_flags(block, kFlag4);
    store<int32_t>(bankAddress + kBankFreeBytes, load<int32_t>(bankAddress + kBankFreeBytes) - block_size(block));
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C056F06, tex_bank_head_store, game::gfx::tex_bank_head_store)
VS2_GAME_FUNCTION(0x0C056F18, tex_bank_list_unlink, game::gfx::tex_bank_list_unlink)
VS2_GAME_FUNCTION(0x0C056E88, tex_bank_reset_entry, game::gfx::tex_bank_reset_entry)
VS2_GAME_FUNCTION(0x0C056EE0, tex_banks_reset_range, game::gfx::tex_banks_reset_range)
VS2_GAME_FUNCTION(0x0C056D60, tex_bank_size_divide, game::gfx::tex_bank_size_divide)
VS2_GAME_FUNCTION(0x0C0553F0, tex_bank_release_slot_block, game::gfx::tex_bank_release_slot_block)
VS2_GAME_FUNCTION(0x0C05610C, tex_bank_list_rebuild, game::gfx::tex_bank_list_rebuild)
VS2_GAME_FUNCTION(0x0C056A12, tex_bank_list_remove_release, game::gfx::tex_bank_list_remove_release)
