// One frame for the native renderer: screen-space triangles grouped into draws that share a material, the shadow
// volumes, and the per-frame settings. Nothing here knows about the Dreamcast's graphics hardware: whoever builds
// a frame describes what to draw in these terms, and render::draw_frame (gl_renderer.cpp) draws it.
#pragma once
#include <cstdint>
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

// `count` vertices from `first` in Frame::vertices: count / 3 triangles.
struct Draw {
    Material material;
    Pass pass;
    uint32_t first, count;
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

struct Frame {
    FrameSetup setup;
    std::vector<Vertex> vertices;
    std::vector<Draw> draws;
    std::vector<Vertex> shadowVolumes;   // closed volumes as triangles; only their positions matter

    void clear() {
        vertices.clear();
        draws.clear();
        shadowVolumes.clear();
    }
};

// Reorders the translucent pass back to front: triangles by their nearest vertex, farthest first; equal depths
// keep their submission order.
void sort_translucent(Frame& frame);

}  // namespace vs2::render
