// The two-choice prompt of the save screens: a dialog panel over the dimmed screen with the two choices as setting
// row entries, and the two choice buttons below it with the cursor on the chosen one (0C349F21: the left choice).
// Positions are in 8-pixel grid cells, centred on an 80-cell row from the sprite layouts' widths and heights.
#include <cstdint>

#include "abi.h"
#include "gfx/sprite_layout.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kLayerScale = 0x0C122638;        // sprite_layer_get_scale(layer) -> float depth
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(asset, x, y, sx, sy, depth, alpha)
constexpr uint32_t kDrawRowEntry = 0x0C0ECC18;      // hud_draw_setting_row_entry(unused, column, row, x, y, depth)
constexpr uint32_t kDrawPanel = 0x0C0ED2E0;  // hud_draw_bordered_panel(centre, edge, border, x, y, w, h, alpha, z)
constexpr uint32_t kDrawChoiceDialog = 0x0C1191E4;  // save_draw_choice_dialog()

constexpr uint32_t kLeftChosen = 0x0C349F21;  // s8: non-zero while the left choice is chosen

// Sprite layout entries (gfx/sprite_layout.h): +4 width, +5 height, in cells.
constexpr uint32_t kLayoutWidth = 4, kLayoutHeight = 5;
constexpr uint32_t kPromptLayout = sprite_layout(3080);  // the prompt text (sprite 19464)
constexpr uint32_t kTitleLayout = sprite_layout(1505);  // the title line above it (sprite 17889)
constexpr uint32_t kChoiceLayout = sprite_layout(1504);  // one choice entry

constexpr float kCell = 8.0f;
constexpr int32_t kRowCells = 80, kScreenRows = 57;

int32_t layout_byte(uint32_t entry, uint32_t field) { return load<uint8_t>(entry + field); }

// The prompt's top row: the prompt and the title line centred on the 57-row screen, two rows up (halved toward
// zero, as the original's addc/shar does).
int32_t prompt_row() {
    return (kScreenRows - layout_byte(kPromptLayout, kLayoutHeight) - layout_byte(kTitleLayout, kLayoutHeight)) / 2 - 2;
}

// The prompt's left column: its width centred on the row, one cell left.
int32_t prompt_column() { return (kRowCells - layout_byte(kPromptLayout, kLayoutWidth)) / 2 - 1; }

float layer_depth() { return call_game<float>(kLayerScale, 0u); }

}  // namespace

// save_draw_choice_dialog @0C1191E4: the two choice entries (column 0 and 1, each in its chosen or plain row) one
// cell below the prompt, the screen dimmed by sprite 17856 stretched 82 x 62 at half opacity, the prompt bar
// (17880, as wide as the prompt), and - a tail jump - the bordered panel 17857/17868 around prompt and title. Each
// sprite's depth is the layer depth times a factor, read again for each one.
void draw_choice_dialog() {
    constexpr float kHalf = 0.5f, kDouble = 2.0f, kLeftShift = -1.0f, kEntryDrop = 24.0f;
    constexpr float kDimDepth = 0x1.333332p-1f;  // 0.59999996 (0x3F199999)
    constexpr float kPanelDepth = 0x1.bd70a2p-1f;  // 0.86999995 (0x3F5EB851)
    constexpr float kPanelAlpha = 0x1.ccccccp-1f;  // 0.9 (0x3F666666)
    constexpr float kPanelBorder = 0x1.999998p+0f;  // 1.5999999 (0x3FCCCCCC)
    constexpr float kDimX = -1.0f, kDimY = 0.0f, kDimWidth = 82.0f, kDimHeight = 62.0f;
    constexpr uint32_t kDim = 17856, kBar = 17880, kPanelCentre = 17857, kPanelEdge = 17868;
    constexpr float kPanelExtraRows = 3.0f, kPanelExtraColumns = 2.0f;

    float depth, panelX, panelY, panelWidth, panelHeight;
    {
        GuestFrame frame(68);  // r8..r13, fr12..fr15, pr and 24 bytes of locals
        const bool leftChosen = load<int8_t>(kLeftChosen) != 0;
        const int32_t promptHeight = layout_byte(kPromptLayout, kLayoutHeight);
        const int32_t promptWidth = layout_byte(kPromptLayout, kLayoutWidth);
        const float choiceWidth = static_cast<float>(layout_byte(kChoiceLayout, kLayoutWidth));
        // The prompt's last line; the choice entries go three cells below it, the bar one cell.
        const float promptBase =
            kCell * static_cast<float>(prompt_row()) + static_cast<float>(promptHeight - 1) * kCell;
        // The two entries, each twice the entry layout's width, centred on the row, one cell left.
        const float choiceColumn = (-(choiceWidth * kDouble) + static_cast<float>(kRowCells)) / kDouble + kLeftShift;

        depth = layer_depth() * kHalf;
        call_game(kDrawRowEntry, 0u, 0u, leftChosen ? 1u : 0u, choiceColumn * kCell, promptBase + kEntryDrop, depth);
        depth = layer_depth() * kHalf;
        call_game(kDrawRowEntry, 0u, 1u, leftChosen ? 0u : 1u, kCell * choiceColumn + (choiceWidth + kDouble) * kCell,
                  promptBase + kEntryDrop, depth);

        depth = layer_depth() * kDimDepth;
        call_game(kDrawSpriteAlpha, kDim, kDimX, kDimY, kDimWidth, kDimHeight, depth, kHalf);

        depth = layer_depth() * kHalf;
        call_game(kDrawSpriteAlpha, kBar, kCell * static_cast<float>(prompt_column()) + kCell, promptBase + kCell,
                  static_cast<float>(promptWidth), 1.0f, depth, 1.0f);

        depth = layer_depth() * kPanelDepth;
        const int32_t titleHeight = layout_byte(kTitleLayout, kLayoutHeight);
        panelHeight = (static_cast<float>(promptHeight + titleHeight) + kPanelExtraRows) * kCell;
        panelWidth = (static_cast<float>(promptWidth) + kPanelExtraColumns) * kCell;
        panelX = static_cast<float>(prompt_column()) * kCell;
        panelY = static_cast<float>(prompt_row()) * kCell;
    }
    tail_call_game(kDrawPanel, kPanelCentre, kPanelEdge, kPanelBorder, panelX, panelY, panelWidth, panelHeight,
                   kPanelAlpha, depth);
}

