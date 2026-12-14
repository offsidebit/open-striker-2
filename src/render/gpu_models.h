// --gpu-transform: model meshes drawn from vertex buffers kept on the GPU, transformed and lit by a vertex shader,
// instead of being transformed on the CPU and sent through the tile accelerator as screen-space vertices.
//
// The model drawer (src/game/gfx/model_drawer.cpp, emit_vertices_gpu) hands over a block of a mesh whose vertices
// it would have sent: their model-space records (position, normal, texture coordinates) and how they form strips.
// gpu_mesh_for keeps one copy per distinct block (by address and content) and gives it an id; the drawer then sends
// a render::GpuDraw through the frame decoder (ta_stream_native_gpu_draw), which places it among the other draws of
// the frame with the polygon the block's header opened. The renderer (gl_renderer.cpp) draws it with
// gpu_models_draw. Everything the game can see (list pointers, registers) is advanced exactly as the CPU path does.
// See docs/13-gpu-transform.md.
#pragma once
#include <cstdint>
#include <functional>
#include <vector>

#include "frame.h"

namespace vs2 {
extern bool g_gpuTransform;   // --gpu-transform
}

namespace vs2::render {

// A vertex of a cached mesh: the model drawer's 32-byte record, with the normal in the order the lighting dots it.
struct GpuVertex {
    float x, y, z;
    float n[3];        // n1, n2, n0
    float u, v;        // the record's u and v words as floats (32-bit texture coordinates)
};

// The mesh block made of `vertices`, triangulated from strips: `stripLengths` lists the strips' vertex counts in
// order (an independent triangle is a strip of three). `address` is where the block starts in guest memory; the
// content decides whether a cached block is still the same. Returns its id.
uint32_t gpu_mesh_for(uint32_t address, const std::vector<GpuVertex>& vertices,
                      const std::vector<uint32_t>& stripLengths);

// Draws `frame.draws[first]` and the GPU draws after it with the same material in its pass: one program bind and
// one vertex array, each draw only sets a draw index into the frame's per-draw table. Returns the index of the last
// one drawn. Uses the GL state the renderer has set for the material (depth, blend, stencil, texture, sampler, and
// the uniforms of its program, copied to the transform program when the material or pass changed, or for the
// frame's first GPU run). Restores the program and the vertex array it found.
// `bindTexture` binds a draw's texture and sampler through the renderer's own state cache: a run continues across
// draws that differ only in texture, filtering and wrap.
size_t gpu_models_draw_run(const Frame& frame, size_t first, const std::function<void(const Material&)>& bindTexture);
// Uploads the frame's per-draw data (matrices, lighting) once, before its first GPU draw.
void gpu_models_begin_frame(const Frame& frame);

// VS2_GPU_STATS=1 at exit: blocks drawn, meshes cached, vertices drawn on the GPU, and the blocks and vertices the
// model drawer handed to this path (each frame, drawn or not).
struct GpuModelStats {
    uint64_t runs = 0, uniformCopies = 0, draws = 0, meshes = 0, rebuilt = 0, vertices = 0, blocksTaken = 0, verticesTaken = 0;
};
GpuModelStats& gpu_model_stats();

}  // namespace vs2::render

namespace vs2 {
// The frame decoder side (ta_decoder.cpp): `draw` joins the context that received the last polygon header, with
// that header's face colours.
void ta_stream_native_gpu_draw(render::GpuDraw& draw);
}
