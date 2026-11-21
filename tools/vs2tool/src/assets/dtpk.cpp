#include "vs2/dtpk.h"

#include <algorithm>
#include <cstring>

namespace vs2 {
namespace {
std::uint32_t u32(const std::uint8_t* p) { std::uint32_t v; std::memcpy(&v, p, 4); return v; }
std::uint16_t u16(const std::uint8_t* p) { std::uint16_t v; std::memcpy(&v, p, 2); return v; }

constexpr std::uint16_t kScale[8] = {0x0E6, 0x0E6, 0x0E6, 0x0E6, 0x133, 0x199, 0x200, 0x266};
}  // namespace

void decodeAicaAdpcm(const std::uint8_t* src, std::size_t n, std::vector<std::int16_t>& out) {
    out.reserve(out.size() + n * 2);
    int scale = 0x7F, prev = 0;
    for (std::size_t i = 0; i < n; ++i) {
        for (int half = 0; half < 2; ++half) {
            const int nib = half ? (src[i] >> 4) : (src[i] & 0x0F);
            const int delta = nib & 7;
            const int step = (delta * 2 + 1) * scale / 8;
            prev += (nib & 8) ? -step : step;
            prev = std::clamp(prev, -32768, 32767);
            scale = std::clamp(scale * kScale[delta] / 256, 127, 24576);
            out.push_back(static_cast<std::int16_t>(prev));
        }
    }
}

std::vector<std::int16_t> decodeSample(const std::vector<std::uint8_t>& fileData,
                                       const DtpkSample& s) {
    std::vector<std::int16_t> out;
    if (std::size_t(s.offset) + s.length > fileData.size()) return out;
    const std::uint8_t* src = fileData.data() + s.offset;
    if (s.adpcm) {
        decodeAicaAdpcm(src, s.length, out);
    } else if (s.eightBit) {
        out.reserve(s.length);
        for (std::uint32_t i = 0; i < s.length; ++i)
            out.push_back(static_cast<std::int16_t>(
                static_cast<std::int8_t>(src[i]) * 256));   // signed 8-bit PCM
    } else {
        out.reserve(s.length / 2);
        for (std::uint32_t i = 0; i + 1 < s.length; i += 2) {
            std::int16_t v; std::memcpy(&v, src + i, 2);
            out.push_back(v);
        }
    }
    return out;
}

std::optional<DtpkBank> loadDtpk(const std::vector<std::uint8_t>& d) {
    if (d.size() < 0x40 || std::memcmp(d.data(), "DTPK", 4) != 0) return std::nullopt;
    DtpkBank b;
    b.declaredSize = u32(d.data() + 0x08);
    for (int i = 0; i < 8; ++i) b.tables[i] = u32(d.data() + 0x20 + i * 4);

    const std::uint32_t st = b.tables[7];
    if (st == 0 || st + 4 > d.size()) return b;
    const std::uint32_t count = u32(d.data() + st) + 1;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::size_t o = st + 4 + std::size_t(i) * 16;
        if (o + 16 > d.size()) break;
        const std::uint32_t loc = u32(d.data() + o);
        const std::uint32_t len = u32(d.data() + o + 12);
        const std::uint32_t off = loc & 0x7FFFFF;
        if (len == 0 || std::size_t(off) + len > d.size()) continue;
        DtpkSample s;
        s.offset = off;
        s.length = len;
        s.loopStart = u16(d.data() + o + 4);
        s.loopEnd = u16(d.data() + o + 6);
        s.adpcm = (loc >> 24) & 1;
        s.eightBit = (loc >> 23) & 1;
        s.stereo = u32(d.data() + o + 8) == 0x80;
        b.samples.push_back(s);
    }
    return b;
}

}  // namespace vs2
