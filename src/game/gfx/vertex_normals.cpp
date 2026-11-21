// Vertex normals of a two-row strip of 33 vertices (24-byte records: position xyz at +0, normal xyz at +12, rows
// 792 bytes apart): each normal is the cross product of the edges to two neighbours, normalised by the game's
// in-place normalise (0C02A390, fsrra-based).
#include <cstdint>

#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kNormalise = 0x0C02A390;   // normalises the three floats at its argument in place
constexpr uint32_t kVertexBytes = NormalVertex::kBytes;
constexpr uint32_t kRowBytes = 792;           // 33 vertices
constexpr uint32_t kLastColumn = 32;

struct Vector3 {
    float x, y, z;
};

// Position of `to` minus position of `from`, component by component.
Vector3 edge(uint32_t from, uint32_t to) {
    const Float3 a(from), b(to);
    return {b.x() - a.x(), b.y() - a.y(), b.z() - a.z()};
}

// Stores a x b (each component as the original's fmac: one product added to the negated other) as the normal of
// `vertex` (z first, as the original) and normalises it.
void store_normal(uint32_t vertex, uint32_t first, uint32_t second) {
    const Vector3 a = edge(vertex, first), b = edge(vertex, second);
    const float x = a.y * b.z + -(a.z * b.y);
    const float y = a.z * b.x + -(a.x * b.z);
    const float z = a.x * b.y + -(a.y * b.x);
    const Float3 normal(NormalVertex(vertex).normal());
    normal.set_z(z);
    normal.set_y(y);
    normal.set_x(x);
    call_game(kNormalise, normal.address());
}

}  // namespace

// Row 0 uses the edges to the next vertex and to the one below, row 1 the edges to the one above and to the next;
// the last column uses the previous vertex instead of the next one.
void strip_compute_normals(uint32_t strip) {
    constexpr uint32_t kFrameBytes = 56;   // six saved registers, pr and 28 bytes of edge vectors
    GuestFrame frame(kFrameBytes);
    const uint32_t row0_last = strip + kLastColumn * kVertexBytes;
    const uint32_t row1 = strip + kRowBytes;
    const uint32_t row1_last = row1 + kLastColumn * kVertexBytes;

    uint32_t vertex = strip;
    do {
        store_normal(vertex, vertex + kVertexBytes, vertex + kRowBytes);
        vertex += kVertexBytes;
    } while (vertex < row0_last);

    vertex = row1;
    uint32_t above = strip;
    do {
        store_normal(vertex, above, vertex + kVertexBytes);
        vertex += kVertexBytes;
        above += kVertexBytes;
    } while (vertex < row1_last);

    store_normal(row0_last, row1_last, row0_last - kVertexBytes);
    store_normal(row1_last, row1_last - kVertexBytes, row0_last);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0CC0E4, goal_net_compute_normals, game::gfx::strip_compute_normals)
