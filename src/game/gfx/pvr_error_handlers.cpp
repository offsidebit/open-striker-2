// The tile accelerator's error interrupts (system bus SB_ISTERR bits 1, 2 and 3) and what the frame code does about
// them: each handler acknowledges its bit and counts it; an overflow of one of the two buffers of a frame slot
// moves the boundary between them (gfx_frame_dispatch_step) or, when it cannot, reports event 3 through the
// callback at 0C23A8CC (gfx_indirect_dispatch_pointer). That callback's default (the SDK's) paints the border
// a colour per kind and hangs.
//
// The handlers run from the interrupt path; their status write stays where the original has it.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kErrorStatus = 0xA05F6908;   // SB_ISTERR (write 1 to acknowledge)
constexpr uint32_t kErrorBit1 = 0x2, kErrorBit2 = 0x4, kErrorBit3 = 0x8;

constexpr uint32_t kEventCallback = 0x0C23A8CC;   // pointer: the callback event codes are reported to
constexpr uint32_t kEventFlags = 0x0C23A90C;      // bit n: run Kamui callback n
constexpr uint32_t kEventBit4 = 0x10;
constexpr uint32_t kRenderStarted = 0x0C23ABB8;
constexpr uint32_t kSlotStates = 0x0C23A9A8, kCurrentSlot = 0x0C23A9C0;
constexpr int32_t kSlotOverflowed = -3;
constexpr uint32_t kDirection = 0x0C23AB08;       // 1: buffer boundaries may move
constexpr uint32_t kReportOverflow = 3;           // the event code reported when a boundary cannot move

constexpr uint32_t kDispatchStep = 0x0C058534;    // gfx_frame_dispatch_step(kind)
constexpr uint32_t kIndirectDispatch = 0x0C0579E8;   // gfx_indirect_dispatch_pointer(code)
constexpr uint32_t kDmaKeyIdle = 0x0C0549F8;      // ta_dma_key_idle(key): 1 when nothing tagged with it is pending
constexpr uint32_t kDmaKey = 0x0C23AA84;
constexpr uint32_t kDmaBusy = 13;

// The counters of the frame code (0C23AB64).
constexpr uint32_t kCounters = 0x0C23AB64;
constexpr uint32_t kKind1Count = 16, kKind0Count = 20;   // overflows of each kind since its boundary last moved
constexpr uint32_t kBit3Count = 28, kBit2Count = 32;             // error interrupts taken
constexpr uint32_t kSlotLimits = 36;                             // one word per slot

// Two frame slots, 32 bytes apart, with the two boundary words gfx_frame_dispatch_step moves.
constexpr uint32_t kSlotStride = 32, kSlotCount = 2;
constexpr uint32_t kLowerStart = 0x0C23AAD4, kLowerEnd = 0x0C23AAD8, kUpperEnd = 0x0C23AAE0, kUpperStart = 0x0C23AAE4;

uint32_t counter(uint32_t field) { return load<uint32_t>(kCounters + field); }
void set_counter(uint32_t field, uint32_t value) { store<uint32_t>(kCounters + field, value); }

}  // namespace

// gfx_indirect_dispatch_pointer: reports `code` to the callback at 0C23A8CC. The original pushes r4 and pops it
// in the jump's delay slot, so the word is left just below the stack pointer.
uint32_t gfx_indirect_dispatch_pointer(uint32_t code) {
    store<uint32_t>(g_cpu.r[15] - 4, code);
    return tail_call_game<uint32_t>(load<uint32_t>(kEventCallback), code);
}

// gfx_ta_dma_key_idle_wait: 0 when no tile accelerator DMA tagged with the frame's key is pending, else 13.
uint32_t gfx_ta_dma_key_idle_wait() {
    GuestFrame frame(4);   // pr
    return call_game<int32_t>(kDmaKeyIdle, load<uint32_t>(kDmaKey)) == 1 ? 0 : kDmaBusy;
}

