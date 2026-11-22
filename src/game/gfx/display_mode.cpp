// Display mode setup: fills the 116-byte display parameter block and hands it, by value, to
// pvr_display_params_to_shadows, which packs it into the PVR register shadows. Along the way it records the frame
// size, the two field offsets and the tile counts of the tile accelerator.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kParamsToShadows = 0x0C059980;  // pvr_display_params_to_shadows(block by value)

// Display state.
constexpr uint32_t kDisplayFlags = 0x0C23A67C;   // bit 0, the 0x2C select bits (0x20 = fixed base), 0x42 pair
constexpr uint32_t kWidth = 0x0C23A6A4, kHeight = 0x0C23A6A8;
constexpr uint32_t kModeIndex = 0x0C23A68C;      // index of the display mode (selects the timing values)
constexpr uint32_t kOptionFlags = 0x0C23A6C4;    // bit 0 is set when the sixth argument is nonzero
constexpr uint32_t kOffsetFirst = 0x0C23A874, kOffsetSecond = 0x0C23A878;
constexpr uint32_t kTilesX = 0x0C23AAB8, kTilesY = 0x0C23AABC;
constexpr uint32_t kClearA = 0x0C23A698, kClearB = 0x0C23A694;
constexpr uint32_t kBit0 = 0x1, kSelectMask = 0x2C, kSelectFixed = 0x20, kFixedBase = 0x20, kTimingPair = 0x42;
constexpr uint32_t kGroupMask = 0xFFFFFFEC;      // the flags without bits 0, 1 and 4

// Constant tables the original copies into its frame first: bits per pixel by format, and two timing values per
// display mode.
constexpr uint32_t kBitsPerPixelTable = 0x0C12B730, kBitsPerPixelBytes = 24;
constexpr uint32_t kTimingATable = 0x0C12B748, kTimingBTable = 0x0C12B75C, kTimingBytes = 20;

// The frame: eight saved registers (32 bytes) and 196 bytes of locals - four words, the three tables and the block.
constexpr uint32_t kFrameBytes = 228;
constexpr uint32_t kRowBytesAt = 0, kPixelBytesAt = 4, kLineFactorAt = 8, kTileRowExtraAt = 12;
constexpr uint32_t kTimingBAt = 16, kTimingAAt = 36, kBitsPerPixelAt = 56, kBlockAt = 80;
constexpr uint32_t kBlockBytes = 116;

constexpr uint32_t kTileSize = 32;
constexpr uint32_t kMaxTileRow = 15;

void copy_table(uint32_t destination, uint32_t source, uint32_t bytes) {
    for (uint32_t offset = 0; offset < bytes; offset += 4) {
        store<uint32_t>(destination + offset, load<uint32_t>(source + offset));
    }
}

uint32_t flags() { return load<uint32_t>(kDisplayFlags); }

// The original's recurring three-way test: bit 0 set, or the 0x2C bits not 0x20, chooses the full line count.
bool uses_half_lines() { return (flags() & kBit0) != 1 && (flags() & kSelectMask) == kSelectFixed; }

}  // namespace

