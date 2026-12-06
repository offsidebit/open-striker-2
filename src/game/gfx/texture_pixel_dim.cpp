// Darkening the 16-bit pixels of a texture in place: each colour channel loses an eighth or a sixteenth of itself
// and is clamped to three quarters of its range; alpha is kept.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

// A channel of `bits` bits at `shift`, less itself >> `reduce` (0: no reduction), at most `limit`.
uint32_t dimmed(uint32_t pixel, uint32_t shift, uint32_t mask, uint32_t reduce, uint32_t limit) {
    uint32_t channel = (pixel >> shift) & mask;
    if (reduce != 0) channel -= channel >> reduce;
    return channel > limit ? limit : channel;
}

// Runs `convert` over `count` pixels at `pixels` (count > 0), with the original's loop back-edge.
template <typename Convert>
void for_each_pixel(uint32_t pixels, int32_t count, uint32_t loopHead, Convert convert) {
    for (;;) {
        store<uint16_t>(pixels, static_cast<uint16_t>(convert(static_cast<uint32_t>(load<uint16_t>(pixels)))));
        pixels += 2;
        if (--count <= 0) break;
        loop_back_edge(loopHead);
    }
}

}  // namespace

// engine_bit_test_1024: `header` describes the texture (s16 width at +0, s16 height at +2, the format word at +4:
// pixel format in bits 0-3, kind in bits 8-11). Kinds 1, 2, 9, 10 and 13 have width * height pixels, kinds 3 and 4
// 1024 (palettes); other kinds are left alone. Pixel format 0 (ARGB1555): red loses 1/8, green and blue 1/16, each
// at most 24. Format 1 (RGB565): red loses 1/8 (at most 24), green 1/16 (at most 48), blue 1/16 (at most 24).
// Format 2 (ARGB4444): red loses 1/8, green and blue are kept, each at most 12. MACL is saved and restored.
void dim_texture_pixels(uint32_t header, uint32_t pixels) {
    SavedMacl savedMacl;
    const uint32_t format = load<uint32_t>(header + 4);
    const uint32_t kind = static_cast<uint32_t>(static_cast<int32_t>(format) >> 8) & 15;
    const uint32_t pixelFormat = format & 15;
    int32_t count;
    switch (kind) {
    case 1:
    case 2:
    case 9:
    case 10:
    case 13:
        count = multiply_s16(static_cast<uint32_t>(load<int16_t>(header)), static_cast<uint32_t>(load<int16_t>(header + 2)));
        break;
    case 3:
    case 4:
        count = 1024;
        break;
    default:
        return;
    }
    if (count <= 0) return;
    switch (pixelFormat) {
    case 0:   // ARGB1555
        for_each_pixel(pixels, count, 0x0C123BE6, [](uint32_t p) {
            return ((p >> 15) & 1) << 15 | dimmed(p, 10, 31, 3, 24) << 10 | dimmed(p, 5, 31, 4, 24) << 5 |
                   dimmed(p, 0, 31, 4, 24);
        });
        break;
    case 1:   // RGB565
        for_each_pixel(pixels, count, 0x0C123C62, [](uint32_t p) {
            return dimmed(p, 11, 31, 3, 24) << 11 | dimmed(p, 5, 63, 4, 48) << 5 | dimmed(p, 0, 31, 4, 24);
        });
        break;
    case 2:   // ARGB4444
        for_each_pixel(pixels, count, 0x0C123CD0, [](uint32_t p) {
            return ((p >> 12) & 15) << 12 | dimmed(p, 8, 15, 3, 12) << 8 | dimmed(p, 4, 15, 0, 12) << 4 |
                   dimmed(p, 0, 15, 0, 12);
        });
        break;
    default:
        break;
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C123B76, engine_bit_test_1024, game::gfx::dim_texture_pixels)
