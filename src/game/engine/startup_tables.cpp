// Start-up of the asset tables and the six sprite layers, run once before the main loop.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kAssetIndex = 0x0C2B9570, kAssetIndexBytes = 324;
constexpr uint32_t kAssetSizeTable = 0x0C1A2810, kAssetSizeEntries = 162;
constexpr uint32_t kAssetRemapTable = 0x0C1A2A98, kAssetRemapEntries = 21747;
constexpr uint32_t kSpriteLayers = 0x0C19ED94;
constexpr int32_t kSpriteLayerCount = 6;
constexpr uint32_t kLayerField2Values = 0x0C17BD50;  // 6 words, one per layer: 0, 1, 2, 3, 5, 1
constexpr uint32_t kLayerField2Bytes = 4 * kSpriteLayerCount;
constexpr uint32_t kWord0C1AA850Value = 17890;

}  // namespace

// game_init_asset_sprite_tables: points the asset index, size and remap tables at their buffers, sets up the six
// sprite layers (each enabled, with its field-2 value from a constant table copied to the stack), then stores the
// start value of the word at 0C1AA850.
void init_asset_sprite_tables() {
    GuestFrame frame(48);  // five saved registers, the return address and the copied 24-byte table
    call::asset_init_index(kAssetIndex, kAssetIndexBytes);
    call::asset_set_entry_table(kAssetSizeTable, kAssetSizeEntries);
    call::asset_set_record_table(kAssetRemapTable, kAssetRemapEntries);
    call::sprite_layer_init(kSpriteLayers, static_cast<uint32_t>(kSpriteLayerCount));
    const uint32_t values = frame[0];
    copy_struct_words(values, kLayerField2Values, kLayerField2Bytes);
    for (int32_t layer = 0; layer < kSpriteLayerCount; ++layer) {
        call::sprite_layer_set_flag0(layer, 1);
        call::sprite_layer_set_field2(layer, load<uint32_t>(values + 4 * static_cast<uint32_t>(layer)));
    }
    call::asset_loading_anim_sprite_set(kWord0C1AA850Value);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C10D370, game_init_asset_sprite_tables, game::engine::init_asset_sprite_tables)
