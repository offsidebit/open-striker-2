// Opt-in rendering quality beyond --scale / --msaa / anisotropic filtering (quality.cpp). Every option defaults to
// off, and off leaves the renderer's output exactly as it was.
//
//   --ssaa N          supersampling: the frame is drawn at N x N times the render size (on top of MSAA) and box-
//                     filtered down, which also smooths what MSAA cannot: alpha-tested edges, texture shimmer, thin
//                     lines and sub-pixel detail.
//   --alpha-coverage  alpha-tested (punch-through) polygons use alpha-to-coverage with a sharpened alpha: their cut-
//                     out edges (crowd, nets, hair, foliage) are anti-aliased by MSAA instead of stair-stepped.
//   --alpha-mips      mipmaps weighted by alpha: transparent texels no longer bleed their (often black) colour into
//                     the smaller levels, so distant cut-out and translucent textures keep their colour.
//   --tex-upscale N   textures upscaled N times once, in the background (texture_upscale.h).
//   --quality high    --msaa 4, --alpha-coverage, --alpha-mips, --tex-upscale 2 and anisotropic filtering. Not --ssaa,
//                     which costs about 4x the GPU time.
#pragma once
#include <cstdint>
#include <vector>

#include "gl.h"

namespace vs2 {
extern int g_ssaa;               // supersampling factor per axis; 1 = off
extern bool g_alphaToCoverage;   // --alpha-coverage (needs MSAA)
extern bool g_alphaMips;         // --alpha-mips
extern bool g_hudEdges;          // --hud-edges (used by the game, src/game/display.h)
}  // namespace vs2

namespace vs2::render {

// The supersampled target (when g_ssaa > 1): a single-sampled colour texture with depth/stencil of the drawing size.
void supersample_init(int drawW, int drawH);
void supersample_resize(int drawW, int drawH);
GLuint supersample_framebuffer();   // 0 when supersampling is off
// Box-filters the supersampled image (drawW x drawH) down into `destination` (outW x outH, drawW = outW * g_ssaa).
void supersample_resolve(GLuint destination, int outW, int outH);

// Uploads the mip chain of `rgba` (w x h) to levels 1.. of the bound GL_TEXTURE_2D, averaging colour weighted by
// alpha (level 0 is already there). Stops at `levels`.
void upload_alpha_weighted_mips(const std::vector<uint32_t>& rgba, int w, int h, int levels);

}  // namespace vs2::render
