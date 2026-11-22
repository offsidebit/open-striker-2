// Texture format descriptors: building one from a texture type word, and the data size of each storage kind.
//
// The type word passed to tex_compute_format_descriptor is the library's texture type: the storage kind in bits
// 8-15 (twiddled, VQ, 4/8-bit palette, rectangle, stride, ...; with or without mipmaps) and the pixel format in
// bits 0-7. The descriptor it fills is the record read by the size routines below and by tex_compute_data_size
// (texture_misc.cpp).
#include <initializer_list>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

// A texture format descriptor.
class TextureFormat : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t kind() const { return load<uint32_t>(at(0)); }              // 3 for the small-VQ kinds, else 2
    void set_kind(uint32_t v) const { store<uint32_t>(at(0), v); }
    uint32_t pixel_size() const { return load<uint32_t>(at(4)); }        // 1: two bytes a texel, else four
    void set_pixel_size(uint32_t v) const { store<uint32_t>(at(4), v); }
    uint32_t pixel_format() const { return load<uint32_t>(at(8)); }      // pixel format code << 27
    void set_pixel_format(uint32_t v) const { store<uint32_t>(at(8), v); }
    uint32_t width() const { return load<uint32_t>(at(12)); }
    void set_width(uint32_t v) const { store<uint32_t>(at(12), v); }
    uint32_t height() const { return load<uint32_t>(at(16)); }
    void set_height(uint32_t v) const { store<uint32_t>(at(16), v); }
    uint32_t flags() const { return load<uint32_t>(at(24)); }            // kFlag* below
    void set_flags(uint32_t v) const { store<uint32_t>(at(24), v); }
};

constexpr uint32_t kFlagMipmapped = 0x01, kFlagTwiddled = 0x04, kFlagVq = 0x08, kFlagStride = 0x10;
constexpr uint32_t kFlagPalettized = 0x20;
constexpr uint32_t kPixelFormatPalette4 = 0x28000000;   // the 4-bit palette format: half a byte a texel

// Storage kinds (bits 8-15 of the type word).
constexpr uint32_t kTwiddled = 0x100, kTwiddledMipmapped = 0x200, kVq = 0x300, kVqMipmapped = 0x400;
constexpr uint32_t kPalette4 = 0x500, kPalette4Mipmapped = 0x600, kPalette8 = 0x700, kPalette8Mipmapped = 0x800;
constexpr uint32_t kRectangle = 0x900, kStride = 0xB00, kTwiddledRectangle = 0xD00;
constexpr uint32_t kKindE = 0xE00, kKindEMipmapped = 0xF00;    // meaning not established
constexpr uint32_t kSmallVq = 0x1000, kSmallVqMipmapped = 0x1100;

// Sum of the texel counts of the mip levels below the top one (`width` x `height` halved together until the
// smaller side reaches one), with the last level's count replaced by `square_last` when both sides end equal -
// the mip loop of the three size routines, each with its own square-tail constant. Products go through MACL.
uint32_t mip_chain_texels(uint32_t width, uint32_t height, uint32_t square_last) {
    width >>= 1;
    height >>= 1;
    uint32_t smaller = width >= height ? height : width;
    uint32_t texels = 0;
    while (smaller > 1) {
        texels += multiply_32(height, width);
        width >>= 1;
        height >>= 1;
        smaller >>= 1;
    }
    if (width == height) return texels + square_last;
    return texels + multiply_32(height, width);
}

}  // namespace

// Data size in bytes of a twiddled texture: its texels (plus the mip chain), two or four bytes each.
uint32_t tex_size_twiddled(uint32_t descriptor) {
    constexpr uint32_t kSquareTail = 4;
    const TextureFormat format(descriptor);
    const uint32_t width = format.width(), height = format.height();
    uint32_t texels = multiply_32(height, width);
    if (format.flags() & kFlagMipmapped) texels += mip_chain_texels(width, height, kSquareTail);
    return format.pixel_size() == 1 ? texels << 1 : texels << 2;
}

// Data size in bytes of a VQ texture: one index byte per 2x2 block (plus the mip chain), and the 2048-byte code
// book; an unmipmapped 8x8 one also gets 16 extra bytes.
uint32_t tex_size_vq(uint32_t descriptor) {
    constexpr uint32_t kSquareTail = 2, kMipTail = 10, kSmallExtra = 16, kSmallSide = 8, kCodeBookBytes = 2048;
    const TextureFormat format(descriptor);
    const uint32_t width = format.width() >> 1, height = format.height() >> 1;
    uint32_t bytes = multiply_32(height, width);
    if (format.flags() & kFlagMipmapped) {
        bytes += mip_chain_texels(width, height, kSquareTail) + kMipTail;
    } else if (format.width() == kSmallSide && format.height() == kSmallSide) {
        bytes += kSmallExtra;
    }
    return bytes + kCodeBookBytes;
}

