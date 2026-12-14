// The display (see display.h): the match HUD's move to the wide edges under --hud-edges.
#include "display.h"

#include <cstdint>

namespace vs2 {
extern uint64_t g_frames;   // frames shown (src/hw/holly.cpp)
}  // namespace vs2

namespace vs2::game {
namespace {

constexpr uint64_t kNever = ~0ull;
uint64_t g_matchHudFrame = kNever;   // the last frame hud_draw_main ran in

// Sprites centred left of this, or right of the mirrored bound, belong to a side of the screen; those ending above
// the top band's bound or starting below the bottom band's are in the HUD's bands.
constexpr float kLeftPart = 240.0f, kRightPart = kScreenWidth - kLeftPart;
constexpr float kTopBand = 96.0f, kBottomBand = 400.0f;

}  // namespace

void note_match_hud_pass() { g_matchHudFrame = g_frames; }

float hud_edge_shift(float x, float y, float width, float height) {
    if (!g_hudEdges || !display_is_wide() || g_matchHudFrame == kNever) return 0.0f;
    // The sprite layers are drawn in the frame of the HUD pass or right after it.
    if (g_frames != g_matchHudFrame && g_frames != g_matchHudFrame + 1) return 0.0f;
    if (x < 0.0f || x + width > kScreenWidth || y < 0.0f || y + height > kScreenHeight) return 0.0f;   // backdrops
    if (y + height > kTopBand && y < kBottomBand) return 0.0f;
    const float centreX = x + width * 0.5f;
    if (centreX < kLeftPart) return -display_margin();
    if (centreX > kRightPart) return display_margin();
    return 0.0f;
}

}  // namespace vs2::game
