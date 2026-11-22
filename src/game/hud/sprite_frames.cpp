// Composite HUD sprites built from hud_draw_sprite_alpha / hud_draw_unit_sprite
// calls: a bordered panel (a stretched centre and four stretched border
// strips) and a grid of five-piece tiles. Sizes are in 8-unit layout steps:
// a sprite drawn at scale 1 covers 8 units.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;    // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;     // hud_draw_unit_sprite(asset, x, y, z)
constexpr float kUnit = 8.0f;
constexpr uint32_t kNoSprite = 0xFFFF;

}  // namespace

// hud_draw_bordered_panel: a panel of `width` x `height` at (x, y): the `centre` sprite
// stretched over it, then - unless `edge` is 0xFFFF - the `edge` sprite as
// strips `border` wide along the top, left, bottom and right (the last one a
// tail call). Either sprite is skipped when its low 16 bits are 0xFFFF.
void draw_bordered_panel(uint32_t centre, uint32_t edge, float border, float x, float y, float width, float height,
                         float alpha, float z) {
    float edgeScale, spanScale;
    const float heightScale = height / kUnit;
    {
        // Saved r13, fr12..fr15, pr and 32 bytes of locals.
        GuestFrame frame(56);
        if ((centre & 0xFFFF) != kNoSprite) {
            call_game(kDrawSpriteAlpha, centre, x, y, width / kUnit, heightScale, z, alpha);
        }
        if ((edge & 0xFFFF) == kNoSprite) return;
        edgeScale = border / kUnit;
        spanScale = (2.0f * border + width) / kUnit;
        call_game(kDrawSpriteAlpha, edge, x - border, y - border, spanScale, edgeScale, z, alpha);
        call_game(kDrawSpriteAlpha, edge, x - border, y, edgeScale, heightScale, z, alpha);
        call_game(kDrawSpriteAlpha, edge, x - border, y + height, spanScale, edgeScale, z, alpha);
    }
    tail_call_game(kDrawSpriteAlpha, edge, x + width, y, edgeScale, heightScale, z, alpha);
}

// hud_draw_tile_grid: a 4 x 3 grid of tiles 20 units apart, each made of sprites
// 18603..18607: top-left, top-right (+16 across), bottom-left (+16 down),
// bottom-middle (+8 across) and bottom-right.
void draw_tile_grid(float z) {
    constexpr uint32_t kTopLeft = 18603, kTopRight = 18604, kBottomLeft = 18605, kBottomMiddle = 18606,
                       kBottomRight = 18607;
    constexpr int32_t kColumns = 4, kRowsEnd = 60, kPitch = 20;
    const auto at = [](int32_t units) { return static_cast<float>(units) * kUnit; };
    // Saved r8..r13, fr12..fr15, pr and a local.
    GuestFrame frame(48);
    for (int32_t column = 0; column < kColumns; ++column) {
        const int32_t left = column * kPitch;
        for (int32_t top = 0; top < kRowsEnd; top += kPitch) {
            const float x = at(left), y = at(top);
            call_game(kDrawUnitSprite, kTopLeft, x, y, z);
            const float right = at(left + 16);
            call_game(kDrawUnitSprite, kTopRight, right, y, z);
            const float bottom = at(top + 16);
            call_game(kDrawUnitSprite, kBottomLeft, x, bottom, z);
            call_game(kDrawUnitSprite, kBottomMiddle, at(left + 8), bottom, z);
            call_game(kDrawUnitSprite, kBottomRight, right, bottom, z);
        }
    }
}

// hud_draw_top_strip: a strip of five sprites (18608..18612) side by side, 128 units apart from x = 0, at y = 32 and
// depth `z` (the last as a tail call).
void draw_top_strip(float z) {
    constexpr uint32_t kFirstSprite = 18608;
    constexpr int32_t kPieces = 5;
    constexpr float kTop = 32.0f;
    constexpr float kPieceX[kPieces] = {0.0f, 128.0f, 256.0f, 384.0f, 512.0f};
    {
        // Saved fr14, fr15 and pr.
        GuestFrame frame(12);
        for (int32_t piece = 0; piece + 1 < kPieces; ++piece) {
            call_game(kDrawUnitSprite, kFirstSprite + piece, kPieceX[piece], kTop, z);
        }
    }
    tail_call_game(kDrawUnitSprite, kFirstSprite + kPieces - 1, kPieceX[kPieces - 1], kTop, z);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0ED2E0, hud_draw_bordered_panel, game::hud::draw_bordered_panel)
VS2_GAME_FUNCTION(0x0C0ED1B6, hud_draw_tile_grid, game::hud::draw_tile_grid)
VS2_GAME_FUNCTION(0x0C0ED294, hud_draw_top_strip, game::hud::draw_top_strip)
