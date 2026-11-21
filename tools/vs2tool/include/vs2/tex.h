// PowerVR2 texture decoding (ARGB1555, Morton-twiddled).
//
// Both .TEX/.TX1/.TX2 (raw, no header) and .PVR (32-byte header) store texels
// as 16-bit ARGB1555 in Morton / Z-order.  Verified against 0GDTEX.PVR, whose
// de-twiddled image is the GD-ROM disc label.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace vs2 {

struct Texture {
    int width = 0;
    int height = 0;
    std::vector<std::uint32_t> rgba;   // 0xAARRGGBB, row major
};

// `bytes` must hold at least width*height*2 bytes of texel data.
Texture decodeArgb1555(const std::uint8_t* data, std::size_t bytes, int width, int height,
                       bool twiddled);

// .PVR: GBIX/PVRT container, 32-byte header followed by a square twiddled image.
std::optional<Texture> loadPvr(const std::vector<std::uint8_t>& file);

// .TEX: raw texels; for power-of-two counts the image is square and twiddled.
std::optional<Texture> loadTex(const std::vector<std::uint8_t>& file);

}  // namespace vs2
