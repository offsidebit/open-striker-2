// Icons placed on the 8-unit HUD grid with hud_draw_sprite_alpha at scale 1, full opacity and the same depth.
//
// Both take the icon's cell (column, row) and a signed kind byte that selects a row of a sprite-id table: four
// animation frames per kind for the single icon (frame 0 is the still image, frames 1..3 cycle every 7 ticks of
// the state record's counter), three sprites side by side for the strip.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)
constexpr float kIconDepth = 0x1.023638p-9f;        // 0.00197 as the game stores it (0x3B011B1C)
constexpr float kFullScale = 1.0f, kOpaque = 1.0f;

// A grid cell to layout units: the cell number times 8, as a 32-bit integer, then converted.
float cell_units(uint32_t cell) { return static_cast<float>(static_cast<int32_t>(cell << 3)); }

// The kind byte as the original reloads it (mov.b / exts.b): signed.
uint32_t kind_row(uint32_t kind) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(kind))); }

}  // namespace

// hud_draw_cell_icon (0C08C1FC): draws the icon of `kind` at cell (column, row). Animated icons show frame
// 1 + (counter / 7) % 3, where the counter is the word at +0x2C of the record at context +0x34; still ones show
// frame 0. The draw is a tail call.
void draw_cell_icon(ContextPointer context, uint32_t column, uint32_t row, uint32_t kind, uint32_t animated) {
    constexpr uint32_t kFrameTable = 0x0C12E604;   // s16 sprite ids, four frames per kind
    constexpr uint32_t kFramesPerKind = 4;
    constexpr int32_t kTicksPerFrame = 7, kAnimatedFrames = 3;
    constexpr uint32_t kStateRecord = 0x34, kCounter = 0x2C;
    uint32_t frame = 0;
    if (animated != 0) {
        const int32_t counter = load<int32_t>(load<uint32_t>(context.address + kStateRecord) + kCounter);
        frame = static_cast<uint32_t>(game_mod(game_div(counter, kTicksPerFrame), kAnimatedFrames) + 1);
    }
    const float y = cell_units(row);
    const float x = cell_units(column);
    const int16_t sprite = load<int16_t>(kFrameTable + 2 * kFramesPerKind * kind_row(kind) + 2 * frame);
    tail_call_game(kDrawSpriteAlpha, static_cast<int32_t>(sprite), x, y, kFullScale, kFullScale, kIconDepth,
                   kOpaque);
}

// hud_draw_icon_strip (0C08C294): draws the three sprites of `kind` side by side from cell (column, row),
// three cells (24 units) apart.
void draw_icon_strip(uint32_t column, uint32_t row, uint32_t kind) {
    constexpr uint32_t kStripTable = 0x0C12E4F8;   // s16 sprite ids, three per kind
    constexpr int32_t kPieces = 3;
    constexpr uint32_t kPieceStep = 24;
    // Saved r9..r13, fr13..fr15 and pr.
    GuestFrame frame(36);
    uint32_t sprites = kStripTable + 6 * kind_row(kind);
    const float y = cell_units(row);
    uint32_t xUnits = column << 3;
    for (int32_t piece = 0; piece < kPieces; ++piece, xUnits += kPieceStep, sprites += 2) {
        const float x = static_cast<float>(static_cast<int32_t>(xUnits));
        call_game(kDrawSpriteAlpha, static_cast<int32_t>(load<int16_t>(sprites)), x, y, kFullScale, kFullScale,
                  kIconDepth, kOpaque);
    }
}

