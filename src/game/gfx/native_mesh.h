// The meshes of the game's models in the port's own form, made once from the disc's vertex records: every vertex one
// time, four at a time as the transform loads them, and a list of triangles instead of strips.
#pragma once
#include <cstdint>
#include <vector>

#include "frame_builder.h"

namespace vs2::game::gfx {

struct NativeMesh {
    // Four vertices; the last group repeats the mesh's last vertex.
    struct alignas(16) Vertices {
        float x[4], y[4], z[4], n0[4], n1[4], n2[4], u[4], v[4];
    };
    // A block of strips (or of separate triangles), with its own culling and shading.
    struct Block {
        uint32_t begin, end;      // where its vertex records are, in bytes from the start of the mesh's body
        uint32_t records;         // vertices as the game sends them, repeated ones included
        uint32_t firstTriangle, triangles;
        uint16_t last, beforeLast;   // its last two records' vertices (the same one twice when it has only one)
    };
    uint32_t vertexCount = 0;
    std::vector<Vertices> vertices;
    std::vector<Block> blocks;
    std::vector<render::MeshTriangle> triangles;
};

// The mesh whose 80-byte header is at `address`, or null when it does not have the usual form. It is compared with the
// game's memory, and made again if it differs, after the places that write to meshes say so with the functions below, and
// now and then in any case. VS2_MESH_CHECK=1 compares every time and reports a change nobody announced.
const NativeMesh* native_mesh_at(uint32_t address);
// `bytes` at `address` were written: vertices, or data from the disc.
void native_meshes_written(uint32_t address, uint32_t bytes);
// A block of models was loaded or prepared.
void native_meshes_loaded();

}  // namespace vs2::game::gfx
