// STARTRENDER: the frame the game asked the PowerVR to render, handed to the native renderer. The frame of the
// TA context for the parameter base was built as its parameters arrived (ta_decoder.cpp); the frame settings are
// read here from the PVR registers and the background plane in texture memory.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "dc.h"
#include "registers.h"
#include "frame_hash.h"
#include "renderer.h"
#include "scene_state.h"
#include "ta.h"
#include "ta_decoder.h"

namespace vs2 {

uint64_t g_renderUs = 0;   // diagnostics: host time spent converting + drawing frames

namespace {

// VS2_CHECK_SCENE=1: report when the native scene state differs from the registers (a write that did not go through
// pvr_write_reg).
void checkScene(const render::SceneState& scene, uint32_t paramBase) {
    static const bool on = std::getenv("VS2_CHECK_SCENE") != nullptr;
    if (!on) return;
    bool bad =
        scene.shadowScale != pvr_reg(reg::kPvrShadowScale) || scene.feedConfig != pvr_reg(reg::kPvrIspFeedConfig) ||
        scene.fogColourTable != pvr_reg(reg::kPvrFogColorRam) ||
        scene.fogColourVertex != pvr_reg(reg::kPvrFogColorVertex) || scene.fogDensity != pvr_reg(reg::kPvrFogDensity) ||
        scene.alphaReference != pvr_reg(reg::kPvrPunchThroughRef);
    for (int i = 0; i < 128; ++i) bad |= scene.fogTable[i] != pvr_reg(reg::kPvrFogTable + i * 4);
    {   // the background colour as the hardware finds it: through ISP_BACKGND_T, in texture memory
        const uint32_t tag = pvr_reg(reg::kPvrIspBackground);
        const uint32_t address = (paramBase & 0xF00000) + ((tag >> 3) & 0x1FFFFF) * 4;
        uint32_t isp, colour;
        std::memcpy(&isp, g_vram + vram32_to_64(address), 4);
        const bool textured = isp & (1u << 25), uv16 = isp & (1u << 22);
        std::memcpy(&colour, g_vram + vram32_to_64(address + 24 + (textured ? (uv16 ? 4 : 8) : 0)), 4);
        bad |= colour != scene.backgroundColour[(ta_context_key(paramBase) >> 20) & 15];
    }
    static bool reported = false;
    if (bad && !reported) {
        reported = true;
        std::fprintf(stderr, "[scene] native scene state differs from the registers\n");
    }
}

render::FrameSetup frame_setup(uint32_t paramBase) {
    render::FrameSetup setup;
    const render::SceneState& scene = render::scene();
    unpack_argb(scene.backgroundColour[(ta_context_key(paramBase) >> 20) & 15], setup.clearColour);
    for (int i = 0; i < 128; ++i) {
        setup.fogTable[i][0] = (scene.fogTable[i] >> 8) & 0xFF;
        setup.fogTable[i][1] = scene.fogTable[i] & 0xFF;
    }
    setup.fogDensity =
        (float)(((scene.fogDensity >> 8) & 0xFF) / 128.0 * std::ldexp(1.0, (int8_t)(scene.fogDensity & 0xFF)));
    for (int k = 0; k < 3; ++k) {
        setup.fogColourTable[k] = ((scene.fogColourTable >> (16 - 8 * k)) & 0xFF) / 255.f;
        setup.fogColourVertex[k] = ((scene.fogColourVertex >> (16 - 8 * k)) & 0xFF) / 255.f;
    }
    setup.alphaReference = (scene.alphaReference & 0xFF) / 255.0f;
    setup.shadowShade = (scene.shadowScale & 0x100) ? (uint8_t)(scene.shadowScale & 0xFF) : 128;
    setup.sortTranslucent = !(scene.feedConfig & 1);   // presort bit clear: the chip sorts
    checkScene(scene, paramBase);
    return setup;
}

}  // namespace

void state_hash_frame();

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
                         (unsigned long long)renders++, ta_context_key(paramBase), frame->indices.size(),
                         frame->draws.size(), frame->shadowVolumes.size(),
                         (unsigned long long)render::hash_frame(*frame));
        }
        if (std::FILE* f = frame_dump_file()) {   // all of them, or with VS2_FRAME_DUMP_AT=<n> the n-th (as [framehash] counts)
            static const char* const only = std::getenv("VS2_FRAME_DUMP_AT");
            static long long renders = 0;
            if (!only || std::atoll(only) == renders) {
                render::dump_frame(*frame, f);
                std::fflush(f);
            }
            ++renders;
        }
        state_hash_frame();   // VS2_STATE_HASH (state_hash.cpp)
        // Sorting appends the reordered translucent triangles; the context's frame is put back afterwards, since
        // the game may render the same context again.
        const size_t indices = frame->indices.size();
        static std::vector<render::Draw> draws;   // the unsorted draws while sorted ones are drawn (storage reused)
        if (frame->setup.sortTranslucent) {
            draws.assign(frame->draws.begin(), frame->draws.end());
            render::sort_translucent(*frame);
        }
        if (render::g_drawEnabled) render::draw_frame(*frame);
        if (frame->setup.sortTranslucent) {
            frame->indices.resize(indices);
            frame->draws.swap(draws);
        }
    }
    g_renderUs +=
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
}

}  // namespace vs2
