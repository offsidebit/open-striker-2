// STARTRENDER: the frame the game asked the PowerVR to render, handed to the native renderer. The frame of the
// TA context for the parameter base was built as its parameters arrived (ta_decoder.cpp); the frame settings are
// read here from the PVR registers and the background plane in texture memory.
#include <chrono>
#include <cmath>
#include <cstring>

#include "dc.h"
#include "registers.h"
#include "frame_hash.h"
#include "renderer.h"
#include "ta.h"
#include "ta_decoder.h"

namespace vs2 {

uint64_t g_renderUs = 0;   // diagnostics: host time spent converting + drawing frames

namespace {

render::FrameSetup frame_setup(uint32_t paramBase) {
    render::FrameSetup setup;
    // Clear colour: the colour of the background plane's first vertex.
    {
        const uint32_t tag = pvr_reg(reg::kPvrIspBackground);
        const uint32_t address = (paramBase & 0xF00000) + ((tag >> 3) & 0x1FFFFF) * 4;
        uint32_t isp;
        std::memcpy(&isp, g_vram + vram32_to_64(address), 4);
        const bool textured = isp & (1u << 25), uv16 = isp & (1u << 22);
        const uint32_t colourAddress = address + 12 + 12 + (textured ? (uv16 ? 4 : 8) : 0);
        uint32_t colour;
        std::memcpy(&colour, g_vram + vram32_to_64(colourAddress), 4);
        unpack_argb(colour, setup.clearColour);
    }
    for (int i = 0; i < 128; ++i) {
        const uint32_t entry = pvr_reg(reg::kPvrFogTable + i * 4);
        setup.fogTable[i][0] = (entry >> 8) & 0xFF;
        setup.fogTable[i][1] = entry & 0xFF;
    }
    const uint32_t density = pvr_reg(reg::kPvrFogDensity);
    setup.fogDensity = (float)(((density >> 8) & 0xFF) / 128.0 * std::ldexp(1.0, (int8_t)(density & 0xFF)));
    const uint32_t table = pvr_reg(reg::kPvrFogColorRam), vertex = pvr_reg(reg::kPvrFogColorVertex);
    for (int k = 0; k < 3; ++k) {
        setup.fogColourTable[k] = ((table >> (16 - 8 * k)) & 0xFF) / 255.f;
        setup.fogColourVertex[k] = ((vertex >> (16 - 8 * k)) & 0xFF) / 255.f;
    }
    setup.alphaReference = (pvr_reg(reg::kPvrPunchThroughRef) & 0xFF) / 255.0f;
    const uint32_t shadow = pvr_reg(reg::kPvrShadowScale);
    setup.shadowShade = (shadow & 0x100) ? (uint8_t)(shadow & 0xFF) : 128;
    setup.sortTranslucent = !(pvr_reg(reg::kPvrIspFeedConfig) & 1);   // ISP_FEED_CFG presort bit clear: auto-sort
    return setup;
}

}  // namespace

namespace {
// docs/09 stage 0: a bit-exact signature of the frame the decoder produced, so a
// change of producer is either provably neutral or provably not.
bool frame_hash_enabled() {
    static const bool on = std::getenv("VS2_FRAME_HASH") != nullptr;
    return on;
}
std::FILE* frame_dump_file() {
    static std::FILE* f = []() -> std::FILE* {
        const char* p = std::getenv("VS2_FRAME_DUMP");
        return p ? std::fopen(p, "w") : nullptr;
    }();
    return f;
}
}  // namespace

void pvr_start_render() {
    const auto start = std::chrono::steady_clock::now();
    const uint32_t paramBase = pvr_reg(reg::kPvrParamBase);
    if (render::Frame* frame = ta_stream_frame(ta_context_key(paramBase))) {
        frame->setup = frame_setup(paramBase);
        if (frame_hash_enabled()) {
            static uint64_t renders = 0;
            std::fprintf(stderr, "[framehash] %llu ctx=%06x verts=%zu draws=%zu shadows=%zu hash=%016llx\n",
                         (unsigned long long)renders++, ta_context_key(paramBase), frame->vertices.size(),
                         frame->draws.size(), frame->shadowVolumes.size(),
                         (unsigned long long)render::hash_frame(*frame));
        }
        if (std::FILE* f = frame_dump_file()) render::dump_frame(*frame, f);
        // Sorting appends the reordered translucent triangles; the context's frame is put back afterwards, since
        // the game may render the same context again.
        const size_t vertices = frame->vertices.size();
        std::vector<render::Draw> draws;
        if (frame->setup.sortTranslucent) {
            draws = frame->draws;
            render::sort_translucent(*frame);
        }
        if (render::g_drawEnabled) render::draw_frame(*frame);
        if (frame->setup.sortTranslucent) {
            frame->vertices.resize(vertices);
            frame->draws = std::move(draws);
        }
    }
    g_renderUs +=
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
}

}  // namespace vs2
