#include "frame_hash.h"

#include <cstring>

namespace vs2::render {
namespace {

struct Hasher {
    uint64_t h = 1469598103934665603ull;   // FNV-1a offset basis
    void byte(uint8_t b) {
        h ^= b;
        h *= 1099511628211ull;
    }
    void u8(uint8_t v) { byte(v); }
    void u16(uint16_t v) { byte(v & 0xFF); byte(v >> 8); }
    void u32(uint32_t v) {
        for (int i = 0; i < 4; ++i) byte((v >> (8 * i)) & 0xFF);
    }
    void u64(uint64_t v) {
        for (int i = 0; i < 8; ++i) byte((v >> (8 * i)) & 0xFF);
    }
    void f(float v) {
        uint32_t b;
        std::memcpy(&b, &v, 4);
        u32(b);
    }
    void raw(const void* p, size_t n) {
        const auto* q = static_cast<const uint8_t*>(p);
        for (size_t i = 0; i < n; ++i) byte(q[i]);
    }
};

void hash_setup(Hasher& h, const FrameSetup& s) {
    h.raw(s.clearColour, 4);
    h.raw(s.fogTable, sizeof s.fogTable);
    h.f(s.fogDensity);
    for (int i = 0; i < 3; ++i) h.f(s.fogColourTable[i]);
    for (int i = 0; i < 3; ++i) h.f(s.fogColourVertex[i]);
    h.f(s.alphaReference);
    h.u8(s.shadowShade);
    h.u8(s.sortTranslucent ? 1 : 0);
}

void hash_material(Hasher& h, const Material& m) {
    h.u8(static_cast<uint8_t>(m.depthCompare));
    h.u8(m.depthWrite ? 1 : 0);
    h.u8(m.shadowReceiver ? 1 : 0);
    h.u8(static_cast<uint8_t>(m.source));
    h.u8(static_cast<uint8_t>(m.destination));
    h.u8(m.useVertexAlpha ? 1 : 0);
    h.u8(static_cast<uint8_t>(m.fog));
    h.u8(m.textured ? 1 : 0);
    h.u8(static_cast<uint8_t>(m.shading));
    h.u8(m.ignoreTextureAlpha ? 1 : 0);
    h.u8(m.offsetColour ? 1 : 0);
    h.u8(m.filtered ? 1 : 0);
    h.u8(static_cast<uint8_t>(m.wrapU));
    h.u8(static_cast<uint8_t>(m.wrapV));
    h.u32(m.texture.control);
    h.u8(m.texture.sizeBits);
}

void hash_vertex(Hasher& h, const Vertex& v) {
    h.f(v.x);
    h.f(v.y);
    h.f(v.z);
    h.f(v.u);
    h.f(v.v);
    h.raw(v.base, 4);
    h.raw(v.offset, 4);
    h.f(v.fullScreen2d);
}

}  // namespace

uint64_t hash_frame(const Frame& frame) {
    Hasher h;
    hash_setup(h, frame.setup);
    h.u32(static_cast<uint32_t>(frame.draws.size()));
    for (const Draw& d : frame.draws) {
        hash_material(h, d.material);
        h.u8(static_cast<uint8_t>(d.pass));
        h.u32(d.first);
        h.u32(d.count);
    }
    // The triangles' corners, not the shared vertices: the hash says what is drawn, however it is stored.
    h.u32(static_cast<uint32_t>(frame.indices.size()));
    for (const uint32_t i : frame.indices) hash_vertex(h, frame.vertices[i]);
    h.u32(static_cast<uint32_t>(frame.shadowVolumes.size()));
    for (const Vertex& v : frame.shadowVolumes) hash_vertex(h, v);
    return h.h;
}

void dump_frame(const Frame& frame, std::FILE* out) {
    std::fprintf(out, "setup clear=%02x%02x%02x%02x fogDensity=%08x alpha=%08x shadow=%u sort=%d\n",
                 frame.setup.clearColour[0], frame.setup.clearColour[1], frame.setup.clearColour[2],
                 frame.setup.clearColour[3], [&] { uint32_t b; std::memcpy(&b, &frame.setup.fogDensity, 4); return b; }(),
                 [&] { uint32_t b; std::memcpy(&b, &frame.setup.alphaReference, 4); return b; }(),
                 frame.setup.shadowShade, frame.setup.sortTranslucent ? 1 : 0);
    for (size_t i = 0; i < frame.draws.size(); ++i) {
        const Draw& d = frame.draws[i];
        std::fprintf(out, "draw %zu pass=%u first=%u count=%u depth=%u write=%d shadow=%d blend=%u/%u "
                          "vtxAlpha=%d fog=%u tex=%d shading=%u ignoreA=%d offset=%d filter=%d wrap=%u/%u "
                          "tcw=%08x size=%u\n",
                     i, static_cast<unsigned>(d.pass), d.first, d.count,
                     static_cast<unsigned>(d.material.depthCompare), d.material.depthWrite ? 1 : 0,
                     d.material.shadowReceiver ? 1 : 0, static_cast<unsigned>(d.material.source),
                     static_cast<unsigned>(d.material.destination), d.material.useVertexAlpha ? 1 : 0,
                     static_cast<unsigned>(d.material.fog), d.material.textured ? 1 : 0,
                     static_cast<unsigned>(d.material.shading), d.material.ignoreTextureAlpha ? 1 : 0,
                     d.material.offsetColour ? 1 : 0, d.material.filtered ? 1 : 0,
                     static_cast<unsigned>(d.material.wrapU), static_cast<unsigned>(d.material.wrapV),
                     d.material.texture.control, d.material.texture.sizeBits);
    }
    for (size_t i = 0; i < frame.indices.size(); ++i) {
        const Vertex& v = frame.vertices[frame.indices[i]];
        uint32_t b[5];
        std::memcpy(b, &v.x, 4);
        std::memcpy(b + 1, &v.y, 4);
        std::memcpy(b + 2, &v.z, 4);
        std::memcpy(b + 3, &v.u, 4);
        std::memcpy(b + 4, &v.v, 4);
        std::fprintf(out, "v %zu %08x %08x %08x %08x %08x %02x%02x%02x%02x %02x%02x%02x%02x %d\n", i, b[0], b[1],
                     b[2], b[3], b[4], v.base[0], v.base[1], v.base[2], v.base[3], v.offset[0], v.offset[1],
                     v.offset[2], v.offset[3], v.fullScreen2d != 0 ? 1 : 0);
    }
    for (size_t i = 0; i < frame.shadowVolumes.size(); ++i) {
        const Vertex& v = frame.shadowVolumes[i];
        std::fprintf(out, "s %zu %08x %08x %08x\n", i,
                     [&] { uint32_t b; std::memcpy(&b, &v.x, 4); return b; }(),
                     [&] { uint32_t b; std::memcpy(&b, &v.y, 4); return b; }(),
                     [&] { uint32_t b; std::memcpy(&b, &v.z, 4); return b; }());
    }
}

}  // namespace vs2::render
