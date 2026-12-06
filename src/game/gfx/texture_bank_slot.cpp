// Texture memory banks of fixed-size slots (the bank list at 0C18AE44): finding a free slot for a texture
// descriptor, starting a new bank when none has one; and the conversion of a texture memory offset kmiFBfreeEx
// uses.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kBankList = 0x0C18AE44;          // word: first bank
constexpr uint32_t kGfxFlags = 0x0C23A660;          // bit 2: compare free memory before rebuilding the list
constexpr uint32_t kGfxFlagCheckFree = 4;

constexpr uint32_t kSizeDivide = 0x0C056D60;        // tex_bank_size_divide(out, descriptor)
constexpr uint32_t kResetEntry = 0x0C056E88;        // tex_bank_reset_entry() -> a new bank or 0
constexpr uint32_t kHeadStore = 0x0C056F06;         // tex_bank_head_store(list, bank)
constexpr uint32_t kGetFreeMem = 0x0C055726;        // kmiFBgetfreememEx(&a, &b)
constexpr uint32_t kListRebuild = 0x0C05610C;       // tex_bank_list_rebuild(flag, size, bank) -> 0 when done
constexpr uint32_t kResetRange = 0x0C056EE0;        // tex_banks_reset_range(bank)

// A bank: +0 flags (halfword: high nibble the slot size class, bit 1 set once a slot is used), +4 next bank,
// +8 texture memory address of slot 0, +12 slot words (the descriptor using each slot, 0 when free).
constexpr uint32_t kBankNext = 4, kBankBase = 8, kBankSlots = 12, kBankSlotsEnd = 76;
constexpr uint16_t kBankClassMask = 0xF000, kBankUsed = 2;
constexpr uint32_t kDescriptorAddress = 28;

constexpr uint32_t kNoMemory = 3;

// tex_fb_free_mark's ranges.
constexpr uint32_t kHalf = 0x00400000, kUpper = 0x00800000, kUpperHalf = 0x00C00000;
constexpr uint32_t kUpperBase = 0xFF800000;   // -0x800000

}  // namespace

// tex_fb_free_mem_query: gives `descriptor` a slot in a bank of its size class (tex_bank_size_divide fills the
// class word, slot stride, size and slot count into the frame). Without a bank with a free slot a new bank is
// taken, cleared, linked in and the list rebuilt; when that fails (no bank, or the rebuild returns non-zero, after
// which tex_banks_reset_range releases it) the result is 3. Otherwise the descriptor gets the slot's address
// (+28), the slot the descriptor, the bank its used bit, and the result is 0.
uint32_t bank_slot_alloc(uint32_t descriptor) {
    GuestFrame frame(48);   // r14, r13, r12, r11, pr and 28 bytes of locals
    call_game(kSizeDivide, frame[8], descriptor);
    uint32_t bank = 0, slot = 0;
    uint32_t node = load<uint32_t>(kBankList);
    if (node != 0) {
        for (;;) {
            if ((load<uint16_t>(node) & kBankClassMask) == load<uint32_t>(frame[8])) {
                const uint32_t count = load<uint32_t>(frame[24]);
                uint32_t i = 0;
                if (i < count) {
                    for (;;) {
                        if (load<uint32_t>(node + kBankSlots + 4 * i) == 0) {
                            slot = i;
                            bank = node;
                            node = 0;
                            i = count;
                        }
                        if (++i >= count) break;
                        loop_back_edge(0x0C0551EE);
                    }
                }
            }
            if (bank == 0) node = load<uint32_t>(node + kBankNext);
            if (node == 0) break;
            loop_back_edge(0x0C0551D8);
        }
    }
    if (bank == 0) {
        bank = call_game<uint32_t>(kResetEntry);
        if (bank == 0) {
            g_cpu.t = 1;
            return kNoMemory;
        }
        for (uint32_t word = bank + kBankSlots;;) {
            store<uint32_t>(word, 0);
            word += 4;
            if (word >= bank + kBankSlotsEnd) break;
            loop_back_edge(0x0C05522A);
        }
        slot = 0;
        call_game(kHeadStore, kBankList, bank);
        store<uint16_t>(bank, static_cast<uint16_t>(static_cast<uint32_t>(load<int16_t>(bank)) |
                                                    load<uint32_t>(frame[8])));
        const uint32_t size = load<uint32_t>(frame[20]);
        uint32_t rebuilt;
        if ((load<uint32_t>(kGfxFlags) & kGfxFlagCheckFree) != 0) {
            call_game(kGetFreeMem, frame[0], frame[4]);
            const uint32_t short_of_memory = load<int32_t>(frame[0]) < load<int32_t>(frame[4]) ? 1 : 0;
            rebuilt = call_game<uint32_t>(kListRebuild, short_of_memory, size, bank);
        } else {
            rebuilt = call_game<uint32_t>(kListRebuild, 1, size, bank);
        }
        if (rebuilt != 0) {
            call_game(kResetRange, bank);
            return kNoMemory;   // T as tex_banks_reset_range left it
        }
        g_cpu.t = 1;
    } else {
        g_cpu.t = 0;
    }
    const uint32_t offset = multiply_32(slot, load<uint32_t>(frame[12]) >> 2) << 2;
    store<uint32_t>(descriptor + kDescriptorAddress, offset + load<uint32_t>(bank + kBankBase));
    store<uint32_t>(bank + kBankSlots + 4 * slot, descriptor);
    store<uint16_t>(bank, static_cast<uint16_t>(static_cast<uint32_t>(load<int16_t>(bank)) | kBankUsed));
    return 0;
}

// tex_fb_free_mark: converts the texture memory offset `address` for kmiFBfreeEx: below 8 MB, an offset in the
// upper 4 MB drops by 4 MB and gains 4, then (offset & ~3) * 2 + (offset & 3); from 8 MB on the same is done
// with 12 MB as the split and the result lowered by 8 MB. T keeps bit 31 of (offset & ~3) (the original's shll).
uint32_t fb_offset_convert(uint32_t address) {
    uint32_t bank = 0, base = 0;
    if (address < kUpper) {
        if (address >= kHalf) {
            address -= kHalf;
            bank = 4;
        }
    } else {
        if (address >= kUpperHalf) {
            address -= kHalf;
            bank = 4;
        }
        base = kUpperBase;
    }
    const uint32_t aligned = address & ~3u;
    g_cpu.t = aligned >> 31;
    return (aligned << 1) + (address & 3) + bank + base;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0551B2, tex_fb_free_mem_query, game::gfx::bank_slot_alloc)
VS2_GAME_FUNCTION(0x0C057100, tex_fb_free_mark, game::gfx::fb_offset_convert)
