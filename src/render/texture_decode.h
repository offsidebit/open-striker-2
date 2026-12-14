// Decoding PVR textures (twiddled, VQ, palettised, YUV, stride) into RGBA, from any copy of texture memory: the
// renderer's texture cache reads emulated texture memory, the upload store (texture_uploads.cpp) the texels the game
// loaded. One decoder, so both give the same pixels.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace vs2 {

// Morton (twiddled) order: bit i of y -> bit 2i, bit i of x -> bit 2i+1.
// Coordinates are < 1024, so one 1024-entry bit-spreading table covers both.
inline const struct TwiddleLut {
    uint32_t spread[1024];
    TwiddleLut() {
        for (uint32_t v = 0; v < 1024; ++v) {
            uint32_t r = 0;
            for (int i = 0; i < 10; ++i) r |= ((v >> i) & 1) << (2 * i);
            spread[v] = r;
        }
    }
} kTw;
inline uint32_t twiddle(uint32_t x, uint32_t y) { return kTw.spread[y & 1023] | (kTw.spread[x & 1023] << 1); }
inline uint32_t c1555(uint16_t c) {
    uint32_t r = (c >> 10) & 31, g = (c >> 5) & 31, b = c & 31, a = (c & 0x8000) ? 255 : 0;
    return (a << 24) | ((b << 3 | b >> 2) << 16) | ((g << 3 | g >> 2) << 8) | (r << 3 | r >> 2);
}
inline uint32_t c565(uint16_t c) {
    uint32_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    return 0xFF000000u | ((b << 3 | b >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (r << 3 | r >> 2);
}
inline uint32_t c4444(uint16_t c) {
    uint32_t a = (c >> 12) & 15, r = (c >> 8) & 15, g = (c >> 4) & 15, b = c & 15;
    return (a * 17u) << 24 | (b * 17u) << 16 | (g * 17u) << 8 | (r * 17u);
}
inline uint32_t conv16(uint16_t c, int fmt) {
    switch (fmt) {
        case 0: return c1555(c);
        case 1: return c565(c);
        case 2: return c4444(c);
        default: return c565(c);
    }
}
inline uint32_t yuv_to_rgb(int y, int u, int v) {
    float R = y + 1.375f * (v - 128), G = y - 0.6875f * (v - 128) - 0.34375f * (u - 128), B = y + 1.71875f * (u - 128);
    auto cl = [](float f) { return (uint32_t)(f < 0 ? 0 : f > 255 ? 255 : f); };
    return 0xFF000000u | cl(B) << 16 | cl(G) << 8 | cl(R);
}

// Decodes the texture that `tcw` (texture control word) and `tsp` (its size bits) name into RGBA rows. `read8` and
// `read16` read texture memory at a byte address of the 64-bit area, `palette(i)` gives palette entry i as RGBA and
// `stridePitch()` the texels per row of a stride texture.
template <typename Read8, typename Read16, typename Palette, typename StridePitch>
void decode_pvr_texture(uint32_t tcw, uint32_t tsp, std::vector<uint32_t>& out, int& w, int& h, Read8 vr8, Read16 vr16,
                        Palette pal_entry, StridePitch stride_pitch) {
    w = 8 << ((tsp >> 3) & 7);
    h = 8 << (tsp & 7);
    const bool mip = tcw & (1u << 31), vq = tcw & (1u << 30), scan = tcw & (1u << 26), stride = tcw & (1u << 25);
    const int fmt = (tcw >> 27) & 7;
    uint32_t addr = (tcw & 0x1FFFFF) << 3;
    if (mip) h = w;
    out.assign((size_t)w * h, 0xFFFF00FF);
    static const uint32_t MipPoint[11] = {0x3, 0x4, 0x8, 0x18, 0x58, 0x158, 0x558, 0x1558, 0x5558, 0x15558, 0x55558};
    static const uint32_t VQMip[11] = {0x0, 0x1, 0x2, 0x6, 0x16, 0x56, 0x156, 0x556, 0x1556, 0x5556, 0x15556};
    int lw = 0;
    while ((1 << lw) < w) ++lw;
    const uint32_t minDim = std::min(w, h);
    int lm = 0;
    while ((1u << lm) < minDim) ++lm;  // sizes are powers of two
    const uint32_t mmask = minDim - 1, blockShift = 2 * lm;
    auto tw = [&](uint32_t x, uint32_t y) {   // twiddled index for non-square textures
        if (w <= h) return ((y >> lm) << blockShift) + twiddle(x, y & mmask);
        return ((x >> lm) << blockShift) + twiddle(x & mmask, y);
    };
    if (fmt == 5 || fmt == 6) {   // palettised
        const uint32_t sel = (tcw >> 21) & 0x3F;
        if (mip) addr += fmt == 5 ? MipPoint[lw] / 2 : MipPoint[lw];
        // convert the 16 or 256 palette entries this texture uses once
        const uint32_t base = fmt == 5 ? sel << 4 : (sel >> 4) << 8, count = fmt == 5 ? 16 : 256;
        uint32_t pal[256];
        for (uint32_t k = 0; k < count; ++k) pal[k] = pal_entry(base + k);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const uint32_t i = tw(x, y);
                uint32_t k;
                if (fmt == 5) {
                    const uint8_t b = vr8(addr + i / 2);
                    k = (i & 1) ? b >> 4 : b & 15;
                } else
                    k = vr8(addr + i);
                out[(size_t)y * w + x] = pal[k];
            }
        return;
    }
    if (vq) {
        const uint32_t book = addr;
        uint32_t idxBase = addr + 2048 + (mip ? VQMip[lw] : 0);
        for (int y = 0; y < h; y += 2)
            for (int x = 0; x < w; x += 2) {
                const uint8_t code = vr8(idxBase + tw(x / 2, y / 2));
                for (int k = 0; k < 4; ++k) {
                    const uint16_t c = vr16(book + code * 8 + k * 2);
                    const int dx = (k >> 1) & 1, dy = k & 1;
                    uint32_t rgba = fmt == 3 ? 0xFF808080u : conv16(c, fmt);
                    out[(size_t)(y + dy) * w + x + dx] = rgba;
                }
            }
        return;
    }
    if (mip) addr += MipPoint[lw] * 2;
    if (scan) {
        int pitch = w;
        if (stride) pitch = stride_pitch();
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; x += 2) {
                const uint32_t a = addr + ((uint32_t)y * pitch + x) * 2;
                if (fmt == 3) {
                    const uint16_t p0 = vr16(a), p1 = vr16(a + 2);
                    const int u = p0 & 0xFF, y0 = p0 >> 8, v = p1 & 0xFF, y1 = p1 >> 8;
                    out[(size_t)y * w + x] = yuv_to_rgb(y0, u, v);
                    if (x + 1 < w) out[(size_t)y * w + x + 1] = yuv_to_rgb(y1, u, v);
                } else {
                    out[(size_t)y * w + x] = conv16(vr16(a), fmt);
                    if (x + 1 < w) out[(size_t)y * w + x + 1] = conv16(vr16(a + 2), fmt);
                }
            }
        return;
    }
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint32_t i = tw(x, y);
            if (fmt == 3) {
                // twiddled YUV: texel pairs are horizontally adjacent 2x1 blocks
                const uint32_t pi = tw(x & ~1, y);
                const uint16_t p0 = vr16(addr + pi * 2), p1 = vr16(addr + (pi + 2) * 2);
                const int u = p0 & 0xFF, v = p1 & 0xFF, yy = (x & 1) ? p1 >> 8 : p0 >> 8;
                out[(size_t)y * w + x] = yuv_to_rgb(yy, u, v);
            } else {
                out[(size_t)y * w + x] = conv16(vr16(addr + i * 2), fmt);
            }
        }
}

}  // namespace vs2
