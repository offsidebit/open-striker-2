// Loading palette entries into the PVR palette RAM, with the colour channels limited.
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

// Palette state in the render state block: its flag word and the palette RAM format (as the PVR's PAL_RAM_CTRL).
constexpr uint32_t kFlagLoaded = 0x80, kFlagUnclamped = 0x8000;
enum PaletteFormat : int32_t { kArgb1555 = 0, kRgb565 = 1, kArgb4444 = 2, kArgb8888 = 3 };

constexpr uint32_t kCopyEntries = 0x0C028670;   // pal_copy_entries(first, source, count): 1

uint32_t field(uint32_t pixel, uint32_t shift, uint32_t mask) { return (pixel >> shift) & mask; }
uint32_t clamp_to(uint32_t value, uint32_t limit) { return value > limit ? limit : value; }

}  // namespace

// Copies `count` entries from `source` into the palette shadow from entry `first` (one 32-bit word per entry;
// 16-bit palette formats copy halfwords into the low half of each word), then marks the palette for upload.
// The palette format byte and the dirty byte are in the graphics library's data block, which the library keeps in
// the global base register (gfx_init_mode points it at 0C20E180). Returns 1. As in the original, a count of 0 wraps
// around (the loop tests after the copy).
int32_t pal_copy_entries(uint32_t first, uint32_t source, uint32_t count) {
    constexpr uint32_t kPaletteShadow = 0x0C20E200;            // uploaded to the PVR by pal_flush
    constexpr uint32_t kLibraryDirty = 0, kLibraryFormat = 1;  // bytes of the library data block
    const uint32_t library = g_cpu.gbr;                         // read once: the library's data block
    const bool wordEntries = load<int8_t>(library + kLibraryFormat) == kArgb8888;
    uint32_t entry = kPaletteShadow + 4 * first;
    do {
        if (wordEntries) {
            store<uint32_t>(entry, load<uint32_t>(source));
            source += 4;
        } else {
            store<uint16_t>(entry, load<uint16_t>(source));
            source += 2;
        }
        entry += 4;
    } while (--count != 0);
    store<uint8_t>(library + kLibraryDirty, 1);
    return 1;
}

// Copies `count` 16-bit palette entries from `source` to the palette from entry `first`. Unless the palette flags
// have bit 0x8000 set, the entries go through a frame buffer first with each colour channel limited to about 3/4
// of its range (24 of 31, 48 of 63 for the green of RGB565, 12 of 15 for ARGB4444; alpha is kept). For a 32-bit
// palette the buffer is copied without being filled, as the original does. Marks the palette loaded and returns
// pal_copy_entries' result.
int32_t pal_load_entries_clamped(uint32_t first, uint32_t source, int32_t count) {
    constexpr uint32_t kFrameBytes = 548;   // six saved registers, pr, two locals and a 256-entry buffer
    constexpr uint32_t kScratch = 0, kBufferPointer = 4, kBuffer = 8;
    constexpr uint32_t kLimit5 = 24, kLimit6 = 48, kLimit4 = 12;
    GuestFrame frame(kFrameBytes);
    const RenderState state(RenderState::kAddress);
    const uint32_t flags = state.flags() | kFlagLoaded;
    state.set_flags(flags);
    if (flags & kFlagUnclamped) return call_game<int32_t>(kCopyEntries, first, source, count);

    uint32_t out = frame[kBuffer];
    store<uint32_t>(frame[kBufferPointer], out);
    const uint32_t scratch = frame[kScratch];
    switch (state.palette_format()) {
        case kArgb1555:
            for (int32_t i = 0; i < count; ++i, out += 2, source += 2) {
                const uint32_t pixel = load<uint16_t>(source);
                store<uint32_t>(scratch, field(pixel, 15, 1));
                const uint32_t red = clamp_to(field(pixel, 10, 31), kLimit5);
                const uint32_t green = clamp_to(field(pixel, 5, 31), kLimit5);
                const uint32_t blue = clamp_to(pixel & 31, kLimit5);
                store<uint16_t>(out,
                                static_cast<uint16_t>(load<uint32_t>(scratch) << 15 | red << 10 | green << 5 | blue));
            }
            break;
        case kRgb565:
            // The loop counter is kept in the frame here.
            store<int32_t>(scratch, 0);
            if (count <= 0) break;
            do {
                const uint32_t pixel = load<uint16_t>(source);
                source += 2;
                const uint32_t red = clamp_to(field(pixel, 11, 31), kLimit5);
                const uint32_t green = clamp_to(field(pixel, 5, 63), kLimit6);
                const uint32_t blue = clamp_to(pixel & 31, kLimit5);
                store<uint16_t>(out, static_cast<uint16_t>(red << 11 | green << 5 | blue));
                out += 2;
                store<int32_t>(scratch, load<int32_t>(scratch) + 1);
            } while (load<int32_t>(scratch) < count);
            break;
        case kArgb4444:
            for (int32_t i = 0; i < count; ++i, out += 2, source += 2) {
                const uint32_t pixel = load<uint16_t>(source);
                store<uint32_t>(scratch, field(pixel, 12, 15));
                const uint32_t red = clamp_to(field(pixel, 8, 15), kLimit4);
                const uint32_t green = clamp_to(field(pixel, 4, 15), kLimit4);
                const uint32_t blue = clamp_to(pixel & 15, kLimit4);
                store<uint16_t>(out,
                                static_cast<uint16_t>(load<uint32_t>(scratch) << 12 | red << 8 | green << 4 | blue));
            }
            break;
        default:   // kArgb8888 and anything else: the buffer is left unfilled
            break;
    }
    return call_game<int32_t>(kCopyEntries, first, load<uint32_t>(frame[kBufferPointer]), count);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C114E7A, pal_load_entries_clamped, game::gfx::pal_load_entries_clamped)
VS2_GAME_FUNCTION(0x0C028670, pal_copy_entries, game::gfx::pal_copy_entries)
