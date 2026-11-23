#include "scene_state.h"

namespace vs2::render {

SceneState& scene() {
    static SceneState state;
    return state;
}

void scene_note_register_write(uint32_t offset, uint32_t value) {
    constexpr uint32_t kShadowScale = 0x74, kFeedConfig = 0x98, kFogColourTable = 0xB0, kFogColourVertex = 0xB4,
                       kFogDensity = 0xB8, kAlphaReference = 0x11C, kFogTable = 0x200, kFogTableEntries = 128;
    SceneState& state = scene();
    switch (offset) {
        case kShadowScale: state.shadowScale = value; return;
        case kFeedConfig: state.feedConfig = value; return;
        case kFogColourTable: state.fogColourTable = value; return;
        case kFogColourVertex: state.fogColourVertex = value; return;
        case kFogDensity: state.fogDensity = value; return;
        case kAlphaReference: state.alphaReference = value; return;
        default: break;
    }
    if (offset >= kFogTable && offset < kFogTable + 4 * kFogTableEntries && (offset & 3) == 0)
        state.fogTable[(offset - kFogTable) >> 2] = value;
}

}  // namespace vs2::render
