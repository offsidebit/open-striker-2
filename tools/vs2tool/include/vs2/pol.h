// .POL model loader - native side of the geometry format recovered from the
// Dreamcast build (see docs/03-asset-formats.md).
//
// The engine submits geometry as explicit triangle strips through
// _kmStartVertexStrip/_kmSetVertex; .POL stores exactly that: a list of strips,
// each with a mode bitfield, a vertex count and 32-byte vertices
// (position, unit normal, texcoord).
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace vs2 {

struct PolVertex {
    float x, y, z;      // position
    float nx, ny, nz;   // unit normal
    float u, v;         // texcoord
};

struct PolStrip {
    std::uint32_t attr = 0;      // strip mode bitfield (24 distinct values)
    std::vector<PolVertex> verts;
};

struct PolModel {
    std::uint32_t buildDate = 0;      // YYYYMMDD
    std::uint32_t fileSize = 0;
    bool sizeOk = false;
    std::vector<std::uint32_t> sections;
    std::vector<PolStrip> strips;
    std::size_t verticesCovered = 0;

    double coverage(std::size_t totalBytes) const {
        return totalBytes ? (100.0 * verticesCovered * 32.0 / totalBytes) : 0.0;
    }
};

// Parses a .POL image. Returns nullopt if the magic/header is invalid.
std::optional<PolModel> loadPol(const std::vector<std::uint8_t>& data);

}  // namespace vs2
