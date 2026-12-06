// Render-state presets of the graphics library: 20-byte entries at 0C129E50 whose five words are copied into the
// current vertex context (the word at 0C1BEB80 points at it) before its polygon header is re-packed.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kCurrentContext = 0x0C1BEB80;   // word: the vertex context the strip drawers use
constexpr uint32_t kPresets = 0x0C129E50;          // 20-byte entries
constexpr uint32_t kPresetBytes = 20;
constexpr uint32_t kLastPreset = 0x0C1AC0FC;       // copy of the five words of the preset applied last
constexpr uint32_t kChangeMask = 0x00600608;       // fields to re-pack (pvr_pack_polygon_header's mask at +0)
constexpr uint32_t kPackHeader = 0x0C04EA00;       // pvr_pack_polygon_header(context) -> 0
// Where each preset word goes in the context.
constexpr uint32_t kTargets[5] = {8, 12, 32, 68, 64};

}  // namespace

// gfx_apply_polygon_preset_from_table @0C0259A0: sets the current context's change mask to 0x00600608, copies the
// five words of preset `preset` into its fields +8, +12, +32, +68 and +64 and into 0C1AC0FC, and tail-calls
// pvr_pack_polygon_header on the context.
int32_t apply_polygon_preset(uint32_t preset) {
    {
        GuestFrame frame(12);   // r13, r14 and one word
        const uint32_t entry = kPresets + preset * kPresetBytes;
        store<uint32_t>(load<uint32_t>(kCurrentContext), kChangeMask);
        store<uint32_t>(frame[0], entry + 8);
        for (uint32_t i = 0; i < 5; ++i)
            store<uint32_t>(load<uint32_t>(kCurrentContext) + kTargets[i], load<uint32_t>(entry + 4 * i));
        for (uint32_t i = 0; i < 5; ++i) store<uint32_t>(kLastPreset + 4 * i, load<uint32_t>(entry + 4 * i));
    }
    return tail_call_game<int32_t>(kPackHeader, load<uint32_t>(kCurrentContext));
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0259A0, gfx_apply_polygon_preset_from_table, game::gfx::apply_polygon_preset)
