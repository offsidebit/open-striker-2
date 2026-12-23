// One frame for the native renderer: screen-space triangles grouped into draws that share a material, the shadow
// volumes, and the per-frame settings. Nothing here knows about the Dreamcast's graphics hardware: whoever builds
// a frame describes what to draw in these terms, and render::draw_frame (gl_renderer.cpp) draws it.
#pragma once
#include <cstdint>
#include <memory>
#include <new>
#include <utility>
#include <vector>

namespace vs2::render {

// A vertex in the game's 640 x 480 screen space. `z` is 1/w (larger is nearer); u, v are already divided by w
// the way perspective-correct interpolation expects. Colours are RGBA bytes: `base` is the shaded colour, `offset`
// the specular colour added after texturing (its alpha carries the per-vertex fog factor).
struct Vertex {
    float x, y, z, u, v;
    uint8_t base[4], offset[4];
    float fullScreen2d = 0;   // 1 on a full-screen 2D layer that widescreen stretches across the frame
};

// The three passes, drawn in this order; within a pass, draws keep their order.
enum class Pass : uint8_t { Opaque, PunchThrough, Translucent };

enum class Compare : uint8_t { Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always };

// Blend factors of the translucent pass. "Other colour" is the destination colour for the source factor and the
// source colour for the destination factor.
enum class BlendFactor : uint8_t {
    Zero,
    One,
    OtherColour,
    OneMinusOtherColour,
    SourceAlpha,
    OneMinusSourceAlpha,
    DestinationAlpha,
    OneMinusDestinationAlpha
};

// How the texture colour combines with the vertex colour.
enum class TextureShading : uint8_t { Decal, Modulate, DecalAlpha, ModulateAlpha };

enum class Fog : uint8_t {
    Table,        // look the fog factor up in FrameSetup::fogTable by depth
    PerVertex,    // the offset colour's alpha is the fog factor
    None,
    TableAsAlpha  // the polygon is the fog colour, with the table factor as its alpha
};

enum class Wrap : uint8_t { Clamp, Mirror, Repeat };

// Which texture to sample: its control word and size bits, resolved by the texture cache.
struct TextureKey {
    uint32_t control = 0;
    uint8_t sizeBits = 0;
    bool operator==(const TextureKey& o) const { return control == o.control && sizeBits == o.sizeBits; }
};

struct Material {
    Compare depthCompare = Compare::GreaterEqual;
    bool depthWrite = true;           // the translucent pass never writes depth
    bool shadowReceiver = false;      // darkened inside shadow volumes (opaque and punch-through passes)
    BlendFactor source = BlendFactor::One, destination = BlendFactor::Zero;   // translucent pass only
    bool useVertexAlpha = false;
    Fog fog = Fog::None;
    bool textured = false;
    TextureShading shading = TextureShading::Decal;
    bool ignoreTextureAlpha = false;
    bool offsetColour = false;        // add Vertex::offset after texturing
    bool filtered = false;
    Wrap wrapU = Wrap::Repeat, wrapV = Wrap::Repeat;
    TextureKey texture;

    bool operator==(const Material& o) const {
        return depthCompare == o.depthCompare && depthWrite == o.depthWrite && shadowReceiver == o.shadowReceiver &&
               source == o.source && destination == o.destination && useVertexAlpha == o.useVertexAlpha &&
               fog == o.fog && textured == o.textured && shading == o.shading &&
               ignoreTextureAlpha == o.ignoreTextureAlpha && offsetColour == o.offsetColour && filtered == o.filtered &&
               wrapU == o.wrapU && wrapV == o.wrapV && texture == o.texture;
    }
    bool operator!=(const Material& o) const { return !(*this == o); }
};

// --gpu-transform (gpu_models.h): a block of a model mesh drawn from its cached vertex buffer, transformed and lit
// in the vertex shader the way the model drawer does it on the CPU.
struct GpuDraw {
    uint32_t mesh = 0;               // gpu_models.h mesh id
    float matrix[16] = {};           // XMTRX as the drawer reads it: t = M * (x, y, z, 1); t = (w, sx, sy, depth)
    float light[4] = {};             // intensity = light.w + max(0, dot(light.xyz, (n1, n2, n0)))
    bool lit = false;                // false: constant intensity 1
    float face[4] = {}, faceOffset[4] = {};   // the polygon's face colours (ARGB as given), from the decoder
    bool uniformFace = true;
    uint8_t cull = 0;                // render::Cull of the polygon
};

// `count` entries from `first` in Frame::indices: count / 3 triangles. `gpu` >= 0: the draw is
// Frame::gpuDraws[gpu] instead (first and count unused).
struct Draw {
    Material material;
    Pass pass;
    uint32_t first, count;
    int32_t gpu = -1;
};

struct FrameSetup {
    uint8_t clearColour[4] = {0, 0, 0, 255};
    uint8_t fogTable[128][2] = {};     // pairs (factor at the start, factor at the end) of each depth step
    float fogDensity = 1.0f;
    float fogColourTable[3] = {}, fogColourVertex[3] = {};
    float alphaReference = 0.0f;       // punch-through pass: fragments below it are discarded
    uint8_t shadowShade = 128;         // colour scale applied inside shadow volumes
    bool sortTranslucent = true;       // order translucent triangles back to front before drawing
};

// A vector whose resize leaves new elements uninitialised: the frame is written straight after it grows.
template <typename T>
struct UninitializedAllocator : std::allocator<T> {
    template <typename U>
    struct rebind {
        using other = UninitializedAllocator<U>;
    };
    template <typename U>
    void construct(U* p) {
        ::new (static_cast<void*>(p)) U;
    }
    template <typename U, typename... Args>
    void construct(U* p, Args&&... args) {
        ::new (static_cast<void*>(p)) U(std::forward<Args>(args)...);
    }
};
template <typename T>
using FrameVector = std::vector<T, UninitializedAllocator<T>>;

struct Frame {
    FrameSetup setup;
    FrameVector<Vertex> vertices;
    FrameVector<uint32_t> indices;       // triangles, as indices into `vertices`: a strip's triangles share its vertices
    std::vector<Draw> draws;
    std::vector<Vertex> shadowVolumes;   // closed volumes as triangles; only their positions matter
    std::vector<GpuDraw> gpuDraws;       // --gpu-transform

    void clear() {
        vertices.clear();
        indices.clear();
        draws.clear();
        shadowVolumes.clear();
        gpuDraws.clear();
    }
};

// Reorders the translucent pass back to front: triangles by their nearest vertex, farthest first; equal depths
// keep their submission order.
void sort_translucent(Frame& frame);

}  // namespace vs2::render
