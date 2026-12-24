// The description of one sprite, 80 bytes in the original: the asset routines fill it in, gfx_draw_sprite draws it.
#pragma once

#include <cstdint>

namespace vs2::game {

struct SpriteInfo {
    int32_t texture = 0;                          // +0: texture reference (index of the index table)
    float x = 0.0f, y = 0.0f, depth = 0.0f;       // +4: screen position; the vertices get 1 / depth
    float scaleX = 0.0f, scaleY = 0.0f;           // +16: scale of the texture's size
    float u0 = 0.0f, v0 = 0.0f;                   // +24: texture coordinates of the first corner
    float u1 = 0.0f, v1 = 0.0f;                   // +32: and of the opposite one
    uint32_t angle = 0;                           // +40: rotation, 1/65536 turn
    float alpha = 0.0f;                           // +44: opacity
    int32_t blendMode = 0;                        // +48: 0 opaque, 2/4 translucent/punch-through, -1 by translucency
    uint32_t flags = 0;                           // +52: anchor, filter, fog, clip (sprite_draw.cpp)
    uint32_t unused[6] = {};
};
static_assert(sizeof(SpriteInfo) == 80);

// One coordinate of a sprite's four corners.
struct CornerValues {
    float at[4] = {};
};

}  // namespace vs2::game
