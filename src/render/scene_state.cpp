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

void scene_set_background(uint32_t contextKey, const uint32_t* polygon) {
    // The polygon's ISP word says whether its vertices carry texture coordinates (and of which size); the colour is
    // the first vertex's, after its position (three words) and the three words of the polygon header.
    const uint32_t isp = polygon[0];
    const bool textured = isp & (1u << 25), packedUv = isp & (1u << 22);
    const uint32_t colourWord = 6 + (textured ? (packedUv ? 1 : 2) : 0);
    scene().backgroundColour[(contextKey >> 20) & 15] = polygon[colourWord];
}

}  // namespace vs2::render