// gfx_frame_dispatch_step: after a buffer overflow of `kind` 0 or 1, moves the boundary of each frame slot's two
// buffers if there is room, else reports event 3 while the matching counter says so. Returns 0. The original keeps
// seven registers, pr and a loop counter on the stack (36 bytes).
uint32_t gfx_frame_dispatch_step(uint32_t kind) {
    constexpr uint32_t kGrowStep = 8192, kShrinkStep = 2048;
    constexpr uint32_t kLowerMargin = 192, kUpperMargin = 320;
    constexpr uint32_t kShrinkReportAbove = 10;
    GuestFrame frame(36);
    if (kind == 0) {
        for (uint32_t i = 0;;) {
            const uint32_t slot = kSlotStride * i;
            if (load<uint32_t>(kUpperStart + slot) + kGrowStep < load<uint32_t>(kLowerStart + slot) - kLowerMargin) {
                store<uint32_t>(kUpperStart + slot, load<uint32_t>(kUpperStart + slot) + kGrowStep);
                store<uint32_t>(kLowerEnd + slot, load<uint32_t>(kUpperStart + slot) + kLowerMargin);
                set_counter(kKind0Count, 0);
            } else if (counter(kKind0Count) > 0) {
                call_game(kIndirectDispatch, kReportOverflow);
            }
            if (++i >= kSlotCount) break;
            loop_back_edge(0x0C0585A8);
        }
    } else if (kind == 1) {
        store<uint32_t>(frame[0], 0u);   // the loop counter
        for (uint32_t i = 0;;) {
            const uint32_t slot = kSlotStride * i;
            if (load<uint32_t>(kLowerEnd + slot) - kShrinkStep > load<uint32_t>(kUpperEnd + slot) + kUpperMargin) {
                const uint32_t limit = load<uint32_t>(kCounters + kSlotLimits + 4 * i);
                if (limit < load<uint32_t>(kLowerEnd + slot) - kShrinkStep) {
                    store<uint32_t>(kLowerEnd + slot, load<uint32_t>(kLowerEnd + slot) - kShrinkStep);
                    store<uint32_t>(kUpperStart + slot, load<uint32_t>(kLowerEnd + slot) - kLowerMargin);
                }
                set_counter(kKind1Count, 0);
            } else if (counter(kKind1Count) > kShrinkReportAbove) {
                call_game(kIndirectDispatch, kReportOverflow);
            }
            store<uint32_t>(frame[0], ++i);
            if (i >= kSlotCount) break;
            loop_back_edge(0x0C0585F2);
        }
    }
    return 0;
}

// gfx_vblank_set_mode4 (SB_ISTERR bit 2): acknowledges it, counts it, marks the slot being rendered as overflowed
// and, when boundaries may move, counts again and moves them (kind 0). Returns 0.
uint32_t gfx_ta_error_bit2() {
    store<uint32_t>(kErrorStatus, kErrorBit2);
    set_counter(kBit2Count, counter(kBit2Count) + 1);
    store<int32_t>(kSlotStates + 4 * load<uint32_t>(kCurrentSlot), kSlotOverflowed);
    if (load<int32_t>(kDirection) == 1) {
        set_counter(kKind0Count, counter(kKind0Count) + 1);
        GuestFrame frame(4);   // pr
        call_game(kDispatchStep, 0u);
    }
    return 0;
}

// gfx_vblank_set_mode8 (SB_ISTERR bit 3): acknowledges it, counts it and, when boundaries may move, counts again
// and moves them (kind 1). Returns 0.
uint32_t gfx_ta_error_bit3() {
    store<uint32_t>(kErrorStatus, kErrorBit3);
    set_counter(kBit3Count, counter(kBit3Count) + 1);
    if (load<int32_t>(kDirection) == 1) {
        set_counter(kKind1Count, counter(kKind1Count) + 1);
        GuestFrame frame(4);   // pr
        call_game(kDispatchStep, 1u);
    }
    return 0;
}

// gfx_vblank_set_mode2 (SB_ISTERR bit 1): acknowledges it; when no render had started, raises event bit 4. Clears
// the render-started word and returns 0.
uint32_t gfx_ta_error_bit1() {
    store<uint32_t>(kErrorStatus, kErrorBit1);
    if (load<uint32_t>(kRenderStarted) == 0) store<uint32_t>(kEventFlags, load<uint32_t>(kEventFlags) | kEventBit4);
    store<uint32_t>(kRenderStarted, 0u);
    return 0;
}