// save_draw_choice_buttons @0C11B152: mode 2 draws the choice dialog and the prompt text (19464) on it, mode 3 the
// two choice buttons - label, upper and lower frame at x 248/240 and 360/344 - fading in while 0C349F19 is set (the
// opacity is the byte 0C349F1A / 10), then the three cursor pieces on the chosen button. Other modes draw nothing.
void draw_choice_buttons(uint32_t mode) {
    constexpr uint8_t kDialogMode = 2, kButtonsMode = 3;
    constexpr uint32_t kFading = 0x0C349F19;  // s8
    constexpr uint32_t kFadeLevel = 0x0C349F1A;  // u8: tenths of full opacity
    constexpr float kFadeSteps = 10.0f;
    constexpr uint32_t kPrompt = 19464;
    constexpr float kPromptDepth = 0.5f;
    constexpr float kButtonDepth = 0x1.999998p-2f;  // 0.39999998 (0x3ECCCCCC)
    constexpr float kCursorDepth = 0x1.666666p-2f;  // 0.35 (0x3EB33333)
    constexpr float kLabelY = 280.0f, kLowerY = 296.0f;
    constexpr float kLeftLabelX = 248.0f, kLeftFrameX = 240.0f, kRightLabelX = 360.0f, kRightFrameX = 344.0f;
    constexpr uint32_t kLeftLabel = 17876, kRightLabel = 17870, kUpperFrame = 17875, kLowerFrame = 17874;
    constexpr uint32_t kLeftCursor = 17889, kRightCursor = 17881, kCursorUpper = 17888, kCursorLower = 17887;

    GuestFrame frame(32);  // r12, r13, fr12..fr15, pr and 4 bytes of locals
    const uint8_t which = static_cast<uint8_t>(mode);
    if (which == kDialogMode) {
        call_game(kDrawChoiceDialog);
        const float depth = layer_depth() * kPromptDepth;
        const float x = kCell * static_cast<float>(prompt_column()) + kCell;
        const float y = kCell * static_cast<float>(prompt_row()) + kCell;
        call_game(kDrawSpriteAlpha, kPrompt, x, y, 1.0f, 1.0f, depth, 1.0f);
    } else if (which == kButtonsMode) {
        const float alpha =
            load<int8_t>(kFading) != 0 ? static_cast<float>(load<uint8_t>(kFadeLevel)) / kFadeSteps : 1.0f;
        const auto draw = [alpha](uint32_t asset, float x, float y, float factor) {
            const float depth = layer_depth() * factor;
            call_game(kDrawSpriteAlpha, asset, x, y, 1.0f, 1.0f, depth, alpha);
        };
        draw(kLeftLabel, kLeftLabelX, kLabelY, kButtonDepth);
        draw(kUpperFrame, kLeftFrameX, kLabelY, kButtonDepth);
        draw(kLowerFrame, kLeftFrameX, kLowerY, kButtonDepth);
        draw(kRightLabel, kRightLabelX, kLabelY, kButtonDepth);
        draw(kUpperFrame, kRightFrameX, kLabelY, kButtonDepth);
        draw(kLowerFrame, kRightFrameX, kLowerY, kButtonDepth);
        if (load<int8_t>(kLeftChosen) != 0) {
            draw(kLeftCursor, kLeftLabelX, kLabelY, kCursorDepth);
            draw(kCursorUpper, kLeftFrameX, kLabelY, kCursorDepth);
            draw(kCursorLower, kLeftFrameX, kLowerY, kCursorDepth);
        } else {
            draw(kRightCursor, kRightLabelX, kLabelY, kCursorDepth);
            draw(kCursorUpper, kRightFrameX, kLabelY, kCursorDepth);
            draw(kCursorLower, kRightFrameX, kLowerY, kCursorDepth);
        }
    }
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C1191E4, save_draw_choice_dialog, game::save::draw_choice_dialog)
VS2_GAME_FUNCTION(0x0C11B152, save_draw_choice_buttons, game::save::draw_choice_buttons)
