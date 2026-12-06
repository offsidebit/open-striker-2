// Building the 63-word timing description pvr_set_video_timing takes by value (see video_timing.cpp for the
// fields) for the two timing choices gfx_apply_display_config programs: 2 (0C05A400) and 0 (0C05A744). Both fill
// the description in their own frame from the display flags at 0C23A67C, set the vertical position words at
// 0C23A974..0C23A97C, copy the description to the stack bottom (mem_copy_words_unrolled) and call
// pvr_set_video_timing. Words they do not set keep whatever the frame held, as in the originals.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kDisplayFlags = 0x0C23A67C;
constexpr uint32_t kFlagSingle = 0x1, kFlagsDouble = 0x2C, kFlagVgaPair = 0x42, kFlagNoFieldDelay = 0x10;
constexpr uint32_t kFlagShortVblank = 0x20;
constexpr uint32_t kAllocMode = 0x0C23A65C;         // 6: the mode with a fifth list
constexpr uint32_t kCableKind = 0x0C23A68C;         // index into the two tables below
constexpr uint32_t kStartLineTable = 0x0C12B770;    // five words
constexpr uint32_t kVerticalOffsets = 0x0C23AB34;   // one word per cable kind
constexpr uint32_t kVerticalCentre = 0x0C23A974, kBorderLines = 0x0C23A978, kVerticalBase = 0x0C23A97C;

constexpr uint32_t kDescriptionBytes = 252;
constexpr uint32_t kCopyWords = 0x0C02FBD0;         // mem_copy_words_unrolled: r0 bytes from r2 to r1
constexpr uint32_t kSetVideoTiming = 0x0C05A120;    // pvr_set_video_timing(description by value)

uint32_t flags() { return load<uint32_t>(kDisplayFlags); }
// The "double" timing: no single flag and one of 0x2C set.
bool double_timing() { return (flags() & kFlagSingle) != 1 && (flags() & kFlagsDouble) != 0; }

// A signed word halved toward zero (cmp/gt, addc, shar).
uint32_t half(uint32_t value) {
    const int32_t v = static_cast<int32_t>(value);
    return static_cast<uint32_t>((v + (v < 0 ? 1 : 0)) >> 1);
}

// The description's word `index` at `description`.
void set(uint32_t description, uint32_t index, uint32_t value) { store<uint32_t>(description + 4 * index, value); }

// The common end: the vertical centre (half the vblank end plus the base) and the border lines, then the copy of
// the description to the stack bottom and the call.
void program_timing(uint32_t description) {
    store<uint32_t>(kVerticalCentre, half(load<uint32_t>(description + 12)) + load<uint32_t>(kVerticalBase));
    store<uint32_t>(kBorderLines, load<uint32_t>(description + 12));
    GuestFrame argument(kDescriptionBytes);
    g_cpu.r[0] = kDescriptionBytes;
    g_cpu.r[1] = argument[0];
    g_cpu.r[2] = description;
    call_game(kCopyWords);
    call_game(kSetVideoTiming);
}

}  // namespace

// gfx_apply_video_timing (timing choice 2). The frame: r14 and pr over 272 bytes, the description at +20 and a
// five-word scratch table at +0.
void gfx_apply_video_timing() {
    GuestFrame frame(280);
    const uint32_t d = frame[20];
    const bool twice = double_timing();
    set(d, 2, 863);
    set(d, 0, 141);
    set(d, 1, 843);
    set(d, 6, 63);
    set(d, 5, twice ? 624 : 312);
    set(d, 3, double_timing() ? 44 : 22);
    set(d, 4, double_timing() ? 620 : 308);
    set(d, 29, (flags() & kFlagShortVblank) ? 308 : 310);
    set(d, 30, 21);
    set(d, 8, double_timing() ? 362 : 799);
    set(d, 9, double_timing() ? 31 : 15);
    set(d, 7, double_timing() ? 5 : 3);
    set(d, 12, double_timing() ? 1 : 0);
    set(d, 13, 0);
    set(d, 14, 0);
    set(d, 15, 0);
    set(d, 16, 0);
    set(d, 17, double_timing() ? 0 : 2);
    set(d, 28, load<int32_t>(kAllocMode) == 6 ? 22 : 63);
    set(d, 27, (flags() & kFlagNoFieldDelay) ? 0 : 1);
    set(d, 10, 0);
    set(d, 11, 1);
    set(d, 18, 1);
    set(d, 19, 0);
    set(d, 20, 0);
    set(d, 21, 0);
    set(d, 22, 0);
    set(d, 23, 0);
    set(d, 26, 0);
    set(d, 24, 0);
    set(d, 25, 240);
    set(d, 62, 174);
    if ((flags() & kFlagVgaPair) == kFlagVgaPair) {
        for (uint32_t i = 0; i < 5; ++i) store<uint32_t>(frame[4 * i], load<uint32_t>(kStartLineTable + 4 * i));
        set(d, 61, load<uint32_t>(frame[0] + 4 * load<uint32_t>(kCableKind)));
        uint32_t field1 = load<uint32_t>(d + 4 * 61);
        if (double_timing()) field1 -= 1;
        set(d, 60, field1);
        store<uint32_t>(kVerticalBase, half(load<uint32_t>(kVerticalOffsets + 4 * load<uint32_t>(kCableKind))));
    } else {
        set(d, 60, double_timing() ? 45 : 46);
        set(d, 61, 46);
        store<uint32_t>(kVerticalBase, 240u);
    }
    program_timing(d);
}

// gfx_apply_video_timing_tail (timing choice 0). The frame: r14 and pr over the 252-byte description.
void gfx_apply_video_timing_tail() {
    GuestFrame frame(260);
    const uint32_t d = frame[0];
    set(d, 2, 857);
    set(d, 5, double_timing() ? 524 : 262);
    set(d, 0, 126);
    set(d, 1, 837);
    set(d, 3, double_timing() ? 36 : 18);
    set(d, 4, double_timing() ? 516 : 258);
    set(d, 6, 63);
    set(d, 29, (flags() & kFlagShortVblank) ? 260 : 258);
    set(d, 30, 21);
    set(d, 7, double_timing() ? 6 : 3);
    set(d, 8, double_timing() ? 364 : 793);
    set(d, 9, double_timing() ? 31 : 15);
    set(d, 10, 1);
    set(d, 11, 0);
    set(d, 12, double_timing() ? 1 : 0);
    set(d, 13, 0);
    set(d, 14, 0);
    set(d, 15, 0);
    set(d, 16, 0);
    set(d, 17, 0);
    set(d, 28, load<int32_t>(kAllocMode) == 6 ? 22 : 31);
    set(d, 27, (flags() & kFlagNoFieldDelay) ? 0 : 1);
    set(d, 18, 1);
    set(d, 19, 0);
    set(d, 20, 0);
    set(d, 21, 0);
    set(d, 22, 0);
    set(d, 23, 0);
    set(d, 26, 0);
    set(d, 62, 164);
    set(d, 25, 480);
    set(d, 24, 0);
    set(d, 60, double_timing() ? 18 : 17);
    set(d, 61, 18);
    store<uint32_t>(kVerticalBase, 240u);
    program_timing(d);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C05A400, gfx_apply_video_timing, game::gfx::gfx_apply_video_timing)
VS2_GAME_FUNCTION(0x0C05A744, gfx_apply_video_timing_tail, game::gfx::gfx_apply_video_timing_tail)
