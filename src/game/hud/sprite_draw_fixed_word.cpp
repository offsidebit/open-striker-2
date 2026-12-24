// A variant of hud_draw_sprite_alpha (sprite_draw.cpp) that hands asset_info_set_fields the fixed word 33797
// (0x8405) instead of the one asset_fill_info left at +52 of the info record.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kNoRotation = 0;
constexpr int32_t kBlendByTranslucency = -1;
constexpr uint32_t kFixedWord = 33797;

}  // namespace

// hud_fill_asset_info_33797: draws `asset` at (x, y, z), scaled by (scale_x, scale_y), with the alpha clamped below
// at zero (a NaN alpha is kept, as the original's compare is false for it).
void draw_sprite_alpha_fixed_word(uint32_t asset, float x, float y, float scale_x, float scale_y, float z,
                                  float alpha) {
    if (0.0f > alpha) alpha = 0.0f;
    SpriteInfo info;
    const uint32_t rect = call::asset_get_rect(asset);
    call::asset_init_info(info);
    call::asset_fill_info(rect, info);
    call::asset_info_set_vec3(info, x, y, z);
    call::asset_info_set_fields(info, kNoRotation, kBlendByTranslucency, kFixedWord, alpha);
    info.scaleX = info.scaleX * scale_x;
    info.scaleY = info.scaleY * scale_y;
    call::gfx_draw_sprite(info);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0ED028, hud_fill_asset_info_33797, game::hud::draw_sprite_alpha_fixed_word)
