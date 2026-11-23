#include "frame.h"

#include <algorithm>

namespace vs2::render {

void sort_translucent(Frame& frame) {
    struct Triangle {
        float depth;     // the nearest vertex's 1/w
        uint32_t first;  // index of its first vertex
        uint32_t draw;   // the draw it came from
    };
    std::vector<Triangle> triangles;
    std::vector<Draw> kept;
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
    const std::vector<Draw> original = frame.draws;
    frame.draws = kept;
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
