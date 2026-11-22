// The fog settings of the render state, rebuilt from its scale pair: the density word (later sent to the PVR's
// FOG_DENSITY register) and the 129-entry fog table (sent through kmSetFogTable) that gfx_apply_dirty_render_state
// flushes when bit 0 of the state's flags is set.
#include <cstdint>

#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kDirtyFog = 0x01;
constexpr float kDensityForZeroScale = 600.0f;
constexpr float kMinDensity = 0.5f;
constexpr uint32_t kRampEntries = 128;   // the last of the 129 entries is set apart
constexpr float kRampSteps = 128.0f;

float clamp_unit(float value) {
    if (0.0f > value) return 0.0f;
    if (value > 1.0f) return 1.0f;
    return value;
}

}  // namespace

// The scale pair (+40, +44) reads as (fog scale, base level). The density is (1 - base) / scale (600 for a zero
// scale), at least 0.5. With a positive scale the table falls from 1 to the base level: entry i is
// base + (1 - base) * (128 - i) / 128, clamped to [0, 1], and the last entry is the base level (0 when negative);
// otherwise every entry, the last included, is the clamped base level. Finally marks the fog dirty.
void update_fog_table() {
    const RenderState state(RenderState::kAddress);
    const float scale = state.scale_first();
    const float base = state.scale_second();
    const float range = 1.0f - base;

    state.set_fog_density(scale == 0.0f ? kDensityForZeroScale : range / scale);
    if (kMinDensity > state.fog_density()) state.set_fog_density(kMinDensity);

    if (scale > 0.0f) {
        float steps = kRampSteps;
        for (uint32_t entry = 0; entry < kRampEntries; ++entry) {
            state.set_fog_table_entry(entry, clamp_unit(steps * range / kRampSteps + base));
            steps -= 1.0f;
        }
        state.set_fog_table_entry(kRampEntries, 0.0f > base ? 0.0f : base);
    } else {
        const float level = clamp_unit(base);
        for (uint32_t entry = 0; entry < RenderState::kFogTableEntries; ++entry) {
            state.set_fog_table_entry(entry, level);
        }
    }
    state.set_flags(state.flags() | kDirtyFog);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C114C50, gfx_update_fog_table, game::gfx::update_fog_table)
