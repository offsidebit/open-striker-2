#include "frame.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace vs2::render {

void sort_translucent(Frame& frame) {
    struct Triangle {
        uint32_t depth;  // the nearest vertex's 1/w, as a number that orders the same way (see below)
        uint32_t first;  // where its three indices are
        uint32_t draw;   // the draw it came from
    };
    // Scratch kept between frames (drawing is single-threaded): sorting allocates nothing once warm.
    static std::vector<Triangle> triangles, sorted;
    static std::vector<Draw> kept, original;
    triangles.clear();
    kept.clear();
    // A float's bits compare as its value does once negative numbers are inverted and the sign bit flipped.
    const auto order_of = [](float depth) {
        const float positiveZero = depth + 0.0f;
        uint32_t bits;
        std::memcpy(&bits, &positiveZero, 4);
        return (bits & 0x80000000u) ? ~bits : bits | 0x80000000u;
    };
    // Counts of each digit of the keys, for the sort: 11, 11 and 10 bits.
    constexpr uint32_t kDigits = 3, kDigitBits = 11, kBuckets = 1u << kDigitBits;
    static uint32_t counts[kDigits][kBuckets];
    std::memset(counts, 0, sizeof counts);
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
            const uint32_t depth = order_of(std::max(a, std::max(b, c)));
            triangles.push_back({depth, draw.first + t, d});
            for (uint32_t k = 0; k < kDigits; ++k) ++counts[k][(depth >> (k * kDigitBits)) & (kBuckets - 1)];
        }
    }
    if (triangles.empty()) return;
    // Radix sort, least significant digit first: stable, like the submission order of equal depths requires.
    sorted.resize(triangles.size());
    for (uint32_t k = 0; k < kDigits; ++k) {
        uint32_t* const count = counts[k];
        const auto digit = [k](const Triangle& t) { return (t.depth >> (k * kDigitBits)) & (kBuckets - 1); };
        if (count[digit(triangles[0])] == triangles.size()) continue;   // the same digit everywhere
        uint32_t position = 0;
        for (uint32_t b = 0; b < kBuckets; ++b) position += std::exchange(count[b], position);
        for (const Triangle& t : triangles) sorted[count[digit(t)]++] = t;
        triangles.swap(sorted);
    }

    // The sorted triangles are appended as new indices; consecutive ones with the same material share a draw.
    original.swap(frame.draws);
    frame.draws.assign(kept.begin(), kept.end());
    size_t end = frame.indices.size();
    frame.indices.resize(end + triangles.size() * 3);
    uint32_t* const indices = frame.indices.data();
    uint32_t previousDraw = ~0u;
    for (const Triangle& t : triangles) {
        const Material& material = original[t.draw].material;
        if (t.draw == previousDraw) {
            // The draw it goes to is the last one.
        } else if (frame.draws.empty() || frame.draws.back().pass != Pass::Translucent ||
            frame.draws.back().material != material)
            frame.draws.push_back({material, Pass::Translucent, static_cast<uint32_t>(end), 0});
        previousDraw = t.draw;
        for (uint32_t k = 0; k < 3; ++k) indices[end++] = indices[t.first + k];
        frame.draws.back().count += 3;
    }
}

}  // namespace vs2::render
