// Drawing one HUD sprite from an asset: the asset's rectangle is turned into
// a 0x50-byte asset info record on the stack, positioned, scaled and given an
// alpha, then handed to the graphics library's sprite drawer.
//
// The three entry points share one body in the original: the two short ones
// load default arguments and branch into it, at the same stack depth.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "sh4ctx.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kNoRotation = 0;
constexpr int32_t kBlendByTranslucency = -1;

}  // namespace

// hud_draw_sprite_alpha: draws `asset` at (x, y, z), scaled by
// (scale_x, scale_y), with the given alpha clamped below at zero (a NaN alpha
// is kept, as the original's compare is false for it).
void draw_sprite_alpha(uint32_t asset, float x, float y, float scale_x, float scale_y, float z, float alpha) {
    if (0.0f > alpha) alpha = 0.0f;

    SpriteInfo info;
    const uint32_t rect = call::asset_get_rect(asset);
    call::asset_init_info(info);
    call::asset_fill_info(rect, info);
    call::asset_info_set_vec3(info, x, y, z);
    call::asset_info_set_fields(info, kNoRotation, kBlendByTranslucency, info.flags, alpha);
    info.scaleX = info.scaleX * scale_x;
    info.scaleY = info.scaleY * scale_y;
    call::gfx_draw_sprite(info);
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
