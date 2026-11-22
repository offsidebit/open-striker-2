// hud_draw_glyph_cluster: draws a cluster of glyph sprites on layer 1. Each glyph is a frame number (s16) from a
// table; a row is three glyphs side by side, the advance between neighbours coming from the width bytes
// of two entries of the sprite layout table.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sh4ctx.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kFrameTable = 0x0C17B328;       // rows of three s16 frames (6 bytes each)
constexpr uint32_t kRowSize = 6;
constexpr uint32_t kLayoutTable = 0x0C1A2A98;      // sprite layout entries (6 bytes each, see LayoutEntry)
constexpr uint32_t kFirstWidth = kLayoutTable + 2088 + 4;    // u8: advance from the first glyph to the second
constexpr uint32_t kSecondWidth = kLayoutTable + 2112 + 4;   // u8: advance from the second glyph to the third
constexpr uint32_t kSpriteLayerAlloc = 0x0C122798; // sprite_layer_alloc(layer, x, y, frame)
constexpr uint32_t kFreeSpritesAt = 0x0C12287C;   // sprite_layer_free_at_position(layer, x, y, frame)
constexpr uint32_t kLayer = 1;
constexpr uint32_t kRowsType = 4;                  // the type drawn as four rows from the start of the table
constexpr uint32_t kRowCount = 4;

uint32_t frame_number(uint32_t address) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(address)));
}

// The three glyphs of the row at `row`, left to right; the advances are read when each is drawn.
void draw_row(uint32_t function, uint32_t x, uint32_t y, uint32_t row) {
    call_game(function, kLayer, x, y, frame_number(row));
    const uint32_t second = x + load<uint8_t>(kFirstWidth);
    call_game(function, kLayer, second, y, frame_number(row + 2));
    call_game(function, kLayer, second + load<uint8_t>(kSecondWidth), y, frame_number(row + 4));
}

}  // namespace

// hud_draw_glyph_cluster @0C1097A8: draws at (x, y), the low bytes of the first two arguments. Type 4 draws the
// first four rows of the frame table through sub_0c12287c; any other type draws its own row
// (table + 6 * type) through sprite_layer_alloc.
void glyph_cluster(uint32_t x, uint32_t y, uint32_t type) {
    GuestFrame frame(40);    // six saved registers, pr and 12 bytes of locals
    const uint32_t left = x & 0xFF;
    const uint32_t top = y & 0xFF;
    const uint32_t kind = type & 0xFF;
    if (kind != kRowsType) {
        draw_row(kSpriteLayerAlloc, left, top, kFrameTable + kRowSize * kind);
        return;
    }
    for (uint32_t row = 0; row < kRowCount; ++row) {
        draw_row(kFreeSpritesAt, left, top, kFrameTable + kRowSize * row);
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C1097A8, hud_draw_glyph_cluster, game::hud::glyph_cluster)
