// The meshes of the game's models in the port's own form, made once from the disc's vertex records: every vertex one
// time, four at a time as the transform loads them, and a list of triangles instead of strips.
#pragma once
#include <cstdint>

#include "frame_builder.h"

namespace vs2::game::gfx {

// One mesh, in one piece of memory: this, its blocks, their triangles, then the vertices.
struct alignas(64) NativeMesh {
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
    uint32_t address = 0;         // in RAM, of the mesh it was made from (0: replaced)
    uint32_t vertexCount = 0;     // 0: a mesh without the usual form
    uint32_t blockCount = 0;
    uint32_t trianglesAt = 0, verticesAt = 0, bytes = 0;   // from the start of this
    // For native_mesh_at: when it was last compared with the game's memory, and which mesh was drawn after it.
    uint32_t load = 0, usesLeft = 0;
    NativeMesh* next = nullptr;

    const Block* blocks() const { return reinterpret_cast<const Block*>(this + 1); }
    const render::MeshTriangle* triangles() const { return reinterpret_cast<const render::MeshTriangle*>(at(trianglesAt)); }
    const Vertices* vertices() const { return reinterpret_cast<const Vertices*>(at(verticesAt)); }

private:
    const uint8_t* at(uint32_t offset) const { return reinterpret_cast<const uint8_t*>(this) + offset; }
};

// The mesh whose 80-byte header is at `address`, or null when it does not have the usual form. It is compared with the
// game's memory, and made again if it differs, after the places that write to meshes say so with the functions below, and
// now and then in any case. VS2_MESH_CHECK=1 compares every time and reports a change nobody announced.
// It stays as it is for the rest of the frame even when the game changes the mesh.
const NativeMesh* native_mesh_at(uint32_t address);
// `bytes` at `address` were written.
void native_meshes_written(uint32_t address, uint32_t bytes);
// A block of models was prepared.
void native_meshes_loaded();

}  // namespace vs2::game::gfx
