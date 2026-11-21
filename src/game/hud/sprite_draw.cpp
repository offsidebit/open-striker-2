// Drawing one HUD sprite from an asset: the asset's rectangle is turned into
// a 0x50-byte asset info record on the stack, positioned, scaled and given an
// alpha, then handed to the graphics library's sprite drawer.
//
// The three entry points share one body in the original: the two short ones
// load default arguments and branch into it, at the same stack depth.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sh4ctx.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kAssetGetRect = 0x0C123F3C;        // asset_get_rect(asset): shared rectangle record
constexpr uint32_t kAssetInitInfo = 0x0C1240D8;       // asset_init_info(info)
constexpr uint32_t kAssetFillInfo = 0x0C124044;       // asset_fill_info(rect, info)
constexpr uint32_t kAssetSetVector = 0x0C1240BE;      // asset_info_set_vec3(info, x, y, z)
constexpr uint32_t kAssetSetFields = 0x0C1240CC;      // asset_info_set_fields(info, a, b, c, scale)
constexpr uint32_t kGfxDrawSprite = 0x0C02C858;       // gfx_draw_sprite(info)

// Asset info record fields touched here.
constexpr uint32_t kInfoWidth = 16;                   // float, scaled by scale_x
constexpr uint32_t kInfoHeight = 20;                  // float, scaled by scale_y
constexpr uint32_t kInfoWord52 = 52;                  // word, kept as asset_fill_info left it

// asset_info_set_fields arguments: word +40 cleared, +48 set to -1 (all bits).
constexpr uint32_t kInfoWord40 = 0;
constexpr uint32_t kInfoWord48 = 0xFFFFFFFF;

// Saved fr15, pr and 104 bytes of locals; the info record is at +24.
constexpr uint32_t kFrameSize = 112;
constexpr uint32_t kInfoOffset = 24;

}  // namespace

// hud_draw_sprite_alpha: draws `asset` at (x, y, z), scaled by
// (scale_x, scale_y), with the given alpha clamped below at zero (a NaN alpha
// is kept, as the original's compare is false for it).
void draw_sprite_alpha(uint32_t asset, float x, float y, float scale_x, float scale_y, float z, float alpha) {
    if (0.0f > alpha) alpha = 0.0f;

    GuestFrame frame(kFrameSize);
    const uint32_t info = frame[kInfoOffset];
    const uint32_t rect = call_game<uint32_t>(kAssetGetRect, asset);
    call_game(kAssetInitInfo, info);
    call_game(kAssetFillInfo, rect, info);
    call_game(kAssetSetVector, info, x, y, z);
    call_game(kAssetSetFields, info, kInfoWord40, kInfoWord48, load<uint32_t>(info + kInfoWord52), alpha);
    store<float>(info + kInfoWidth, load<float>(info + kInfoWidth) * scale_x);
    store<float>(info + kInfoHeight, load<float>(info + kInfoHeight) * scale_y);
    call_game(kGfxDrawSprite, info);
}

// hud_draw_unit_sprite: the same at unit scale and full alpha.
void draw_unit_sprite(uint32_t asset, float x, float y, float z) {
    draw_sprite_alpha(asset, x, y, 1.0f, 1.0f, z, 1.0f);
}

// hud_draw_sprite_scaled: the same at unit scale with an alpha.
void draw_sprite_scaled(uint32_t asset, float x, float y, float z, float alpha) {
    draw_sprite_alpha(asset, x, y, 1.0f, 1.0f, z, alpha);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0ECE54, hud_draw_sprite_alpha, game::hud::draw_sprite_alpha)
VS2_GAME_FUNCTION(0x0C0ED110, hud_draw_unit_sprite, game::hud::draw_unit_sprite)
VS2_GAME_FUNCTION(0x0C0ED124, hud_draw_sprite_scaled, game::hud::draw_sprite_scaled)
