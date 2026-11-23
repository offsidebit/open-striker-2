// The per-frame state of the scene that is not geometry: fog, the punch-through alpha reference, the shadow shade and
// whether translucent triangles are sorted. The game sets it where it configures the display (pvr_write_reg); the
// renderer reads it when a frame is drawn and never looks at the graphics hardware's registers.
#pragma once
#include <cstdint>

namespace vs2::render {

struct SceneState {
    uint32_t fogTable[128] = {};       // entry i: bits 15..8 the factor at the start of the step, 7..0 at its end
    uint32_t fogDensity = 0;           // bits 15..8 mantissa, 7..0 signed exponent
    uint32_t fogColourTable = 0;       // 0x00RRGGBB, used with the fog table
    uint32_t fogColourVertex = 0;      // 0x00RRGGBB, used with per-vertex fog
    uint32_t alphaReference = 0;       // bits 7..0
    uint32_t shadowScale = 0;          // bit 8: use the scale in bits 7..0 (otherwise 128)
    uint32_t feedConfig = 0;           // bit 0 set: the triangles come presorted
    // The colour the frame of each TA context is cleared to (0xAARRGGBB), by context key (the list memory it is built
    // in, ta_context_key): that of the first vertex of the background polygon the game placed for it.
    uint32_t backgroundColour[16] = {};
};

SceneState& scene();

// A write to the graphics chip's register at `offset` from its base (what pvr_write_reg stores): the registers that
// describe the scene are kept here as well.
void scene_note_register_write(uint32_t offset, uint32_t value);

// The game placed the background polygon for the TA context `contextKey`: `polygon` is its words (the ISP word first).
void scene_set_background(uint32_t contextKey, const uint32_t* polygon);

}  // namespace vs2::render
