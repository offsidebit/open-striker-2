// A variant of hud_draw_sprite_alpha (sprite_draw.cpp) that hands asset_info_set_fields the fixed word 33797
// (0x8405) instead of the one asset_fill_info left at +52 of the info record.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kAssetGetRect = 0x0C123F3C;        // asset_get_rect(asset): shared rectangle record
constexpr uint32_t kAssetInitInfo = 0x0C1240D8;       // asset_init_info(info)
constexpr uint32_t kAssetFillInfo = 0x0C124044;       // asset_fill_info(rect, info)
constexpr uint32_t kAssetSetVector = 0x0C1240BE;      // asset_info_set_vec3(info, x, y, z)
constexpr uint32_t kAssetSetFields = 0x0C1240CC;      // asset_info_set_fields(info, a, b, c, scale)
constexpr uint32_t kGfxDrawSprite = 0x0C02C858;       // gfx_draw_sprite(info)

constexpr uint32_t kInfoWidth = 16, kInfoHeight = 20;   // floats of the info record
constexpr uint32_t kInfoWord40 = 0, kInfoWord48 = 0xFFFFFFFF;
constexpr uint32_t kFixedWord = 33797;

// Saved fr15, pr and 104 bytes of locals; the info record is at +24.
constexpr uint32_t kFrameSize = 112, kInfoOffset = 24;

}  // namespace

// hud_fill_asset_info_33797: draws `asset` at (x, y, z), scaled by (scale_x, scale_y), with the alpha clamped below
// at zero (a NaN alpha is kept, as the original's compare is false for it).
void draw_sprite_alpha_fixed_word(uint32_t asset, float x, float y, float scale_x, float scale_y, float z,
                                  float alpha) {
    if (0.0f > alpha) alpha = 0.0f;
    GuestFrame frame(kFrameSize);
    const uint32_t info = frame[kInfoOffset];
    const uint32_t rect = call_game<uint32_t>(kAssetGetRect, asset);
    call_game(kAssetInitInfo, info);
    call_game(kAssetFillInfo, rect, info);
    call_game(kAssetSetVector, info, x, y, z);
    call_game(kAssetSetFields, info, kInfoWord40, kInfoWord48, kFixedWord, alpha);
    store<float>(info + kInfoWidth, load<float>(info + kInfoWidth) * scale_x);
    store<float>(info + kInfoHeight, load<float>(info + kInfoHeight) * scale_y);
    call_game(kGfxDrawSprite, info);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0ED028, hud_fill_asset_info_33797, game::hud::draw_sprite_alpha_fixed_word)