// hud_draw_framed_bar @0C08BFD0: a bar `width` cells wide from cell (column, row): its left and right end pieces and
// the middle piece stretched over the width - 2 cells between them (sprites 18839, 18840 and 18838 when the fifth
// argument is non-zero, otherwise 18836, 18837 and 18835), then sprite `frame` over the same middle cells just
// below the row (from y = 8 * (row + 1) - 1, 4.2 units high) with opacity `alpha`. The bar's depth is 0.00198.
void draw_framed_bar(uint32_t column, uint32_t row, uint32_t width, uint32_t frame, float alpha) {
    struct Pieces {
        int32_t left, right, middle;
    };
    constexpr Pieces kHighlighted{18839, 18840, 18838}, kPlain{18836, 18837, 18835};
    constexpr float kCellSize = 8.0f;
    constexpr float kStripHeight = 0x1.0cccccp+2f;    // 4.2 (0x40866666)
    constexpr float kBarDepth = 0x1.0385c4p-9f;       // 0.00198 as the game stores it (0x3B01C2E2)
    const uint32_t highlighted = stack_argument(0);

    // Some positions convert the cell number times 8, others multiply after converting, as in the original.
    const float top = cell_units(row);
    const float left = cell_units(column);
    const float right = cell_units(column + width - 1);
    const float middleTop = static_cast<float>(static_cast<int32_t>(row)) * kCellSize;
    const float middleCells = static_cast<float>(static_cast<int32_t>(width - 2));
    const float middleLeft = static_cast<float>(static_cast<int32_t>(column + 1)) * kCellSize;
    const Pieces pieces = highlighted != 0 ? kHighlighted : kPlain;

    // Saved r12, r13, fr12..fr15, pr and 20 bytes of locals.
    GuestFrame saved(48);
    call_game(kDrawSpriteAlpha, pieces.left, left, top, kFullScale, kFullScale, kBarDepth, kOpaque);
    call_game(kDrawSpriteAlpha, pieces.right, right, top, kFullScale, kFullScale, kBarDepth, kOpaque);
    call_game(kDrawSpriteAlpha, pieces.middle, middleLeft, middleTop, middleCells, kFullScale, kBarDepth, kOpaque);
    const float stripTop = kCellSize * static_cast<float>(static_cast<int32_t>(row + 1)) + -1.0f;
    call_game(kDrawSpriteAlpha, static_cast<int32_t>(static_cast<int16_t>(frame)), middleLeft, stripTop, middleCells,
              kStripHeight, kBarDepth, alpha);
}

// hud_draw_framed_box: the same kind of bar placed in units rather than cells: a frame `width` cells (of 8 units) wide
// at (x, y): its left piece at x, its right piece at x + 8 * (width - 1) and the middle piece at x + 8 stretched over
// width - 2 cells (sprites 18845, 18846 and 18844 when `style` is 0, otherwise 18842, 18843 and 18841), all at
// scale 1, depth 0.00198 and full opacity. Then, when `content` (as a signed halfword) is non-zero, sprite `content`
// over the whole frame: at (x, y), `width` wide and 6 high, depth 0.001985 and opacity `alpha`.
void draw_framed_box(uint32_t content, uint32_t style, float x, float y, float width, float alpha) {
    struct Pieces {
        int32_t left, right, middle;
    };
    constexpr Pieces kPlain{18845, 18846, 18844}, kStyled{18842, 18843, 18841};
    constexpr float kCellSize = 8.0f;
    constexpr float kBarDepth = 0x1.0385c4p-9f;       // 0.00198 as the game stores it (0x3B01C2E2)
    constexpr float kContentDepth = 0x1.042d88p-9f;   // 0.001985 (0x3B0216C4)
    constexpr float kContentHeight = 6.0f;
    // Saved r13, fr12..fr15, pr and 24 bytes of locals.
    GuestFrame frame(48);

    const int16_t contentSprite = static_cast<int16_t>(content);
    const float right = kCellSize * (width + -1.0f) + x;
    const float middleCells = width + -2.0f;
    const float middleLeft = x + kCellSize;
    const Pieces pieces = style == 0 ? kPlain : kStyled;
    call_game(kDrawSpriteAlpha, pieces.left, x, y, kFullScale, kFullScale, kBarDepth, kOpaque);
    call_game(kDrawSpriteAlpha, pieces.right, right, y, kFullScale, kFullScale, kBarDepth, kOpaque);
    call_game(kDrawSpriteAlpha, pieces.middle, middleLeft, y, middleCells, kFullScale, kBarDepth, kOpaque);
    if (contentSprite == 0) return;
    call_game(kDrawSpriteAlpha, static_cast<int32_t>(contentSprite), x, y, width, kContentHeight, kContentDepth,
              alpha);
}

// Digits of the tables' numbers: sprite ids 18877..18886 for 0..9, indexed as the original does (a negative digit
// reads before the table).
int32_t digit_sprite(int32_t digit) {
    constexpr uint32_t kDigitSprites = 0x0C192BC4;   // s16 per digit
    return load<int16_t>(kDigitSprites + 2 * static_cast<uint32_t>(digit));
}

