// --widescreen, data side: values in the game's own data that are patched once
// at boot (see src/port/widescreen.cpp for the code-side overrides).
#include <cstring>
#include "dc.h"

namespace vs2 {

// Applied once at boot: the viewport the engine starts with lives in its data.
void widescreen_boot_patch() {
    if (!g_widescreen) return;
    auto putf = [](uint32_t a, float v) {
        uint32_t u;
        std::memcpy(&u, &v, 4);
        W32(a, u);
    };
    putf(0x8C18A8BC, -(g_wideVisW - 640.0f) * 0.5f);   // viewport x0
    putf(0x8C18A8B4, g_wideVisW);                       // viewport width
    // Game-side "is it on screen?" tests project a point with the camera focal
    // length (320 / tan(fov/2), see camera_set_fov) and compare |x| with the
    // 4:3 half-width 320. Widen the ones that decide whether something is drawn.
    // A margin keeps a player whose centre is just outside the frame (body
    // already visible) from popping in.
    const float halfW = 320.0f * g_wideVisW / 640.0f + 96.0f;
    putf(0x8C0E0C90, halfW);   // player_update_visibility @0C0E0AC8: hide players off screen
    putf(0x8C09097C, halfW);   // 0C09070A: skip a screen-space effect off screen
    putf(0x8C0F9458, halfW);   // stadium_section_visible @0C0F9336: stand sections (bounding spheres)
    putf(0x8C0F97D8, halfW);   // 0C0F96A0: a stadium element tested the same way
    // Not widened: 0C0794AE (0C079664/0C07974C) classifies the camera target as
    // on/near-edge/off screen for the camera smoothing in 0C079968; keeping 4:3
    // there keeps the original camera framing.
    LOGI("widescreen: %.0f-unit wide viewport, horizontal field of view widened", g_wideVisW);
}

}  // namespace vs2