// pvr_build_display_params @0C059B20: `width` x `lines` pixels in pixel format `format` (0..5) with scan mode
// `scan` (1 selects the two-field layout when the fixed-base bit is set); the fifth argument is a word stored at +44
// for 16-bit formats, the sixth, when nonzero, selects the alternative timing set-up below. Returns 0.
int32_t pvr_build_display_params(uint32_t width, int32_t lines, uint32_t format, uint32_t scan) {
    const uint32_t formatWord = stack_argument(0);
    const uint32_t sixthArgument = stack_argument(1);
    const GuestFrame frame(kFrameBytes);
    const uint32_t block = frame[kBlockAt];
    auto set = [block](uint32_t offset, uint32_t value) { store<uint32_t>(block + offset, value); };
    auto get = [block](uint32_t offset) { return load<uint32_t>(block + offset); };
    auto local = [&frame](uint32_t offset) { return load<uint32_t>(frame[offset]); };
    auto set_local = [&frame](uint32_t offset, uint32_t value) { store<uint32_t>(frame[offset], value); };
    auto timing = [&frame](uint32_t table) { return load<uint32_t>(frame[table] + 4 * load<uint32_t>(kModeIndex)); };

    copy_table(frame[kBitsPerPixelAt], kBitsPerPixelTable, kBitsPerPixelBytes);
    copy_table(frame[kTimingAAt], kTimingATable, kTimingBytes);
    copy_table(frame[kTimingBAt], kTimingBTable, kTimingBytes);
    const int32_t bitsPerPixel = load<int32_t>(frame[kBitsPerPixelAt] + 4 * format);
    store<uint32_t>(kWidth, width);
    store<int32_t>(kHeight, lines);
    if (uses_half_lines()) store<uint32_t>(kHeight, load<uint32_t>(kHeight) >> 1);
    set_local(kLineFactorAt, (sixthArgument != 0 && (flags() & kFixedBase) == 0) ? 2 : 1);

    set(32, 1);
    set(56, 0);
    set(52, 0);
    set(64, 0);
    set(112, 0);
    set(104, 0);
    set(100, 0);
    uint32_t fieldFactor;
    if ((flags() & kBit0) != 0) {
        set(108, 1);
        fieldFactor = 1;
        set_local(kTileRowExtraAt, 0);
    } else {
        set(108, 0);
        if (scan == 1) {
            fieldFactor = 2;
            set_local(kTileRowExtraAt, 0);
        } else {
            set_local(kTileRowExtraAt, 1);
            fieldFactor = 1;
        }
    }
    switch (bitsPerPixel) {
        case 16:
            if (format == 3) {
                set(48, 3);
                set(60, 0);
            } else if (format == 0) {
                set(48, 1);
                set(60, 1);
            } else if (format == 1) {
                set(48, 0);
                set(60, 0);
            } else {
                set(48, 1);
                set(60, 1);
            }
            set(44, formatWord);
            break;
        case 24:
            set(48, 4);
            set(60, 2);
            set(44, 0);
            break;
        case 32:
            set(48, 6);
            set(60, 3);
            set(44, 0);
            break;
        default: break;  // +44, +48 and +60 keep whatever the frame held
    }

    const int32_t lineBits = static_cast<int32_t>(multiply_32(static_cast<uint32_t>(bitsPerPixel), width));
    set(40, 0);
    set(36, scan);
    set(28, 0);
    set_local(kPixelBytesAt, static_cast<uint32_t>(lineBits));
    set(68, static_cast<uint32_t>((lineBits < 0 ? lineBits + 63 : lineBits) >> 6));
    auto line_words = [&]() { return game_div(static_cast<int32_t>(local(kPixelBytesAt)), kTileSize); };
    const int32_t halfLines = (lines + (lines < 0 ? 1 : 0)) >> 1;
    set(0, static_cast<uint32_t>(line_words() - 1));
    const int32_t bytesPerPixel = (bitsPerPixel < 0 ? bitsPerPixel + 7 : bitsPerPixel) >> 3;
    set_local(kRowBytesAt, multiply_32(width, static_cast<uint32_t>(bytesPerPixel)));

    // Line layout: half the lines (rounded towards zero) and the row's 32-bit words + 1 at +8, or all the lines and
    // 1; the field offsets are 0 and one row either way.
    auto fields = [&](bool half) {
        if (half) {
            set(4, static_cast<uint32_t>(halfLines));
            store<uint32_t>(kOffsetFirst, 0);
            store<uint32_t>(kOffsetSecond, local(kRowBytesAt));
            set(8, static_cast<uint32_t>(line_words() + 1));
        } else {
            set(4, static_cast<uint32_t>(lines));
            store<uint32_t>(kOffsetFirst, 0);
            store<uint32_t>(kOffsetSecond, local(kRowBytesAt));
            set(8, 1);
        }
    };
    if (scan == 1)
        fields((flags() & kFixedBase) != 0);
    else if ((flags() & kBit0) != 0)
        fields(false);
    else
        fields((flags() & kFixedBase) != 0);
    set(4, get(4) - 1);

    if (sixthArgument != 0) {
        store<uint32_t>(kOptionFlags, load<uint32_t>(kOptionFlags) | 1);
        set(12, 1);
        set_local(kRowBytesAt, 2);
        set(4, get(4) - 1);
        if ((flags() & kBit0) != 0) {
            set(16, 1025);
        } else {
            const uint32_t group = flags() & kGroupMask;
            if (group == 100 || group == 104 || group == 36 || group == 40) {
                set(16, (flags() & kTimingPair) == kTimingPair ? timing(kTimingAAt) : 1025);
                set(8, static_cast<uint32_t>(line_words() + 1));
            } else if (group == 96 || group == 64 || group == 68 || group == 32 || group == 0 || group == 4) {
                store<uint32_t>(kOffsetFirst, 0);
                store<uint32_t>(kOffsetSecond, 0);
                set(16, (flags() & kTimingPair) == kTimingPair ? timing(kTimingBAt) : 2048);
                set(8, 1);
            }
        }
    } else {
        set(12, 0);
        if (uses_half_lines()) {
            set(16, (flags() & kTimingPair) == kTimingPair ? timing(kTimingBAt) : 2048);
            store<uint32_t>(kOffsetFirst, 0);
            store<uint32_t>(kOffsetSecond, 0);
            set(8, 1);
            set(4, get(4) - 1);
        } else if ((flags() & kBit0) != 0) {
            set(16, 1024);
        } else if ((flags() & kFixedBase) != 0) {
            set(16, (flags() & kTimingPair) == kTimingPair ? timing(kTimingAAt) : 1025);
            set(4, get(4) - 1);
        } else if ((flags() & kTimingPair) == kTimingPair) {
            set(16, timing(kTimingAAt));
            set(4, get(4) - 1);
        } else {
            set(16, 1024);
        }
        set_local(kRowBytesAt, 1);
    }

    set(20, 64);
    set(24, 128);
    const int32_t tilesAcross = game_div(static_cast<int32_t>(width), kTileSize);
    store<uint32_t>(kTilesX, multiply_32(local(kRowBytesAt), static_cast<uint32_t>(tilesAcross)));
    const uint32_t fieldLines = multiply_32(fieldFactor, static_cast<uint32_t>(lines));
    const uint32_t scaledLines = multiply_32(fieldLines, local(kLineFactorAt));
    const int32_t tileRows = game_div(static_cast<int32_t>(scaledLines), kTileSize);
    store<uint32_t>(kTilesY, static_cast<uint32_t>(tileRows) + local(kTileRowExtraAt));
    if (load<uint32_t>(kTilesY) > kMaxTileRow) store<uint32_t>(kTilesY, kMaxTileRow);
    set(76, 9);
    set(72, 6);
    set(80, bitsPerPixel == 16 ? 8 : 11);
    set(88, 0);
    set(84, width - 1);
    set(96, 0);
    set(92, static_cast<uint32_t>((uses_half_lines() ? halfLines : lines) - 1));

    {
        const GuestFrame arguments(kBlockBytes);
        copy_words_unrolled(arguments[0], block, kBlockBytes);
        call_game(kParamsToShadows);
    }
    store<uint32_t>(kClearA, 0);
    store<uint32_t>(kClearB, 0);
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C059B20, pvr_build_display_params, game::gfx::pvr_build_display_params)