// The colour of each event kind (1..4) the two border routines below paint: blue, red, green, magenta. Any other
// kind leaves the colour slot as it was.
uint32_t border_colour(uint32_t kind, uint32_t previous) {
    switch (kind) {
        case 1: return 0xFF0000FF;
        case 2: return 0xFFFF0000;
        case 3: return 0xFF00FF00;
        case 4: return 0xFFFF00FF;
        default: return previous;
    }
}

// Writes the colour in the slot at r14 to PVR register 0x40 (the border colour) - pvr_set_reg_0x40 takes it pushed
// on the stack - and stops: the originals end in a branch to themselves, the interrupt safe point at `loopHead`.
[[noreturn]] void paint_border_and_hang(Sh4Ctx& cpu, uint32_t returnAddress, uint32_t loopHead) {
    constexpr uint32_t kSetRegister0x40 = 0x0C04AF56;
    const uint32_t colour = load<uint32_t>(cpu.r[14]);
    cpu.r[2] = colour;
    cpu.r[3] = kSetRegister0x40;
    cpu.r[15] -= 4;
    store<uint32_t>(cpu.r[15], colour);
    jump_to_subroutine(kSetRegister0x40, returnAddress);
    cpu.r[15] += 4;
    for (;;) loop_back_edge(loopHead);
}

// gfx_pvr_set_reg_0x40_dispatch (the SDK's default event callback): paints the border by event kind `r4` and hangs.
// Its 4-byte frame is the colour slot, addressed through r14 (which it does not save).
NeverReturns gfx_border_colour_hang(Sh4Ctx& cpu) {
    cpu.r[15] -= 4;
    cpu.r[14] = cpu.r[15];
    cpu.r[0] = cpu.r[4];
    store<uint32_t>(cpu.r[14], border_colour(cpu.r[4], load<uint32_t>(cpu.r[14])));
    paint_border_and_hang(cpu, 0x0C04A0EC, 0x0C04A0EE);
}

// gfx_select_border_colour_by_index: the same with a frame of its own - r14 and pr saved, the kind at @(0,r15) and
// the colour slot above it.
NeverReturns gfx_select_border_colour_by_index(Sh4Ctx& cpu) {
    cpu.r[15] -= 4;
    store<uint32_t>(cpu.r[15], cpu.r[14]);
    cpu.r[15] -= 4;
    store<uint32_t>(cpu.r[15], cpu.pr);
    cpu.r[15] -= 8;
    cpu.r[0] = cpu.r[4];
    store<uint32_t>(cpu.r[15], cpu.r[4]);
    cpu.r[14] = cpu.r[15] + 4;
    store<uint32_t>(cpu.r[14], border_colour(cpu.r[4], load<uint32_t>(cpu.r[14])));
    paint_border_and_hang(cpu, 0x0C026B4C, 0x0C026B4E);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0579E8, gfx_indirect_dispatch_pointer, game::gfx::gfx_indirect_dispatch_pointer)
VS2_GAME_FUNCTION(0x0C0501BC, gfx_ta_dma_key_idle_wait, game::gfx::gfx_ta_dma_key_idle_wait)
VS2_GAME_FUNCTION(0x0C058534, gfx_frame_dispatch_step, game::gfx::gfx_frame_dispatch_step)
VS2_GAME_FUNCTION(0x0C058696, gfx_vblank_set_mode4, game::gfx::gfx_ta_error_bit2)
VS2_GAME_FUNCTION(0x0C0586CA, gfx_vblank_set_mode8, game::gfx::gfx_ta_error_bit3)
VS2_GAME_FUNCTION(0x0C0586F2, gfx_vblank_set_mode2, game::gfx::gfx_ta_error_bit1)
VS2_GAME_FUNCTION(0x0C04A0B4, gfx_pvr_set_reg_0x40_dispatch, game::gfx::gfx_border_colour_hang)
VS2_GAME_FUNCTION(0x0C026AE0, gfx_select_border_colour_by_index, game::gfx::gfx_select_border_colour_by_index)
