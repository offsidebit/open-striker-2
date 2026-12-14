// The display the game's 640x480 screen is shown on. Normally 4:3; with --widescreen the screen is wider (Hor+):
// the game keeps its vertical field of view and its 4:3 centre, and projects, culls and draws the extra width.
// Game code asks for the display here instead of assuming 640 units.
#pragma once

namespace vs2 {
extern bool g_widescreen;   // --widescreen (src/hw/boot.cpp)
extern float g_wideVisW;    // visible width in game units under --widescreen (853.3 for 16:9)
extern bool g_hudEdges;     // --hud-edges (src/render/quality.cpp)
}  // namespace vs2

namespace vs2::game {

constexpr float kScreenWidth = 640.0f, kScreenHeight = 480.0f;

inline bool display_is_wide() { return vs2::g_widescreen; }
// Visible width in game units, and how much wider than the 4:3 screen it is.
inline float display_width() { return vs2::g_widescreen ? vs2::g_wideVisW : kScreenWidth; }
inline double display_widening() { return static_cast<double>(display_width()) / 640.0; }   // in double: the projection is exact to the bit
// Game units visible left of the 4:3 screen (and right of it): the viewport starts at minus this.
inline float display_margin() { return (display_width() - kScreenWidth) * 0.5f; }
// "Is it on screen?" tests compare a projected |x| with the half-width of the screen (320 in 4:3). The wide
// display's half-width plus a margin so a player whose centre is just outside the frame (body already visible)
// does not pop in.
inline float screen_half_width() {
    return vs2::g_widescreen ? 320.0f * vs2::g_wideVisW / 640.0f + 96.0f : 320.0f;   // float arithmetic in this order
}

// --hud-edges (with --widescreen): the match HUD's corner elements (the two score panels at the top, the tactics
// bars at the bottom) move out to the edges of the wide display instead of staying in the centred 4:3 layout.
// hud_draw_main reports each frame it draws the match; for a 2D layer sprite drawn in such a frame, at (x, y) and
// `width` x `height` screen units of the 4:3 screen, hud_edge_shift gives its move: a sprite in the top or bottom
// band of the screen and in its left (right) part goes left (right) by the display margin. The centre (clock,
// radar) and the middle band (banners, menus, pause) stay as laid out, so nothing made of several sprites splits.
void note_match_hud_pass();
float hud_edge_shift(float x, float y, float width, float height);

}  // namespace vs2::game
