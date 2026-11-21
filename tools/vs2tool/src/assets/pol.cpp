#include "vs2/pol.h"

#include <cmath>
#include <cstring>

namespace vs2 {
namespace {

constexpr std::size_t kRec = 32;   // bytes per vertex record

std::uint32_t getU32(const std::uint8_t* p) {
    std::uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

// Reads and validates one 32-byte vertex (unit normal, bounded position/UV).
bool readVertex(const std::vector<std::uint8_t>& d, std::size_t o, PolVertex& out) {
    if (o + kRec > d.size()) return false;
    float f[8];
    std::memcpy(f, d.data() + o, sizeof(f));
    out = {f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7]};
    const float len = std::sqrt(out.nx * out.nx + out.ny * out.ny + out.nz * out.nz);
    if (!(len > 0.9f && len < 1.1f)) return false;
    if (std::fabs(out.x) > 10000.0f || std::fabs(out.y) > 10000.0f ||
        std::fabs(out.z) > 10000.0f) return false;
    if (!(out.u > -8.0f && out.u < 8.0f && out.v > -8.0f && out.v < 8.0f)) return false;
    return true;
}

}  // namespace

std::optional<PolModel> loadPol(const std::vector<std::uint8_t>& d) {
    if (d.size() < 0x34) return std::nullopt;
    if (getU32(d.data()) != 0x200) return std::nullopt;

    PolModel m;
    m.buildDate = getU32(d.data() + 0x04);
    const std::uint32_t dataStart = getU32(d.data() + 0x14);
    m.fileSize = getU32(d.data() + 0x18);
    m.sizeOk = (m.fileSize == d.size());

    if (dataStart > 0x30) {
        const std::size_t count = (dataStart - 0x30) / 4;
        for (std::size_t i = 0; i < count && 0x30 + (i + 1) * 4 <= d.size(); ++i)
            m.sections.push_back(getU32(d.data() + 0x30 + i * 4));
    }

    // Walk strip headers, resyncing by 4 bytes when a header fails validation.
    std::size_t o = 0x38;
    while (o + 40 < d.size()) {
        const std::uint32_t attr = getU32(d.data() + o);
        const std::uint32_t count = getU32(d.data() + o + 4);
        if (count >= 3 && count <= 4000 && o + 8 + std::size_t(count) * kRec <= d.size()) {
            std::vector<PolVertex> verts;
            verts.reserve(count);
            bool ok = true;
            for (std::uint32_t i = 0; i < count; ++i) {
                PolVertex v;
                if (!readVertex(d, o + 8 + std::size_t(i) * kRec, v)) { ok = false; break; }
                verts.push_back(v);
            }
            if (ok) {
                m.verticesCovered += verts.size();
                m.strips.push_back({attr, std::move(verts)});
                o += 8 + std::size_t(count) * kRec;
                continue;
            }
        }
        o += 4;
    }
    return m;
}

}  // namespace vs2
