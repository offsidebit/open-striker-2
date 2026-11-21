// A screen drawn from fixed sprite ids: a title sprite on a computed column, two corner sprites (two more when the
// screen mode is 7), and a column of eight rows, each a label sprite and a bar sprite - the last row instead has a
// pair of value sprites.
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;     // hud_draw_unit_sprite(asset, x, y, z)
constexpr uint32_t kDrawSpriteScaled = 0x0C0ED124;   // hud_draw_sprite_scaled(asset, x, y, z, alpha)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;    // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)

constexpr uint32_t kTitleTable = 0x0C1A2A98;         // table of 6-byte records; byte 5 is the value-sprite count
constexpr uint32_t kTitleWidthByte = 22084;          // byte of the table giving the title width
constexpr uint32_t kScreenMode = 0x0C2DB4A0;         // signed byte; 7 adds two corner sprites
constexpr uint32_t kRowAssetsSelected = 0x0C1A0780;  // s16 label sprite ids of the rows, selected row
constexpr uint32_t kRowAssetsNormal = 0x0C1A0770;    // ... and the other rows

constexpr uint32_t kTitleSprite = 20064;
constexpr uint32_t kCornerSprites[] = {20111, 20115};
constexpr uint32_t kModeCornerSprites[] = {20113, 20114};
constexpr uint32_t kBarSprite = 20081;
constexpr uint32_t kValueBase = 17888, kValueBaseOther = 17875;   // value sprite ids, selected or not
constexpr uint32_t kValueIdMask = 0xFFFFBFFF;
constexpr uint32_t kTitleRecordBytes = 6, kTitleCountByte = 5;

constexpr int32_t kTitleSpan = 80;
constexpr int32_t kSpecialMode = 7;   // the screen mode that adds corner sprites
constexpr int32_t kLastRow = 7, kRows = 8;
constexpr uint32_t kFrameBytes = 52;   // six saved registers, four saved floats, pr and 8 bytes of locals

constexpr float kDepth = 0x1.0385c4p-9f;   // 0.00198 as the game stores it (0x3B01C2E2)
constexpr float kTitleY = 24.0f, kTitleScale = 8.0f;
constexpr float kCornerY = 424.0f;
constexpr float kCornerX[] = {496.0f, 520.0f};
constexpr float kModeCornerX[] = {432.0f, 456.0f};
constexpr float kRowX = 32.0f, kFirstRowY = 120.0f, kRowStep = 32.0f;
constexpr float kBarWidth = 70.0f, kBarOffset = 16.0f, kValueStep = 8.0f;
constexpr float kOpaque = 1.0f;

uint32_t sprite_id(uint32_t table, uint32_t index) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(table + 2 * index)));
}

}  // namespace

// Draws the screen. The title's column is the span of 80 minus a table byte, halved towards zero, in 8-pixel units.
void hud_draw_option_rows() {
    GuestFrame frame(kFrameBytes);

    const int32_t width = kTitleSpan - static_cast<int32_t>(load<uint8_t>(kTitleTable + kTitleWidthByte));
    const int32_t half = (width + (width < 0 ? 1 : 0)) >> 1;
    call_game(kDrawUnitSprite, kTitleSprite, static_cast<float>(half) * kTitleScale, kTitleY, kDepth);
    for (int i = 0; i < 2; ++i) {
        call_game(kDrawUnitSprite, kCornerSprites[i], kCornerX[i], kCornerY, kDepth);
    }
    if (load<int8_t>(kScreenMode) == kSpecialMode) {
        for (int i = 0; i < 2; ++i) {
            call_game(kDrawUnitSprite, kModeCornerSprites[i], kModeCornerX[i], kCornerY, kDepth);
        }
    }

    float y = kFirstRowY;
    for (int32_t row = 0; row < kRows; ++row) {
        const bool selected = load<int8_t>(kScreenMode) == row;
        const uint32_t label = sprite_id(selected ? kRowAssetsSelected : kRowAssetsNormal, static_cast<uint32_t>(row));
        call_game(kDrawSpriteScaled, label, kRowX, y, kDepth, kOpaque);
        if (row != kLastRow) {
            call_game(kDrawSpriteAlpha, kBarSprite, kRowX, y + kBarOffset, kBarWidth, kOpaque, kDepth, kOpaque);
        } else {
            // The last row shows a value: a sprite and the one before it, the second lowered by its count.
            const uint32_t value = load<int8_t>(kScreenMode) == row ? kValueBase : kValueBaseOther;
            const uint32_t previous = value - 1;
            call_game(kDrawSpriteScaled, value, kRowX, y, kDepth, kOpaque);
            const uint32_t record = kTitleTable + (value & 0xFFFF & kValueIdMask) * kTitleRecordBytes;
            const float count = static_cast<float>(load<uint8_t>(record + kTitleCountByte));
            call_game(kDrawSpriteScaled, previous, kRowX, kValueStep * count + y, kDepth, kOpaque);
        }
        y += kRowStep;
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C10DC08, hud_draw_option_rows, game::gfx::hud_draw_option_rows)
