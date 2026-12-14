// Software-projected lines (pitch markings and debug lines): the start of a line batch, the clip loop, and the
// float-to-packed colour conversion the line and quad paths use.
#include "abi.h"
#include "guest.h"
#include "ta.h"

namespace vs2::game::gfx {
namespace {

// Screen bounds for the line clipper, in units of the projected w (outcodes multiply them by the point's w).
constexpr uint32_t kClipRight = 0x0C1B1700;    // +width / 2
constexpr uint32_t kClipTop = 0x0C1B1704;      // +height / 2
constexpr uint32_t kClipLeft = 0x0C1B1708;     // -1 - width / 2
constexpr uint32_t kClipBottom = 0x0C1B170C;   // -1 - height / 2

// Cohen-Sutherland outcode bits (gfx_line_outcode).
constexpr uint32_t kOutLeft = 1, kOutRight = 2, kOutBottom = 4, kOutTop = 8;

// Converts like the compiler's float -> unsigned int: values at or above 2^31 (and NaN) are first moved down by
// 2^32, then truncated; the bit pattern of the signed result is the unsigned value.
uint32_t float_to_unsigned(float value) {
    constexpr float kTwoTo31 = 2147483648.0f;
    float limit = kTwoTo31;
    if (!(limit > value)) {
        limit += limit;
        value -= limit;
    }
    return op_ftrc(value);
}

// Unsigned clamp to one colour byte: a negative component truncates to a huge unsigned value and clamps to 255.
uint32_t clamp_channel(uint32_t channel) {
    constexpr uint32_t kChannelMax = 255;
    return channel > kChannelMax ? kChannelMax : channel;
}

}  // namespace

// Packs four float colour components in [0, 1] into an 0xAARRGGBB word: each is scaled by 255, converted to an
// unsigned integer and clamped (unsigned) to 255. Components slightly below zero truncate to 0; those at or
// below -1/255 wrap to a large unsigned value and clamp to 255, as in the original.
uint32_t pack_color_argb(float alpha, float red, float green, float blue) {
    constexpr float kChannelScale = 255.0f;
    const uint32_t a = clamp_channel(float_to_unsigned(alpha * kChannelScale));
    const uint32_t r = clamp_channel(float_to_unsigned(red * kChannelScale));
    const uint32_t g = clamp_channel(float_to_unsigned(green * kChannelScale));
    const uint32_t b = clamp_channel(float_to_unsigned(blue * kChannelScale));
    return (((a << 8 | r) << 8 | g) << 8) | b;
}

// Begins a batch of software-projected lines: derives the clip bounds and the screen centre from the viewport
// size, patches the polygon header selected by `flags` bit 0 (list 0 or list 2), points the store queues
// at the list's tile accelerator address and sends the 32-byte header through them. Returns the next store-queue
// address, where the caller streams the line vertices.
uint32_t gfx_begin_lines(uint32_t flags) {
    constexpr uint32_t kViewportWidth = 0x0C18A8B4, kViewportHeight = 0x0C18A8B8;
    constexpr uint32_t kScreenCentre = 0x0C18A938;          // centre x; centre y (negated) 20 bytes on
    constexpr uint32_t kScreenCentreY = kScreenCentre + 20;
    constexpr uint32_t kListAddresses = 0x0C20F398;         // pointer to the per-list TA addresses
    constexpr uint32_t kSecondListOffset = 8;               // the third 4-byte entry (list 2)
    constexpr uint32_t kFirstHeader = 0x0C18AAF8, kSecondHeader = 0x0C18AB18;   // 8-word polygon headers
    constexpr uint32_t kModeFieldMask = 0xFFFCFFFF;         // clears header bits 16-17
    constexpr uint32_t kModeField = 0x0C18A618;             // global word shifted into the header from bit 16
    constexpr uint32_t kHeaderFixedBits = 0x008C0000;
    constexpr uint32_t kQueueAreaControl0 = 0xFF000038, kQueueAreaControl1 = 0xFF00003C;
    constexpr uint32_t kQueueAddressMask = 0x03FFFFFF, kStoreQueueArea = 0xE0000000;
    constexpr uint32_t kHeaderWords = 8, kStoreQueueBytes = 32;
    constexpr uint32_t kFlushStoreQueue = 0x0C0375AA;       // store_queue_flush: pref @address
    constexpr uint32_t kUseSecondList = 1;
    constexpr float kHalf = 0.5f, kMinusOne = -1.0f;
    constexpr uint32_t kFrameBytes = 8;   // saved r14 and pr

    store<float>(kClipRight, load<float>(kViewportWidth) * kHalf);
    store<float>(kClipTop, load<float>(kViewportHeight) * kHalf);
    store<float>(kClipLeft, kMinusOne - load<float>(kClipRight));
    store<float>(kClipBottom, kMinusOne - load<float>(kClipTop));
    store<float>(kScreenCentre, load<float>(kClipRight));
    store<float>(kScreenCentreY, -load<float>(kClipTop));

    const uint32_t lists = load<uint32_t>(kListAddresses);
    uint32_t header, listAddress;
    if (flags & kUseSecondList) {
        header = kSecondHeader;
        listAddress = load<uint32_t>(lists + kSecondListOffset);
    } else {
        listAddress = load<uint32_t>(lists);
        header = kFirstHeader;
    }
    store<uint32_t>(header, load<uint32_t>(header) & kModeFieldMask);
    const uint32_t modeBits = load<uint32_t>(kModeField) << 16 | kHeaderFixedBits;
    store<uint32_t>(header, load<uint32_t>(header) | modeBits);

    // The store queues take address bits 26-28 from QACR0/1 (written with bits 24-31 of the target here).
    const uint32_t areaBits = listAddress >> 16 >> 8;
    store<uint32_t>(kQueueAreaControl0, areaBits);
    store<uint32_t>(kQueueAreaControl1, areaBits);
    const uint32_t queue = (listAddress & kQueueAddressMask) | kStoreQueueArea;
    for (uint32_t i = 0; i < kHeaderWords; ++i) store<uint32_t>(queue + 4 * i, load<uint32_t>(header + 4 * i));

    GuestFrame frame(kFrameBytes);
    const uint32_t destination = ta_queue_destination(queue);
    const bool fifo = ta_fifo_destination(destination);
    const uint32_t control = load<uint32_t>(header);
    const bool twoBlocks = (control & 0x40) ? ((control >> 4) & 3) == 2 : ((control >> 4) & 3) == 2 && (control & 4);
    if (ta_native_enabled() && !twoBlocks && (fifo || ta_ram_destination(destination))) {
        // The header as values; the flush call's only effect, its interrupt safe point, is kept.
        const TaHeader native{control, load<uint32_t>(header + 4), load<uint32_t>(header + 8),
                              load<uint32_t>(header + 12), false, {}};
        if (fifo)
            ta_native_header_direct(native);
        else
            ta_native_run_header(destination, native);
        RC_CHECK(&g_cpu, kFlushStoreQueue);
    } else {
        call_game(kFlushStoreQueue, queue);
    }
    return queue + kStoreQueueBytes;
}

// Clips the line between the projected points `start` and `end` (x, y, w floats) against the screen, moving the
// outside endpoint onto the crossed bound until both are inside (returns 1) or both lie beyond the same bound
// (returns 0). The start point is clipped first.
int32_t gfx_clip_line(uint32_t start, uint32_t end) {
    constexpr uint32_t kOutcode = 0x0C02D7B0;            // gfx_line_outcode(point)
    constexpr uint32_t kClipToVertical = 0x0C02D870;     // (start, end, point to move, bound x)
    constexpr uint32_t kClipToHorizontal = 0x0C02D900;   // (start, end, point to move, bound y)
    constexpr uint32_t kFrameBytes = 32;                 // seven saved registers and pr
    GuestFrame frame(kFrameBytes);
    for (;;) {
        const uint32_t startCode = call_game<uint32_t>(kOutcode, start);
        const uint32_t endCode = call_game<uint32_t>(kOutcode, end);
        if (startCode & endCode) return 0;
        if (startCode == 0 && endCode == 0) return 1;
        const uint32_t code = startCode != 0 ? startCode : endCode;
        const uint32_t outside = startCode == 0 ? end : start;
        if (code & kOutLeft) {
            call_game(kClipToVertical, start, end, outside, load<float>(kClipLeft));
        } else if (code & kOutRight) {
            call_game(kClipToVertical, start, end, outside, load<float>(kClipRight));
        } else if (code & kOutBottom) {
            call_game(kClipToHorizontal, start, end, outside, load<float>(kClipBottom));
        } else if (code & kOutTop) {
            call_game(kClipToHorizontal, start, end, outside, load<float>(kClipTop));
        }
        // Any other code (the outcode never produces one) just retests, as the original does.
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C02D100, gfx_pack_color_argb, game::gfx::pack_color_argb)
VS2_GAME_FUNCTION(0x0C02D6C0, gfx_begin_lines, game::gfx::gfx_begin_lines)
VS2_GAME_FUNCTION(0x0C02D990, gfx_clip_line, game::gfx::gfx_clip_line)