// Data size in bytes of a palettized texture: one byte a texel (plus the mip chain and a tail of 43 bytes, or 11
// without mipmaps), halved for the 4-bit format (but never below one).
uint32_t tex_size_palettized(uint32_t descriptor) {
    constexpr uint32_t kSquareTail = 1, kTailPalette4 = 43, kTailOther = 11;
    const TextureFormat format(descriptor);
    const uint32_t width = format.width(), height = format.height();
    uint32_t bytes = multiply_32(height, width);
    if (format.flags() & kFlagMipmapped) {
        bytes += mip_chain_texels(width, height, kSquareTail);
        bytes += format.pixel_format() == kPixelFormatPalette4 ? kTailPalette4 : kTailOther;
    }
    if (format.pixel_format() == kPixelFormatPalette4) bytes = bytes == 1 ? 1 : bytes >> 1;
    return bytes;
}

// Fills the descriptor for a texture of `width` x `height` and type `type` (storage kind in bits 8-15, pixel
// format in bits 0-7): kind, texel size, pixel format, size, flags and finally the data size. Returns 0, or 4
// when the type or the size is not supported (a side that is not a power of two from 8 to 1024, a non-square
// texture of a kind that must be square, an unknown pixel format) - the descriptor is filled all the same.
int32_t tex_compute_format_descriptor(uint32_t descriptor, uint32_t width, uint32_t height, uint32_t type) {
    constexpr uint32_t kComputeDataSize = 0x0C04DE26;     // tex_compute_data_size(descriptor)
    constexpr uint32_t kGraphicsConfigPointer = 0x0C18B0C8, kConfigPixelMode = 160;
    constexpr uint32_t kPixelModeWide = 3;                // the config mode in which palette texels are 32-bit
    constexpr uint32_t kKindSmallVq = 3, kKindOther = 2, kPixelSizeWide = 3, kPixelSizeNarrow = 1;
    constexpr uint32_t kPixelFormatShift = 27, kPixelFormatCount = 5, kPixelFormatPalette8 = 0x30000000;
    constexpr int32_t kUnsupported = 4;
    constexpr uint32_t kFrameBytes = 28;                  // five saved registers, pr and the pixel format local
    const TextureFormat format(descriptor);
    const uint32_t storage = type & 0xFF00, pixel = type & 0xFF;
    const auto is = [storage](std::initializer_list<uint32_t> kinds) {
        for (uint32_t kind : kinds)
            if (storage == kind) return true;
        return false;
    };
    const auto palette_pixel_size = [] {
        const uint32_t config = load<uint32_t>(kGraphicsConfigPointer);
        return load<int32_t>(config + kConfigPixelMode) == static_cast<int32_t>(kPixelModeWide) ? kPixelSizeWide
                                                                                                : kPixelSizeNarrow;
    };
    const auto power_of_two_side = [](uint32_t side) {
        for (uint32_t size = 8; size <= 1024; size <<= 1)
            if (side == size) return true;
        return false;
    };

    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[0], pixel);
    int32_t result = 0;
    format.set_kind(is({kSmallVq, kSmallVqMipmapped}) ? kKindSmallVq : kKindOther);
    if (is({kPalette4, kPalette4Mipmapped})) {
        format.set_pixel_size(palette_pixel_size());
        format.set_pixel_format(kPixelFormatPalette4);
    } else if (is({kPalette8, kPalette8Mipmapped})) {
        format.set_pixel_size(palette_pixel_size());
        format.set_pixel_format(kPixelFormatPalette8);
    } else {
        format.set_pixel_size(kPixelSizeNarrow);
        if (pixel < kPixelFormatCount)
            format.set_pixel_format(pixel << kPixelFormatShift);
        else
            result = kUnsupported;
    }
    format.set_width(width);
    format.set_height(height);
    if (!power_of_two_side(width)) result = kUnsupported;
    if (!power_of_two_side(height)) result = kUnsupported;
    if (!is({kRectangle, kStride, kTwiddledRectangle, kPalette4, kPalette8}) && width != height) {
        result = kUnsupported;
    }

    format.set_flags(0);
    if (is({kKindEMipmapped, kTwiddledMipmapped, kVqMipmapped, kSmallVqMipmapped, kPalette4Mipmapped,
            kPalette8Mipmapped})) {
        format.set_flags(format.flags() | kFlagMipmapped);
    }
    if (is({kKindE, kKindEMipmapped, kTwiddled, kTwiddledMipmapped, kTwiddledRectangle})) {
        format.set_flags(format.flags() | kFlagTwiddled);
    }
    if (is({kVq, kVqMipmapped, kSmallVq, kSmallVqMipmapped})) {
        format.set_flags((format.flags() | kFlagVq) | kFlagTwiddled);
    }
    if (storage == kStride) format.set_flags(format.flags() | kFlagStride);
    if (is({kPalette4, kPalette4Mipmapped, kPalette8, kPalette8Mipmapped})) {
        format.set_flags((format.flags() | kFlagPalettized) | kFlagTwiddled);
    }
    call_game(kComputeDataSize, descriptor);
    return result;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C04DE80, tex_size_twiddled, game::gfx::tex_size_twiddled)
VS2_GAME_FUNCTION(0x0C04DED4, tex_size_vq, game::gfx::tex_size_vq)
VS2_GAME_FUNCTION(0x0C04DF32, tex_size_palettized, game::gfx::tex_size_palettized)
VS2_GAME_FUNCTION(0x0C04DAA8, tex_compute_format_descriptor, game::gfx::tex_compute_format_descriptor)
