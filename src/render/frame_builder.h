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

class FrameBuilder {
public:
    explicit FrameBuilder(Frame& frame) : frame_(frame) {}

    // Forgets the open strip and starts over with `polygon` (the frame itself is left alone).
    void reset(const Polygon& polygon) {
        strip_.clear();
        polygon_ = polygon;
    }

    // Starts a new polygon: the open strip is finished first, with the polygon it was started under.
    void begin_polygon(const Polygon& polygon);
    // Adds a vertex to the open strip; `last` ends the strip.
    void strip_vertex(const Vertex& vertex, bool last) {
        strip_.push_back(vertex);
        if (last) emit_strip(strip_);
    }
    // A screen-space quad with corners in order A, B, C, D (D opposite B), drawn with the current polygon.
    void sprite(Vertex corners[4]);
    // --gpu-transform: a mesh block drawn from its cached buffer with the current polygon, in submission order.
    void gpu_draw(GpuDraw draw) {
        emit_strip(strip_);
        if (!polygon_.drawn) return;
        draw.cull = static_cast<uint8_t>(polygon_.cull);
        frame_.draws.push_back({polygon_.material, polygon_.pass, 0, 0, static_cast<int32_t>(frame_.gpuDraws.size())});
        frame_.gpuDraws.push_back(draw);
    }
    // One triangle of a shadow volume.
    void shadow_triangle(const Vertex triangle[3]);
    // Finishes the open strip (end of a list, or before the frame is drawn).
    void finish_strip();
    bool strip_open() const { return !strip_.empty(); }

private:
    // Triangulates `strip` into the frame with the current polygon and empties it.
    void emit_strip(std::vector<Vertex>& strip);

    Frame& frame_;
    Polygon polygon_;
    std::vector<Vertex> strip_;
};

}  // namespace vs2::render
