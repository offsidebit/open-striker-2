// The match options panel (drawn for match_menu_options_step): a title sprite centred on the 80-unit row, the panel
// cells, a translucent backdrop, the column headings, then five rows 40 pixels apart from y 112. Each row has a label
// (its highlighted version on the selected row) and a value: row 0 four choices with the one in settings byte 19
// highlighted, row 1 a two-sprite label chosen by bit 5 of settings byte 21, row 2 three choices laid out right to
// left from x 584 with the one in settings byte 18 highlighted, row 3 a right-aligned value from the table indexed by
// settings byte 0, row 4 a sprite pair chosen by the screen-mode byte (no separator after it).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "gfx/sprite_layout.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kPlacePanelCells = 0x0C0ECB9C;      // hud_place_panel_cells(count)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;      // hud_draw_sprite_alpha(sprite, x, y, sx, sy, z, alpha)
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;       // hud_draw_unit_sprite(sprite, x, y, z)
constexpr uint32_t kDrawSpriteScaled = 0x0C0ED124;     // hud_draw_sprite_scaled(sprite, x, y, z, alpha)
constexpr uint32_t kDrawKindSprite21826 = 0x0C10E06E;  // hud_draw_kind_sprite_21826(kind, y, value); reads r13

constexpr uint32_t kTitleWidth = kSpriteLayouts + 22090;        // width byte of layout entry 3681 (+4)
constexpr uint32_t kValueGapLayout = kSpriteLayouts + 22140;    // layout entry 3690; its width byte (+4) is read
constexpr uint32_t kScreenMode = 0x0C2DB4A0;                    // signed byte
constexpr uint32_t kSettings = 0x0C2DB4B4;                      // saved configuration bytes
constexpr uint32_t kRowLabels = 0x0C1A0234, kRowLabelsSelected = 0x0C1A023E;            // s16[5] each
constexpr uint32_t kRow0Choices = 0x0C1A0248, kRow0ChoicesSelected = 0x0C1A0250;        // s16[4] each
constexpr uint32_t kRow2Choices = 0x0C1A0258, kRow2ChoicesSelected = 0x0C1A025E;        // s16[3] each
constexpr uint32_t kRow3Values = 0x0C1A0264;                                            // s16, by settings byte 0
constexpr uint32_t kFrameMask = 0xBFFF;          // bit 14 of a sprite id is not part of its frame number

constexpr uint32_t kRowLoop = 0x0C10F69A, kRow0Loop = 0x0C10F7E2, kRow2Loop = 0x0C10F898;
constexpr uint32_t kFrameBytes = 72;             // r8..r13, fr12..fr15, pr and 28 bytes of locals

constexpr float kUnit = 0x1p+3f;                 // 8 (0x41000000)
constexpr float kDepth = 0x1.0385c4p-9f;         // 0.0019799997 (0x3B01C2E2)
constexpr float kBackdropDepth = 0x1.057d14p-9f; // 0.0019949996 (0x3B02BE8A)
constexpr float kBackdropAlpha = 0x1.999998p-3f; // 0.19999999 (0x3E4CCCCC)
constexpr float kOne = 0x1p+0f;                  // 1 (fldi1)
constexpr float kTitleY = 0x1.8p+4f;             // 24 (0x41C00000)
constexpr float kBackdropWidth = 0x1.44p+6f;     // 81 (0x42A20000)
constexpr float kBackdropHeight = 0x1.e8p+5f;    // 61 (0x42740000)
constexpr float kHeadingY = 0x1.a8p+8f;          // 424 (0x43D40000)
constexpr float kFirstRowY = 0x1.cp+6f;          // 112 (0x42E00000)
constexpr float kRowStep = 0x1.4p+5f;            // 40 (0x42200000)
constexpr float kLabelX = 0x1p+5f;               // 32 (0x42000000)
constexpr float kSeparatorX = 0x1.8p+4f;         // 24 (0x41C00000)
constexpr float kSeparatorDrop = 0x1p+4f;        // 16 (0x41800000)
constexpr float kSeparatorWidth = 0x1.18p+6f;    // 70 (0x428C0000)
constexpr float kRow0X = 0x1.2p+8f;              // 288 (0x43900000)
constexpr float kRightEdge = 0x1.24p+9f;         // 584 (0x44120000)

// The layout table's width byte of the frame of `sprite` (bit 14 dropped).
uint32_t frame_width(uint32_t sprite) {
    return load<uint8_t>(sprite_layout((sprite & 0xFFFF) & kFrameMask) + 4);
}

// A signed halfword from a sprite id table, as the original's mov.w loads it.
uint32_t table_sprite(uint32_t table, uint32_t index) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(table + 2 * index)));
}

void draw_scaled(uint32_t sprite, float x, float y) { call_game(kDrawSpriteScaled, sprite, x, y, kDepth, kOne); }

}  // namespace

