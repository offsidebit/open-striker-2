// The TA display list of a frame, converted to GPU triangles (display_list.cpp)
// and drawn by the OpenGL renderer (gl_renderer.cpp).
#pragma once
#include <cstdint>
#include <vector>

namespace vs2 {

struct GVert {
    float x, y, z, u, v;
    uint8_t base[4], offs[4];
    float overlay2d = 0;
};
struct Batch {
    uint32_t isp, tsp, tcw;
    int list;
    uint32_t first, count;
    bool shadow = false;
};

extern std::vector<GVert> g_verts;      // all triangles of the frame, by batch
extern std::vector<Batch> g_batches;    // in submission order, one per polygon header
extern std::vector<GVert> g_modTris;    // opaque modifier-volume (shadow) triangles

// Parses the TA command stream of one frame into g_verts / g_batches / g_modTris.
void parse_ta(const std::vector<uint8_t>& stream);
// The PVR's auto-sort: translucent triangles back to front by depth.
void sort_translucent();

inline void unpack_argb(uint32_t c, uint8_t out[4]) {   // -> RGBA
    out[0] = (c >> 16) & 0xFF;
    out[1] = (c >> 8) & 0xFF;
    out[2] = c & 0xFF;
    out[3] = c >> 24;
}

}  // namespace vs2
