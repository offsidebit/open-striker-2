// The pieces of a side's player card on layer 0: a bar (sprite 19388), the side's title (18423 for side 0, 18424
// for side 1) and the border sprites 18425..18431, each placed from the sizes in the sprite layout table. Side 0's
// card is at x 4, side 1's at the right so that its border ends at x 76; both start at row 33 below the screen
// origin. The originals share one body (at 0C0EA5FA) that both entry points branch to after popping their frame.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kSpriteAlloc = 0x0C122798;     // sprite_layer_alloc(layer, x, y, sprite)
constexpr uint32_t kScreenOriginY = 0x0C12251A;   // engine_word_0c362308_get()
constexpr uint32_t kLayout = 0x0C1A2A98;          // 6 bytes per sprite frame: +4 width, +5 height
constexpr uint32_t kLayoutBytes = 6, kLayoutWidth = 4, kLayoutHeight = 5;
constexpr uint32_t kFrameMask = 0xBFFF;           // bit 14 of a sprite id is not part of its frame number
constexpr uint32_t kLayer = 0;

constexpr uint32_t kBar = 19388, kWideBar = 17398;   // the second only sizes side 0's bar offset
constexpr int16_t kTitleSide0 = 18423, kTitleSide1 = 18424;
constexpr uint32_t kPiece18425 = 18425, kPiece18426 = 18426, kPiece18427 = 18427, kPiece18428 = 18428;
constexpr uint32_t kPiece18429 = 18429, kPiece18430 = 18430, kPiece18431 = 18431;
constexpr uint32_t kCardRow = 33;
constexpr int32_t kSide0Column = 4, kSide1Right = 76;

uint32_t layout_entry(uint32_t sprite) { return kLayout + kLayoutBytes * (sprite & kFrameMask); }
uint32_t width(uint32_t sprite) { return load<uint8_t>(layout_entry(sprite) + kLayoutWidth); }
uint32_t height(uint32_t sprite) { return load<uint8_t>(layout_entry(sprite) + kLayoutHeight); }

// The shared body: (full, x, y, side), all bytes. `full` = 1 adds the four pieces 18426, 18428, 18429 and 18431.
void draw_card_pieces(uint32_t full, uint32_t x, uint32_t y, uint32_t sideArgument) {
    constexpr uint32_t kFrameBytes = 48;   // r8..r13, pr and 20 bytes of locals
    const GuestFrame frame(kFrameBytes);
    const uint32_t side = sideArgument & 0xFF;
    // Side 0's bar is moved right by the width difference of the two bars, kept as a byte.
    const uint32_t barOffset = side == 0 ? (width(kWideBar) - width(kBar)) & 0xFF : 0;
    const int16_t title = side == 0 ? kTitleSide0 : kTitleSide1;
    const uint32_t originY = call_game<uint32_t>(kScreenOriginY);
    const uint32_t row = (static_cast<uint32_t>(static_cast<int8_t>(y)) + originY) & 0xFF;
    const uint32_t column = x & 0xFF;

    const auto put = [](uint32_t sprite, uint32_t px, uint32_t py) {
        call_game(kSpriteAlloc, kLayer, px, py, sprite);
    };
    put(kBar, barOffset + column, row);
    put(static_cast<uint32_t>(title), column + width(kPiece18428) + 1, row + height(kBar) + 1);
    put(kPiece18425, column + width(kPiece18428) + 2, row + height(kBar) + height(kPiece18428) + height(kPiece18427));
    put(kPiece18427, column, row + height(kBar) + height(kPiece18428));
    put(kPiece18430, column + width(kPiece18428) + width(kTitleSide0) + 1, row + height(kBar) + height(kPiece18428));
    if ((full & 0xFF) != 1) return;
    put(kPiece18428, column + 1, row + height(kBar));
    put(kPiece18426, column + 1, row + height(kBar) + height(kPiece18428) + height(kPiece18427));
    put(kPiece18431, column + width(kPiece18428) + width(kTitleSide0) + 1, row + height(kBar));
    put(kPiece18429, column + width(kPiece18428) + width(kTitleSide0) + 1,
        row + height(kBar) + height(kPiece18428) + height(kPiece18427));
}

// The column of a side's card. The entry points read the two widths as signed bytes.
uint32_t card_column(int32_t side) {
    if (side == 0) return kSide0Column;
    const int32_t borderWidth = load<int8_t>(layout_entry(kPiece18427) + kLayoutWidth);
    const int32_t titleWidth = load<int8_t>(layout_entry(kTitleSide0) + kLayoutWidth);
    return static_cast<uint32_t>(kSide1Right - 2 * borderWidth - titleWidth);
}

}  // namespace

// The card's bar, title and five border pieces for side `side` (a byte).
void draw_side_card_pieces(uint32_t side) {
    const int32_t sideByte = static_cast<int8_t>(side);
    draw_card_pieces(0, card_column(sideByte), kCardRow, static_cast<uint32_t>(sideByte));
}

// The same with the four further border pieces.
void draw_side_card_pieces_full(uint32_t side) {
    const int32_t sideByte = static_cast<int8_t>(side);
    draw_card_pieces(1, card_column(sideByte), kCardRow, static_cast<uint32_t>(sideByte));
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0EA8CC, hud_draw_side_card_pieces, game::hud::draw_side_card_pieces)
VS2_GAME_FUNCTION(0x0C0EA8A2, hud_draw_side_card_pieces_full, game::hud::draw_side_card_pieces_full)