// hud_draw_panel_cells(selectedRow): see the file comment. selectedRow 4 also draws the headings 20113 and 20114.
void draw_panel_cells(uint32_t selectedRow) {
    const SavedCalleeSavedFloats savedFloats;
    const GuestFrame frame(kFrameBytes);   // frame[k] = r15 after the original's prologue + k
    store<uint32_t>(frame[4], selectedRow);

    // Title: x = ((80 - width) / 2, halved toward zero) * 8.
    int32_t column = 80 - static_cast<int32_t>(load<uint8_t>(kTitleWidth));
    column = (column + (column < 0 ? 1 : 0)) >> 1;
    call_game(kDrawUnitSprite, 20065u, static_cast<float>(column) * kUnit, kTitleY, kDepth);
    call_game(kPlacePanelCells, 4u);
    const float minusOne = -kOne;
    call_game(kDrawSpriteAlpha, 17864u, minusOne, minusOne, kBackdropWidth, kBackdropHeight, kBackdropDepth,
              kBackdropAlpha);

    if (selectedRow == 4) {
        call_game(kDrawUnitSprite, 20113u, 0x1.bp+8f /* 432 = 0x43D80000 */, kHeadingY, kDepth);
        call_game(kDrawUnitSprite, 20114u, 0x1.c8p+8f /* 456 = 0x43E40000 */, kHeadingY, kDepth);
    }
    call_game(kDrawUnitSprite, 20111u, 0x1.fp+8f /* 496 = 0x43F80000 */, kHeadingY, kDepth);
    call_game(kDrawUnitSprite, 20115u, 0x1.04p+9f /* 520 = 0x44020000 */, kHeadingY, kDepth);
    store<uint32_t>(frame[24], kValueGapLayout);

    float y = kFirstRowY;
    for (int32_t row = 0; row < 5; ++row, y = y + kRowStep) {
        if (row != 0) loop_back_edge(kRowLoop);
        const uint32_t r = static_cast<uint32_t>(row);

        // The row's label.
        store<float>(frame[20], kOne);
        draw_scaled(table_sprite(selectedRow == r ? kRowLabelsSelected : kRowLabels, r), kLabelX, y);
        if (row != 4) {
            const float separatorY = y + kSeparatorDrop;
            call_game(kDrawSpriteAlpha, 20081u, kSeparatorX, separatorY, kSeparatorWidth, kOne, kDepth,
                      load<float>(frame[20]));
        } else {
            const uint32_t sprite = static_cast<int8_t>(load<uint8_t>(kScreenMode)) == row ? 17888u : 17875u;
            draw_scaled(sprite, kLabelX, y);
            const uint32_t height = load<uint8_t>(sprite_layout((sprite & 0xFFFF) & kFrameMask) + 5);
            const float drop = kUnit * static_cast<float>(static_cast<int32_t>(height));
            draw_scaled(sprite - 1, kLabelX, drop + y);
        }

        // The row's value.
        switch (row) {
            case 0: {
                store<float>(frame[8], kRow0X);
                for (uint32_t i = 0; i < 4; ++i) {
                    if (i != 0) loop_back_edge(kRow0Loop);
                    const uint32_t table = i == load<uint8_t>(kSettings + 19) ? kRow0ChoicesSelected : kRow0Choices;
                    store<uint16_t>(frame[16], static_cast<uint16_t>(load<int16_t>(table + 2 * i)));
                    const uint32_t sprite = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(frame[16])));
                    draw_scaled(sprite, load<float>(frame[8]), y);
                    const uint32_t width = frame_width(load<uint16_t>(frame[16])) + 1;
                    const float step = kUnit * static_cast<float>(static_cast<int32_t>(width));
                    store<float>(frame[8], step + load<float>(frame[8]));
                }
                break;
            }
            case 1: {
                const int32_t kind = (load<uint8_t>(kSettings + 21) & 32) == 0 ? 3 : 2;
                // The original holds hud_draw_sprite_scaled's address in r13 here; the callee reads r13.
                const LentRegister heldR13(13, kDrawSpriteScaled);
                call_game(kDrawKindSprite21826, kind, y, kOne);
                break;
            }
            case 2: {
                const int32_t choice = static_cast<int8_t>(load<uint8_t>(kSettings + 18));
                store<float>(frame[12], kRightEdge);
                for (int32_t i = 2; i >= 0; --i) {
                    if (i != 2) loop_back_edge(kRow2Loop);
                    const uint32_t index = static_cast<uint32_t>(i);
                    const uint32_t sprite = table_sprite(choice == i ? kRow2ChoicesSelected : kRow2Choices, index);
                    const uint32_t width = frame_width(sprite) + 1;
                    const float step = static_cast<float>(static_cast<int32_t>(width)) * kUnit;
                    const float x = load<float>(frame[12]) - step;
                    store<float>(frame[12], x);
                    draw_scaled(sprite, x, y);
                }
                break;
            }
            case 3: {
                const uint32_t label = selectedRow == r ? 20105u : 19989u;
                const float labelStep = static_cast<float>(static_cast<int32_t>(frame_width(label))) * kUnit;
                const float labelX = -labelStep + kRightEdge;
                store<float>(frame[0], labelX);
                draw_scaled(label, labelX, y);

                const uint32_t setting = load<uint8_t>(kSettings);
                const uint32_t value = table_sprite(kRow3Values, setting);
                const uint32_t valueWidth = frame_width(value) + 1;
                const float valueStep = static_cast<float>(static_cast<int32_t>(valueWidth)) * kUnit;
                store<float>(frame[0], load<float>(frame[0]) - valueStep);
                switch (setting) {
                    case 0: store<float>(frame[0], load<float>(frame[0]) + kUnit); break;
                    case 1:
                    case 3: store<float>(frame[0], load<float>(frame[0]) + 0x1.4p+2f /* 5 = 0x40A00000 */); break;
                    case 4: store<float>(frame[0], load<float>(frame[0]) + 0x1.8p+1f /* 3 = 0x40400000 */); break;
                    default: break;   // 2 and others: no nudge
                }
                draw_scaled(value, load<float>(frame[0]), y);

                const uint32_t unit = selectedRow == r ? 20104u : 19988u;
                const uint32_t unitWidth = frame_width(unit) + load<uint8_t>(load<uint32_t>(frame[24]) + 4) + 2;
                const float unitStep = static_cast<float>(static_cast<int32_t>(unitWidth)) * kUnit;
                const float unitX = -unitStep + kRightEdge;
                draw_scaled(unit, unitX, y);
                break;
            }
            default: break;
        }
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C10F5E4, hud_draw_panel_cells, game::hud::draw_panel_cells)
