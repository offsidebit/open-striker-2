// A bordered panel with a small sprite on it, drawn at a horizontal position that moves 32 units per step.
#include "abi.h"
#include "guest.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kDrawBorderedPanel = 0x0C0ED2E0;   // hud_draw_bordered_panel(centre, edge, border, x, y, w, h, a, z)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;     // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)

constexpr uint32_t kPanelEdgeSprite = 17858;          // the centre sprite is the one before it
constexpr uint32_t kPanelCentreSprite = 17857;
constexpr uint32_t kMarkerSprite = 21721;
constexpr float kStepWidth = 32.0f;
constexpr float kPanelBorder = 4.0f;
constexpr float kPanelOffsetX = 88.0f, kPanelY = 96.0f, kPanelWidth = 464.0f, kPanelHeight = 296.0f;
constexpr float kPanelAlpha = 0x1.666666p-1f;         // 0.7 (0x3F333333)
constexpr float kPanelDepth = 0x1.02ddfcp-9f;         // 0.001975 (0x3B016EFE)
constexpr float kMarkerOffsetX = 292.0f, kMarkerY = 261.0f;
constexpr float kMarkerDepth = 0x1.023638p-9f;        // 0.00197 (0x3B011B1C)
constexpr float kMarkerScale = 1.0f, kMarkerAlpha = 1.0f;
constexpr uint32_t kFrameBytes = 12;                  // saved fr14, fr15 and the return address

}  // namespace

// competition_draw_selection_panel @0C08796C(step): the panel at x = 88 + 32 * step, then - as a tail call - the marker sprite at
// x = 292 + 32 * step on top of it.
void draw_selection_panel(int32_t step) {
    const float left = static_cast<float>(step) * kStepWidth;
    {
        const SavedCalleeSavedFloats savedFloats;
        const GuestFrame frame(kFrameBytes);
        call_game<void>(kDrawBorderedPanel, kPanelCentreSprite, kPanelEdgeSprite, kPanelBorder, left + kPanelOffsetX,
                        kPanelY, kPanelWidth, kPanelHeight, kPanelAlpha, kPanelDepth);
    }
    tail_call_game<void>(kDrawSpriteAlpha, kMarkerSprite, left + kMarkerOffsetX, kMarkerY, kMarkerScale, kMarkerScale,
                         kMarkerDepth, kMarkerAlpha);
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C08796C, competition_draw_selection_panel, game::competition::draw_selection_panel)