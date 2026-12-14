#include "frame.h"

#include <algorithm>

namespace vs2::render {

void sort_translucent(Frame& frame) {
    struct Triangle {
        float depth;     // the nearest vertex's 1/w
        uint32_t first;  // index of its first vertex
        uint32_t draw;   // the draw it came from
    };
    // Scratch kept between frames (drawing is single-threaded): sorting allocates nothing once warm.
    static std::vector<Triangle> triangles;
    static std::vector<Draw> kept, original;
    triangles.clear();
    kept.clear();
    for (uint32_t d = 0; d < frame.draws.size(); ++d) {
        const Draw& draw = frame.draws[d];
        if (draw.pass != Pass::Translucent) {
            kept.push_back(draw);
            continue;
        }
        for (uint32_t t = 0; t < draw.count; t += 3) {
            const Vertex* v = &frame.vertices[draw.first + t];
            triangles.push_back({std::max(v[0].z, std::max(v[1].z, v[2].z)), draw.first + t, d});
        }
    }
    if (triangles.empty()) return;
    std::stable_sort(triangles.begin(), triangles.end(),
                     [](const Triangle& a, const Triangle& b) { return a.depth < b.depth; });

    // The sorted triangles are appended as new vertices; consecutive ones with the same material share a draw.
    original.swap(frame.draws);
    frame.draws.assign(kept.begin(), kept.end());
    frame.vertices.reserve(frame.vertices.size() + triangles.size() * 3);
    for (const Triangle& t : triangles) {
        const Material& material = original[t.draw].material;
        if (frame.draws.empty() || frame.draws.back().pass != Pass::Translucent ||
            frame.draws.back().material != material)
            frame.draws.push_back({material, Pass::Translucent, static_cast<uint32_t>(frame.vertices.size()), 0});
        const Vertex triangle[3] = {frame.vertices[t.first], frame.vertices[t.first + 1], frame.vertices[t.first + 2]};
        frame.vertices.insert(frame.vertices.end(), triangle, triangle + 3);
        frame.draws.back().count += 3;
    }
}

}  // namespace vs2::render
