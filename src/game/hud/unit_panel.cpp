// The bordered panel with four unit sprites in a row that the pad and menu setting screens draw: the panel is sized
// from the layout entry 9042 of the layout table 0C1A2A98 and centred on the 80-unit row (8 pixels a unit), and
// sprites 17891..17894 follow each other, each placed after the width of the one before.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kLayouts = 0x0C1A2A98;           // 6-byte layout entries: +4 width, +5 height (units)
constexpr uint32_t kPanelEntry = 9042;
constexpr uint32_t kSecondWidth = 9052, kThirdWidth = 9058;   // width bytes of the second and third sprites
constexpr uint32_t kDrawBorderedPanel = 0x0C0ED2E0;
// hud_draw_bordered_panel(corner, edge, scale, x, y, width, height, alpha, depth)
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;    // hud_draw_unit_sprite(frame, x, y, depth)
constexpr uint32_t kPanelCorner = 17857, kPanelEdge = 17868;
constexpr uint32_t kFirstSprite = 17891;

constexpr float kUnit = 0x1.0p+3f;                  // 8
constexpr float kScreenWidth = 0x1.4p+8f;           // 320
constexpr float kPanelY = 0x1.8p+7f;                // 192
constexpr float kPanelScale = 0x1.999998p+0f;       // 1.5999999 (0x3FCCCCCC)
constexpr float kPanelAlpha = 0x1.ccccccp-1f;       // 0.9 (0x3F666666)
constexpr float kPanelDepth = 0x1.3e8eacp-11f;      // 0x3A1F4756
constexpr float kSpriteDepth = 0x1.344802p-11f;     // 0x3A1A2401
constexpr float kSpriteInset = 0x1.0p+4f;           // 16

// (x + (x < 0)) >> 1: halving rounded toward zero, as the original's cmp/gt, addc, shar.
int32_t half_toward_zero(int32_t value) { return (value + (value < 0 ? 1 : 0)) >> 1; }

}  // namespace

// hud_draw_bordered_unit_panel: the panel at x = (40 - (4 * width + 2) / 2) * 8, y 192, width (320 - x) * 2 and
// height 8 * height, then the four sprites from x + 16, each 8 * width (of the panel entry, then of the second and
// third sprites' entries) further right. The callee-saved fr12..fr15 it uses are restored.
void draw_bordered_unit_panel() {
    const SavedCalleeSavedFloats savedFloats;
    GuestFrame frame(36);   // r11..r13, fr12..fr15, pr and the first sprite's frame number at frame[0]
    const uint32_t entry = kLayouts + kPanelEntry;
    store<uint16_t>(frame[0], static_cast<uint16_t>(kFirstSprite));
    const int32_t column = 40 - half_toward_zero(static_cast<int32_t>(load<uint8_t>(entry + 4)) * 4 + 2);
    const uint32_t height = load<uint8_t>(entry + 5);
    float x = static_cast<float>(column) * kUnit;
    const float panelHeight = static_cast<float>(static_cast<int32_t>(height)) * kUnit;
    const float two = 1.0f + 1.0f;
    const float right = kScreenWidth - x;
    call_game(kDrawBorderedPanel, kPanelCorner, kPanelEdge, kPanelScale, x, kPanelY, right * two, panelHeight,
              kPanelAlpha, kPanelDepth);

    x += kSpriteInset;
    call_game(kDrawUnitSprite, static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(frame[0]))), x, kPanelY,
              kSpriteDepth);
    const uint32_t widths[] = {entry + 4, kLayouts + kSecondWidth, kLayouts + kThirdWidth};
    for (uint32_t i = 0; i < 3; ++i) {
        const float width = static_cast<float>(static_cast<int32_t>(load<uint8_t>(widths[i])));
        const float product = kUnit * width;
        x = product + x;
        call_game(kDrawUnitSprite, kFirstSprite + 1 + i, x, kPanelY, kSpriteDepth);
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C114058, hud_draw_bordered_unit_panel, game::hud::draw_bordered_unit_panel)
