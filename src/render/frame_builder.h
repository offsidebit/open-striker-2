// Builds a render::Frame from the way the game describes geometry: polygons (a material and how to assemble
// them) followed by triangle strips, screen-space sprites, and shadow-volume triangles.
#pragma once
#include <vector>

#include "frame.h"

namespace vs2::render {

// Back-face culling by the sign of a triangle's screen-space area (strips alternate their winding, which the
// builder accounts for).
enum class Cull : uint8_t { None, NegativeArea, PositiveArea };

struct Polygon {
    Material material;
    Pass pass = Pass::Opaque;
    bool drawn = true;      // false: the geometry is consumed but not drawn (lists the renderer does not show)
    Cull cull = Cull::None;
    bool gouraud = true;    // false: each triangle takes the colours of its last vertex
};

// A triangle of a mesh whose vertices are in the frame. Every other triangle of a strip is `odd`: wound the other way.
struct MeshTriangle {
    uint16_t corner[3];
    uint16_t odd;
};

class FrameBuilder {
public:
    explicit FrameBuilder(Frame& frame) : frame_(frame) {}

    // Forgets the open strip and starts over with `polygon` (the frame itself is left alone).
    void reset(const Polygon& polygon) {
        if (stripLength_ != 0) frame_.vertices.resize(stripFirst_);
        stripLength_ = 0;
        set_polygon(polygon);
    }

    // Starts a new polygon: the open strip is finished first, with the polygon it was started under.
    void begin_polygon(const Polygon& polygon) {
        finish_strip();
        set_polygon(polygon);
    }
    // Room for `count` more vertices in the open strip (at the end of the frame's vertices), for the caller to fill
    // in before the next call.
    Vertex* strip_space(size_t count) {
        if (stripLength_ == 0) stripFirst_ = static_cast<uint32_t>(frame_.vertices.size());
        stripLength_ += static_cast<uint32_t>(count);
        frame_.vertices.resize(frame_.vertices.size() + count);
        return frame_.vertices.data() + frame_.vertices.size() - count;
    }
    // Adds a vertex to the open strip; `last` ends the strip.
    void strip_vertex(const Vertex& vertex, bool last) {
        *strip_space(1) = vertex;
        if (last) finish_strip();
    }
    // A screen-space quad with corners in order A, B, C, D (D opposite B), drawn with the current polygon.
    void sprite(Vertex corners[4]);
    // --gpu-transform: a mesh block drawn from its cached buffer with the current polygon, in submission order.
    void gpu_draw(GpuDraw draw) {
        finish_strip();
        if (!polygon_.drawn) return;
        draw.cull = static_cast<uint8_t>(polygon_.cull);
        frame_.draws.push_back({polygon_.material, polygon_.pass, 0, 0, static_cast<int32_t>(frame_.gpuDraws.size())});
        frame_.gpuDraws.push_back(draw);
        draw_ = kNoDraw;
    }
    // One triangle of a shadow volume.
    void shadow_triangle(const Vertex triangle[3]);
    // Finishes the open strip (its last vertex, the end of a list, or before the frame is drawn): its triangles go
    // to the frame with the current polygon.
    void finish_strip();

    // Meshes: room for `count` vertices at the end of the frame, for the caller to fill in, and then their triangles, in
    // one or more polygons. Returns the position of the first vertex. No strip may be open.
    uint32_t mesh_vertices(uint32_t count) {
        const size_t first = frame_.vertices.size();
        frame_.vertices.resize(first + count);
        return static_cast<uint32_t>(first);
    }
    bool strip_open() const { return stripLength_ != 0; }
    // Whether the current polygon shows its vertices' offset colours: added after texturing, or as the fog factor.
    bool uses_offset() const { return polygon_.material.offsetColour || polygon_.material.fog == Fog::PerVertex; }
    // Triangles between the vertices from `first` on, drawn with the current polygon. `nearest` is the largest 1/w among
    // them. (Offset colours the polygon does not show must be 0.)
    void mesh_triangles(uint32_t first, const MeshTriangle* triangles, uint32_t count, float nearest);

private:
    static constexpr uint32_t kNoDraw = 0xFFFFFFFF;

    void set_polygon(const Polygon& polygon) {
        polygon_ = polygon;
        draw_ = kNoDraw;
    }
    // The draw the current polygon's triangles go to: the last one when the material is the same, or a new one.
    Draw& current_draw();
    bool share_flat_colours(uint32_t count);
    void emit_flat_strip(uint32_t count);
    void emit_shared_strip(uint32_t count);

    Frame& frame_;
    Polygon polygon_;
    uint32_t stripFirst_ = 0, stripLength_ = 0;   // the open strip: the last vertices of the frame
    uint32_t draw_ = kNoDraw;                     // index of the draw found for the current polygon
};

}  // namespace vs2::render
