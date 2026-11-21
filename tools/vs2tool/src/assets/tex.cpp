#include "vs2/tex.h"

#include <cstring>

namespace vs2 {
namespace {

int mortonIndex(int x, int y) {
    int r = 0;
    for (int b = 0; b < 10; ++b) {
        r |= ((x >> b) & 1) << (2 * b);
        r |= ((y >> b) & 1) << (2 * b + 1);
    }
    return r;
}

std::uint32_t expand5(int v) { return static_cast<std::uint32_t>((v << 3) | (v >> 2)); }

std::uint32_t toRgba(std::uint16_t t) {
    const std::uint32_t a = (t >> 15) & 1;
    const std::uint32_t r = expand5((t >> 10) & 0x1F);
    const std::uint32_t g = expand5((t >> 5) & 0x1F);
    const std::uint32_t b = expand5(t & 0x1F);
    if (!a) return 0;                       // transparent: black when flattened
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

bool isPowerOfTwo(int v) { return v > 0 && (v & (v - 1)) == 0; }

}  // namespace

Texture decodeArgb1555(const std::uint8_t* data, std::size_t bytes, int width, int height,
                       bool twiddled) {
    Texture out;
    out.width = width;
    out.height = height;
    out.rgba.assign(static_cast<std::size_t>(width) * height, 0);
    const std::size_t count = static_cast<std::size_t>(width) * height;
    if (bytes < count * 2) return out;

    const auto* texels = reinterpret_cast<const std::uint16_t*>(data);
    const bool tw = twiddled && isPowerOfTwo(width) && isPowerOfTwo(height);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::size_t i = tw ? static_cast<std::size_t>(mortonIndex(x, y))
                                     : static_cast<std::size_t>(y) * width + x;
            if (i >= count) continue;
            std::uint16_t t;
            std::memcpy(&t, data + i * 2, 2);
            out.rgba[static_cast<std::size_t>(y) * width + x] = toRgba(t);
        }
    }
    (void)texels;
    return out;
}

std::optional<Texture> loadPvr(const std::vector<std::uint8_t>& file) {
    if (file.size() < 32) return std::nullopt;
    const std::size_t payload = file.size() - 32;
    if (payload % 2) return std::nullopt;
    const std::size_t count = payload / 2;
    int side = 1;
    while (static_cast<std::size_t>(side) * side < count && side < 1024) side <<= 1;
    if (static_cast<std::size_t>(side) * side != count) return std::nullopt;
    return decodeArgb1555(file.data() + 32, payload, side, side, true);
}

std::optional<Texture> loadTex(const std::vector<std::uint8_t>& file) {
    if (file.empty() || file.size() % 2) return std::nullopt;
    const std::size_t count = file.size() / 2;
    if ((count & (count - 1)) != 0) return std::nullopt;   // bank: needs model sizes
    int side = 1;
    while (static_cast<std::size_t>(side) * side < count) side <<= 1;
    if (static_cast<std::size_t>(side) * side != count) return std::nullopt;
    return decodeArgb1555(file.data(), file.size(), side, side, true);
}

}  // namespace vs2
