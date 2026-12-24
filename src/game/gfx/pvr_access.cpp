// Low-level PVR access and the texture slot / VRAM address helpers built on it.
#include "abi.h"
#include "guest.h"
#include "dc.h"
#include "scene_state.h"

namespace vs2::game::gfx {
namespace {

// Base of the PVR (Holly) register block: register offsets are added to it.
constexpr uint32_t kPvrRegisterBase = 0xA05F8000;

// Texture slot pool: 24-byte slots, 0x18000 bytes in all (4096 slots). The first halfword of a slot is its
// flags; bit 0 means "in use".
constexpr uint32_t kSlotPool = 0x0C20F658;
constexpr uint32_t kSlotPoolBytes = 0x18000;
constexpr uint32_t kSlotStride = 24;
constexpr uint16_t kSlotInUse = 1;

// Block lists, one per bank: 20-byte records {head pointer at +0}; each block has `next` at +8, `size` at +12.
constexpr uint32_t kBankSizeThreshold = 0x0C18AE14;
constexpr uint32_t kBankLists = 0x0C18AE1C;
constexpr uint32_t kBankListStride = 20;
constexpr uint32_t kBlockNext = 8, kBlockSize = 12;

// VRAM offset conversion between the 64-bit and the 32-bit address areas.
constexpr uint32_t kVramOddWordBit = 4;
constexpr uint32_t kVramBankBit = 0x00400000;
constexpr uint32_t kVramSecondHalf = 0x00800000;

}  // namespace

// Copies `bytes / 4` words from `source` to `destination` (also used to fill the store queues). The copy is a
// do-while: it always moves at least one word.
void sq_copy_words(uint32_t destination, uint32_t source, uint32_t bytes) {
    uint32_t words = bytes >> 2;
    do {
        bus::store<uint32_t>(destination, bus::load<uint32_t>(source));
        source += 4;
        destination += 4;
    } while (--words != 0);
}

// Writes a cache line back to memory; a no-op in the recompiled build.
void cache_writeback_line(uint32_t) {}

// Writes a 32-bit PVR register (offset from the register base). Returns 1.
int32_t pvr_write_reg(uint32_t offset, uint32_t value) {
    if (g_rewritesRunDirectly)
        pvr_write((kPvrRegisterBase + offset) & 0x1FFFFFFF, value);
    else
        bus::store<uint32_t>(kPvrRegisterBase + offset, value);
    render::scene_note_register_write(offset, value);
    return 1;
}

uint32_t pvr_read_reg(uint32_t offset) { return bus::load<uint32_t>(kPvrRegisterBase + offset); }

// Finds the first unused slot of the pool, marks it in use and returns its address; 0 when the pool is full.
uint32_t tex_claim_free_slot() {
    for (uint32_t slot = kSlotPool; slot < kSlotPool + kSlotPoolBytes; slot += kSlotStride) {
        if ((bus::load<uint16_t>(slot) & kSlotInUse) == 0) {
            bus::store<uint16_t>(slot, kSlotInUse);
            return slot;
        }
    }
    return 0;
}

// Marks the slot at `slot` unused (its in-use bit is the only one cleared, via a mask of 0xFFFE).
void tex_release_slot(uint32_t slot) {
    constexpr uint32_t kKeepOtherBits = 0xFFFE;
    for (uint32_t candidate = kSlotPool; candidate < kSlotPool + kSlotPoolBytes; candidate += kSlotStride) {
        if (candidate == slot) {
            bus::store<uint16_t>(candidate, static_cast<uint16_t>(bus::load<int16_t>(candidate) & kKeepOtherBits));
        }
    }
}

// Converts a texture memory address from the 64-bit area into the interleaved 32-bit-area offset: halve the
// address of each 8-byte unit, keep the low two bits, and add 4 MiB for a set bit 2 and again for the second
// 8 MiB.
uint32_t tex_encode_addr(uint32_t address) {
    uint32_t encoded = (address & ~7u) >> 1;
    encoded += address & 3;
    if (address & kVramOddWordBit) encoded += kVramBankBit;
    if (address >= kVramSecondHalf) encoded += kVramBankBit;
    return encoded;
}

// Selects the bank by comparing `size` with the threshold (written to *bankOut as a halfword), then returns the
// block of that bank's list whose size field equals `size`, or 0.
uint32_t tex_find_bank_block(int32_t size, int16_t& bankOut) {
    const uint16_t bank = size >= bus::load<int32_t>(kBankSizeThreshold) ? 1 : 0;
    bankOut = static_cast<int16_t>(bank);
    const int16_t selected = bankOut;
    uint32_t block = bus::load<uint32_t>(kBankLists + kBankListStride * selected);
    while (block != 0) {
        if (bus::load<uint32_t>(block + kBlockSize) == static_cast<uint32_t>(size)) return block;
        block = bus::load<uint32_t>(block + kBlockNext);
    }
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0563E0, tex_find_bank_block, game::gfx::tex_find_bank_block)
VS2_GAME_FUNCTION(0x0C056560, tex_claim_free_slot, game::gfx::tex_claim_free_slot)
VS2_GAME_FUNCTION(0x0C05658C, tex_release_slot, game::gfx::tex_release_slot)
VS2_GAME_FUNCTION(0x0C0570DE, tex_encode_addr, game::gfx::tex_encode_addr)
VS2_GAME_FUNCTION(0x0C058A3E, sq_copy_words, game::gfx::sq_copy_words)
VS2_GAME_FUNCTION(0x0C058A4E, cache_writeback_line, game::gfx::cache_writeback_line)
VS2_GAME_FUNCTION(0x0C058AC4, pvr_write_reg, game::gfx::pvr_write_reg)
VS2_GAME_FUNCTION(0x0C058AF6, pvr_read_reg, game::gfx::pvr_read_reg)
