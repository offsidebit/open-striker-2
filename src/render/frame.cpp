#include "frame.h"

#include <algorithm>

namespace vs2::render {

void sort_translucent(Frame& frame) {
    struct Triangle {
        float depth;     // the nearest vertex's 1/w
        uint32_t first;  // where its three indices are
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
            const uint32_t* corner = &frame.indices[draw.first + t];
            const float a = frame.vertices[corner[0]].z, b = frame.vertices[corner[1]].z,
                        c = frame.vertices[corner[2]].z;
            triangles.push_back({std::max(a, std::max(b, c)), draw.first + t, d});
        }
    }
    if (triangles.empty()) return;
    std::stable_sort(triangles.begin(), triangles.end(),
                     [](const Triangle& a, const Triangle& b) { return a.depth < b.depth; });

    // The sorted triangles are appended as new indices; consecutive ones with the same material share a draw.
    original.swap(frame.draws);
    frame.draws.assign(kept.begin(), kept.end());
    size_t end = frame.indices.size();
    frame.indices.resize(end + triangles.size() * 3);
    uint32_t* const indices = frame.indices.data();
    for (const Triangle& t : triangles) {
        const Material& material = original[t.draw].material;
        if (frame.draws.empty() || frame.draws.back().pass != Pass::Translucent ||
            frame.draws.back().material != material)
            frame.draws.push_back({material, Pass::Translucent, static_cast<uint32_t>(end), 0});
        for (uint32_t k = 0; k < 3; ++k) indices[end++] = indices[t.first + k];
        frame.draws.back().count += 3;
    }
}

}  // namespace vs2::render