// hud_draw_cell_number: draws `value` (at most 99) at cell (column, row): one digit at the column, or two digits at the
// columns either side of it (the tens at column - 1, the units at column + 1). A negative value is drawn as its
// single (negative) remainder digit, as the original does.
void draw_cell_number(uint32_t column, uint32_t row, int32_t value) {
    constexpr int32_t kLargest = 99, kBase = 10;
    // Saved r8..r13, fr13..fr15 and pr.
    GuestFrame frame(40);
    if (value > kLargest) value = kLargest;
    const float y = cell_units(row);
    const int32_t units = game_mod(value, kBase);
    if (value >= kBase) {
        const int32_t tens = game_mod(game_div(value, kBase), kBase);
        call_game(kDrawSpriteAlpha, digit_sprite(tens), cell_units(column - 1), y, kFullScale, kFullScale,
                  kIconDepth, kOpaque);
        call_game(kDrawSpriteAlpha, digit_sprite(units), cell_units(column + 1), y, kFullScale, kFullScale,
                  kIconDepth, kOpaque);
        return;
    }
    call_game(kDrawSpriteAlpha, digit_sprite(units), cell_units(column), y, kFullScale, kFullScale, kIconDepth,
              kOpaque);
}

// hud_draw_signed_number: draws `value` with its sign at (x, y) in units: the magnitude capped at 99 (a value beyond
// -99 becomes +99 for the digits; its sign sprite is chosen first), the sign sprite (18964 for a positive value, 18954
// for a negative one, none for 0) 8 units lower and left of the digits. Two digits sit at x - 8 and x + 8 with the
// sign at x - 24; one digit at x with the sign at x - 16.
void draw_signed_number(int32_t value, float x, float y) {
    constexpr int32_t kLargest = 99, kBase = 10;
    constexpr uint32_t kPlusSprite = 18964, kMinusSprite = 18954;
    constexpr float kSignDrop = 8.0f;
    constexpr float kTwoDigitSign = -24.0f, kTensOffset = -8.0f, kUnitsOffset = 8.0f, kOneDigitSign = -16.0f;
    // Saved r10..r13, fr12..fr15 and pr.
    GuestFrame frame(36);
    uint32_t sign = 0;
    if (value > 0) {
        sign = kPlusSprite;
    } else if (value < 0) {
        sign = kMinusSprite;
    }
    // The magnitude as a 32-bit negation (the most negative value stays itself and is not capped).
    const auto magnitude = [&] {
        return value >= 0 ? value : static_cast<int32_t>(0u - static_cast<uint32_t>(value));
    };
    if (magnitude() > kLargest) value = kLargest;
    const float signY = y + kSignDrop;
    if (magnitude() >= kBase) {
        if (sign != 0) {
            call_game(kDrawSpriteAlpha, sign, x + kTwoDigitSign, signY, kFullScale, kFullScale, kIconDepth, kOpaque);
        }
        const int32_t tens = game_mod(game_div(magnitude(), kBase), kBase);
        call_game(kDrawSpriteAlpha, digit_sprite(tens), x + kTensOffset, y, kFullScale, kFullScale, kIconDepth,
                  kOpaque);
        call_game(kDrawSpriteAlpha, digit_sprite(game_mod(magnitude(), kBase)), x + kUnitsOffset, y, kFullScale,
                  kFullScale, kIconDepth, kOpaque);
        return;
    }
    if (sign != 0) {
        call_game(kDrawSpriteAlpha, sign, x + kOneDigitSign, signY, kFullScale, kFullScale, kIconDepth, kOpaque);
    }
    call_game(kDrawSpriteAlpha, digit_sprite(game_mod(magnitude(), kBase)), x, y, kFullScale, kFullScale, kIconDepth,
              kOpaque);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C08C1FC, hud_draw_cell_icon, game::hud::draw_cell_icon)
VS2_GAME_FUNCTION(0x0C08C294, hud_draw_icon_strip, game::hud::draw_icon_strip)
VS2_GAME_FUNCTION(0x0C08BFD0, hud_draw_framed_bar, game::hud::draw_framed_bar)
VS2_GAME_FUNCTION(0x0C08C0E2, hud_draw_framed_box, game::hud::draw_framed_box)
VS2_GAME_FUNCTION(0x0C08C302, hud_draw_cell_number, game::hud::draw_cell_number)
VS2_GAME_FUNCTION(0x0C08C3C4, hud_draw_signed_number, game::hud::draw_signed_number)
