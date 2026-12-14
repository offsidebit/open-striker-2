// --tex-upscale N (2..4): every texture is upscaled N times on the CPU once, when it is decoded for the GPU, so the
// renderer samples N times the texels (sharper close-ups and hoardings, smooth cut-out and HUD edges at high render
// resolutions). Off by default (N = 1), which leaves the textures exactly as decoded.
//
// The algorithm (written for this project):
//  - colour: separable Catmull-Rom (cubic) interpolation of alpha-premultiplied texels (no dark fringes from
//    transparent texels), each output texel clamped to the range of the 2 x 2 source texels around it (no ringing
//    or halos);
//  - punch-through textures (alpha only 0 or 255): the interpolated alpha is thresholded at 1/2 again, so cut-out
//    edges follow a smooth curve instead of the source's texel staircase;
//  - flat-colour textures (text, HUD, logos, hoardings: most neighbouring texels equal): where the 2 x 2 source texels
//    differ strongly, the output takes the source texel closest to the interpolated colour, which keeps the colours
//    crisp and makes the edge between two colours a smooth contour (soft gradients keep the interpolated colour);
//  - everything else (photographic textures) keeps the interpolated colour.
// Results are kept in memory by content (up to 96 MB), so a texture made again (a palette switched back) costs a
// lookup.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

namespace vs2 {
extern int g_texUpscale;   // 1 = off
}

namespace vs2::render {

using UpscaledTexels = std::shared_ptr<const std::vector<uint32_t>>;

// The upscaled `px` (`w` x `h` RGBA, alpha in the top byte) when it is ready, and then `w` and `h` become its size.
// Otherwise (null) it is being made by background threads at a lower priority, so the frame never waits: `pending`
// is set to a key (non-zero) to ask texture_upscale_ready about later, and the caller uses `px` meanwhile. Textures
// under 4 texels a side are left alone (pending = 0), and the factor shrinks for large ones so no side passes 1024.
// VS2_TEX_UPSCALE_SYNC=1 makes every texture right away instead (deterministic, for tests and screenshots).
UpscaledTexels texture_upscale(const std::vector<uint32_t>& px, int& w, int& h, uint64_t& pending);
// For a pending key: the upscaled texture (and its size) once it is made, null while it is not; `gone` when it will
// never be (stop asking).
UpscaledTexels texture_upscale_ready(uint64_t key, int& w, int& h, bool& gone);

// VS2_TEX_STATS=1 at exit: textures upscaled, cache hits, CPU time, texels in and out.
struct UpscaleStats {
    uint64_t upscaled = 0, cached = 0, skipped = 0, flat = 0, cutout = 0;
    uint64_t texelsIn = 0, texelsOut = 0;
    double ms = 0.0;
};
UpscaleStats& texture_upscale_stats();

}  // namespace vs2::render
