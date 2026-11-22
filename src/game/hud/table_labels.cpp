// The two label columns of the team table screen that place their sprites with sprite_layer_alloc (the first
// drawer table, 0C140CC4, see stat_rows.cpp): each column drawer takes (x, y, team) in cells. Unlike their copies
// for the second sprite entry point, these two move one of the placed sprites by a few pixels afterwards.
//
// Both write a sprite's position floats with single moves: they are reached only from hud_table_draw_row, through
// hud_table_script_step from the results scene (match_scene_10_results, dispatched by the scene jump at 0C0A4DB6),
// none of which switches the FPU to pair moves, and the scene jump is always entered with FPSCR.SZ = 0.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "hud/records.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kSpriteAlloc = 0x0C122798;   // sprite_layer_alloc(layer, x, y, frame) -> sprite or 0
constexpr uint32_t kPutChar = 0x0C0CCA9E;       // text_put_char(x, y, text)
constexpr uint32_t kLabelLayer = 5, kShadowLayer = 3, kBackLayer = 0;

// A placed sprite's screen position in pixels.
constexpr uint32_t kSpriteX = 4, kSpriteY = 8;

uint32_t sign_extended_16(int16_t value) { return static_cast<uint32_t>(static_cast<int32_t>(value)); }

}  // namespace

// hud_draw_indexed_label: label `index` at (x, y) - its sprite from the table 0C1930D8 on the label layer, moved
// right by the s16 pixel offset of the table 0C193100, its shadow from 0C193114, and the cell frame 20360 behind.
void draw_indexed_label(uint32_t x, uint32_t y, uint32_t index) {
    constexpr uint32_t kLabelSprites = 0x0C1930D8, kLabelNudgeX = 0x0C193100, kLabelShadows = 0x0C193114;
    constexpr uint32_t kCellFrame = 20360;
    constexpr uint32_t kFrameBytes = 28;   // four saved registers, pr, the index and its table offset
    gfx::vector_unit::require_single_moves("hud_draw_indexed_label entered with FPSCR.SZ=1");

    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[0], index);
    store<uint32_t>(frame[4], 4 * index);
    const uint32_t label =
        call_game<uint32_t>(kSpriteAlloc, kLabelLayer, x, y, load<uint32_t>(kLabelSprites + 4 * index));
    if (label != 0) {
        const int32_t nudge = load<int16_t>(kLabelNudgeX + 2 * load<uint32_t>(frame[0]));
        store<float>(label + kSpriteX, load<float>(label + kSpriteX) + static_cast<float>(nudge));
    }
    call_game(kSpriteAlloc, kShadowLayer, x, y, load<uint32_t>(kLabelShadows + load<uint32_t>(frame[4])));
    call_game(kSpriteAlloc, kBackLayer, x, y, kCellFrame);
}

// hud_table_draw_label: the label column of `team`: the cell frame and its shadow, the label of the team row's
// +7 (frames 0C1931A4) one column right of x - its sprite then placed at pixel row 8 * y + 2 - and the team's
// name, a character at a time from two columns past the label (layout width of frame 4038), each advanced by the
// width of frame 3941. The characters go through a two-byte string on the stack, as text_put_char takes a text
// address.
void draw_label_column(uint32_t x, uint32_t y, uint32_t team) {
    constexpr uint32_t kTeamRows = 0x0C2DBD1C, kTeamRowBytes = 12;   // the rows of stat_rows.cpp
    constexpr uint32_t kRowLabel = 7;                                 // u8 index into kLabelFrames
    constexpr uint32_t kLabelFrames = 0x0C1931A4;                     // s16 frames
    constexpr uint32_t kCellFrame = 20362, kCellShadow = 20388;
    constexpr uint32_t kLayout = 0x0C1A2A98;
    constexpr uint32_t kLabelWidth = kLayout + 24232;   // u8: width of the label (frame 4038, +4)
    constexpr uint32_t kCharLayout = kLayout + 23646;   // layout entry of frame 3941
    constexpr uint32_t kNameLength = 3, kNameGap = 2;
    constexpr float kCellPixels = 8.0f, kLabelDrop = 2.0f;
    // Six saved registers, pr and 16 bytes of locals: the team, its row offset, the character layout entry and the
    // string at +12 (the first word is reused for the string's terminator address).
    constexpr uint32_t kFrameBytes = 44;
    constexpr uint32_t kTextLocal = 12;
    gfx::vector_unit::require_single_moves("hud_table_draw_label entered with FPSCR.SZ=1");

    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[0], team);
    call_game(kSpriteAlloc, kBackLayer, x, y, kCellFrame);
    call_game(kSpriteAlloc, kShadowLayer, x, y, kCellShadow);
    const uint32_t rowOffset = kTeamRowBytes * load<uint32_t>(frame[0]);
    store<uint32_t>(frame[4], rowOffset);
    const uint32_t labelIndex = load<uint8_t>(kTeamRows + kRowLabel + rowOffset);
    const uint32_t label = call_game<uint32_t>(kSpriteAlloc, kLabelLayer, x + 1, y,
                                               sign_extended_16(load<int16_t>(kLabelFrames + 2 * labelIndex)));
    if (label != 0) {
        store<float>(label + kSpriteY, kCellPixels * static_cast<float>(static_cast<int32_t>(y)) + kLabelDrop);
    }

    uint32_t charX = x + 1 + load<uint8_t>(kLabelWidth) + kNameGap;
    const uint32_t text = frame[kTextLocal];
    store<uint32_t>(frame[0], text + 1);
    store<uint32_t>(frame[8], kCharLayout);
    for (uint32_t i = 0; i < kNameLength; ++i) {
        store<int8_t>(text, load<int8_t>(kTeamRows + load<uint32_t>(frame[4]) + i));
        store<int8_t>(load<uint32_t>(frame[0]), 0);
        if (load<int8_t>(text) == 0) break;
        call_game(kPutChar, charX, y, text);
        charX += LayoutEntry(load<uint32_t>(frame[8])).width();
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0CC9EE, hud_draw_indexed_label, game::hud::draw_indexed_label)
VS2_GAME_FUNCTION(0x0C0CCB44, hud_table_draw_label, game::hud::draw_label_column)
