// Loading and binding the match clock's asset block (the scenes that play or release the clock call it) and
// putting its entries into the slot table; with the sprite placement next to it in hud_03, the centred sprite
// 18403.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kSlotTableBlock = 0x0C1A18E8;   // u32: the block in use (see match/table_setup.cpp)
constexpr uint32_t kSlotTableId = 0x0C1A18EC;      // u16: the id the block was bound for
constexpr uint32_t kBlockA = 0x0C1A2790, kBlockB = 0x0C1A2798;   // u32: the two candidate blocks
constexpr uint32_t kAssetWork = 0x0C2D8198;
constexpr uint32_t kAssetWorkBuffer = 208;         // u32: second load's buffer, also asset_bind_block's
constexpr uint32_t kAssetWorkPalettes = 222;       // s16 per variant
constexpr uint32_t kBlockEntryCount = 12, kBlockEntries = 16;

constexpr uint32_t kClockId = 28695;
constexpr uint32_t kAssetLoad = 0x0C122F6C;        // asset_load(file, buffer)
constexpr uint32_t kAssetBindBlock = 0x0C1237C0;   // asset_bind_block(block, buffer, palette)
constexpr uint32_t kSlotTableInsert = 0x0C1158B8;  // slot_table_insert(id, entry)

constexpr uint32_t kSpriteRecord = 0x0C1A59EA;     // +4 width, +5 height (bytes)
constexpr uint32_t kSpriteAlloc = 0x0C122798;      // sprite_layer_alloc(layer, x, y, frame) -> sprite or 0
constexpr uint32_t kCentredSprite = 18403;

// (x + (x < 0)) >> 1: halving rounded toward zero, as the original's cmp/gt, addc, shar.
int32_t half_toward_zero(int32_t value) { return (value + (value < 0 ? 1 : 0)) >> 1; }

}  // namespace

// hud_bind_asset_block_28695: makes block B (variant != 0) or A current, records `id`, loads files 238/239 (for
// the clock id 28695) or 236/237 into it and the work buffer, binds it with the variant's palette and inserts its
// entries into the slot table under id, id + 1, ...
void bind_clock_asset_block(uint32_t variant, uint32_t id) {
    GuestFrame frame(28);   // r9..r13, pr and the variant at frame[0]
    store<uint32_t>(frame[0], variant);
    store<uint32_t>(kSlotTableBlock, load<uint32_t>(variant == 0 ? kBlockA : kBlockB));
    store<uint16_t>(kSlotTableId, static_cast<uint16_t>(id));
    const bool clock = id == kClockId;
    call_game(kAssetLoad, clock ? 238u : 236u, load<uint32_t>(kSlotTableBlock));
    call_game(kAssetLoad, clock ? 239u : 237u, load<uint32_t>(kAssetWork + kAssetWorkBuffer));
    const uint32_t palette = static_cast<uint32_t>(static_cast<int32_t>(
        load<int16_t>(load<uint32_t>(frame[0]) * 2 + kAssetWork + kAssetWorkPalettes)));
    call_game(kAssetBindBlock, load<uint32_t>(kSlotTableBlock), load<uint32_t>(kAssetWork + kAssetWorkBuffer),
              palette);
    uint32_t entry = load<uint32_t>(load<uint32_t>(kSlotTableBlock) + kBlockEntries);
    for (int32_t i = 0;;) {
        if (i >= static_cast<int32_t>(load<uint16_t>(load<uint32_t>(kSlotTableBlock) + kBlockEntryCount))) break;
        loop_back_edge(0x0C116A7E);
        const uint32_t word = load<uint32_t>(entry);
        entry += 4;
        call_game(kSlotTableInsert, id + static_cast<uint32_t>(i), word);
        ++i;
    }
    g_cpu.t = 1;
}

// hud_alloc_sprite_18403: tail-calls sprite_layer_alloc(0, (80 - width) / 2, (60 - height) / 2, 18403) with the
// size bytes of the record at 0C1A59EA (halves rounded toward zero). The original leaves the record's address in
// the word below the stack pointer.
uint32_t alloc_centred_sprite() {
    store<uint32_t>(g_cpu.r[15] - 4, kSpriteRecord);
    const int32_t y = half_toward_zero(60 - static_cast<int32_t>(load<uint8_t>(kSpriteRecord + 5)));
    const int32_t x = half_toward_zero(80 - static_cast<int32_t>(load<uint8_t>(kSpriteRecord + 4)));
    return tail_call_game<uint32_t>(kSpriteAlloc, 0u, static_cast<uint32_t>(x), static_cast<uint32_t>(y),
                                    kCentredSprite);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C116A08, hud_bind_asset_block_28695, game::hud::bind_clock_asset_block)
VS2_GAME_FUNCTION(0x0C0E9D1C, hud_alloc_sprite_18403, game::hud::alloc_centred_sprite)
