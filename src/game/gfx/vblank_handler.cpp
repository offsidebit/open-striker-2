// The PVR interrupt handler of the frame code: reads the normal and error interrupt status of the system bus,
// acknowledges and handles each pending source in a fixed order, then runs the Kamui callbacks of the events the
// sources raised (bit per event in 0C23A90C).
//
// It runs from the interrupt path, so the status reads, the acknowledging writes and the register writes stay in the
// original's order. It does not use the FPU (it can be entered with FPSCR.SZ set).
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kNormalStatus = 0xA05F6900;     // SB_ISTNRM (write 1 to acknowledge)
constexpr uint32_t kErrorStatus = 0xA05F6908;      // SB_ISTERR
constexpr uint32_t kRenderDone = 0x4, kRenderDoneAll = 0x7;   // bits 0..2: render done (video, ISP, TSP)
constexpr uint32_t kVblankIn = 0x8, kHblankIn = 0x20, kYuvDone = 0x40, kTaDmaEnd = 0x80000;
constexpr uint32_t kListEndOpaque = 0x80, kListEndOpaqueModifier = 0x100, kListEndTranslucent = 0x200;
constexpr uint32_t kListEndTranslucentModifier = 0x400, kListEndPunchThrough = 0x200000;
constexpr uint32_t kErrorBit4 = 0x4, kErrorBit8 = 0x8, kErrorBit2 = 0x2;

constexpr uint32_t kEventFlags = 0x0C23A90C;       // bit n: run callback n
constexpr uint32_t kRenderBusy = 0x0C23A864;
constexpr uint32_t kFrameTimes = 0x0C23AB64;       // +0 cleared, +24 cleared, +64 start, +68 render time
constexpr uint32_t kTimerCount = 0xFFD8000C;       // TMU channel 0 count (counts down)
constexpr uint32_t kPendingFbWrite = 0x0C23A9D4;   // frame buffer write registers to load after this render
constexpr uint32_t kSlotStates = 0x0C23A9A8, kCurrentSlot = 0x0C23A9BC;
constexpr int32_t kSlotRendered = 5;
constexpr uint32_t kRenderedCount = 0x0C23ABB4;
constexpr uint32_t kListsDone = 0x0C23A9C8, kListsExpected = 0x0C23A9C4;
constexpr uint32_t kDmaControl2 = 0xFFA0002C;      // CHCR2
constexpr uint32_t kCallbacks = 0x0C23A88C;        // {function, argument} per event
constexpr int32_t kCallbackCount = 10;

// The frame buffer write registers and their shadows.
constexpr uint32_t kFbWriteControl = 0xA05F8048, kFbWriteStride = 0xA05F804C;
constexpr uint32_t kFbClipX = 0xA05F8068, kFbClipY = 0xA05F806C;
constexpr uint32_t kFbWriteControlShadow = 0x0C23A928, kFbWriteStrideShadow = 0x0C23A920;
constexpr uint32_t kFbClipXShadow = 0x0C23A910, kFbClipYShadow = 0x0C23A914;

constexpr uint32_t kPvrVblankInHandler = 0x0C0580C0;
constexpr uint32_t kGfxIndirectDispatch = 0x0C0579E8;
constexpr uint32_t kTaDmaStartNext = 0x0C0548C0;
constexpr uint32_t kTaPlaceBackgroundPolygon = 0x0C05841E;
constexpr uint32_t kVblankSetMode4 = 0x0C058696, kVblankSetMode8 = 0x0C0586CA, kVblankSetMode2 = 0x0C0586F2;
constexpr uint32_t kKmiExCallBackFunc = 0x0C058A54;

void set_event(uint32_t bits) { store<uint32_t>(kEventFlags, load<uint32_t>(kEventFlags) | bits); }

// A handler that returns an event code for the dispatcher (0: nothing to report).
void run_and_dispatch(uint32_t handler) {
    const uint32_t event = call_game<uint32_t>(handler);
    if (event != 0) call_game(kGfxIndirectDispatch, event);
}

// The end of one tile accelerator list: counts it and, when every list of the frame has ended, places the
// background polygon.
void list_end(uint32_t status, uint32_t source, uint32_t listBit) {
    if ((status & source) == 0) return;
    store<uint32_t>(kNormalStatus, source);
    store<uint32_t>(kListsDone, load<uint32_t>(kListsDone) | listBit);
    if (load<uint32_t>(kListsExpected) == load<uint32_t>(kListsDone)) call_game(kTaPlaceBackgroundPolygon);
}

}  // namespace

// gfx_vblank_frame_handler: returns 0. The original keeps seven registers and pr on the stack.
uint32_t vblank_frame_handler() {
    Sh4Ctx& cpu = g_cpu;
    GuestFrame frame(32);
    store<uint32_t>(frame[28], cpu.r[14]);
    store<uint32_t>(frame[24], cpu.r[13]);
    store<uint32_t>(frame[20], cpu.r[12]);
    store<uint32_t>(frame[16], cpu.r[11]);
    store<uint32_t>(frame[12], cpu.r[10]);
    store<uint32_t>(frame[8], cpu.r[9]);
    store<uint32_t>(frame[4], cpu.r[8]);
    store<uint32_t>(frame[0], cpu.pr);

    const uint32_t status = load<uint32_t>(kNormalStatus);
    if (status & kVblankIn) run_and_dispatch(kPvrVblankInHandler);
    if (status & kHblankIn) {
        store<uint32_t>(kNormalStatus, kHblankIn);
        set_event(4);
    }
    if (status & kRenderDone) {
        store<uint32_t>(kNormalStatus, kRenderDoneAll);
        store<uint32_t>(kRenderBusy, 0);
        store<uint32_t>(kFrameTimes, 0);
        const uint32_t now = load<uint32_t>(kTimerCount);
        store<uint32_t>(kFrameTimes + 68, load<uint32_t>(kFrameTimes + 64) - now);
        if (load<uint32_t>(kPendingFbWrite) != 0) {
            store<uint32_t>(kPendingFbWrite, 0);
            store<uint32_t>(kFrameTimes + 24, 0);
            store<uint32_t>(kFbWriteControl, load<uint32_t>(kFbWriteControlShadow));
            store<uint32_t>(kFbWriteStride, load<uint32_t>(kFbWriteStrideShadow));
            store<uint32_t>(kFbClipX, load<uint32_t>(kFbClipXShadow));
            store<uint32_t>(kFbClipY, load<uint32_t>(kFbClipYShadow));
        } else {
            store<int32_t>(kSlotStates + 4 * load<uint32_t>(kCurrentSlot), kSlotRendered);
        }
        set_event(1);
        store<uint32_t>(kRenderedCount, 0);
    }
    if (status & kTaDmaEnd) {
        store<uint32_t>(kDmaControl2, load<uint32_t>(kDmaControl2) & ~3u);
        store<uint32_t>(kNormalStatus, kTaDmaEnd);
        call_game(kTaDmaStartNext);
    }
    if (status & kYuvDone) {
        store<uint32_t>(kNormalStatus, kYuvDone);
        set_event(0x40);
    }
    list_end(status, kListEndOpaque, 1);
    list_end(status, kListEndOpaqueModifier, 2);
    list_end(status, kListEndTranslucent, 4);
    list_end(status, kListEndTranslucentModifier, 8);
    list_end(status, kListEndPunchThrough, 0x10);

    const uint32_t errors = load<uint32_t>(kErrorStatus);
    if (errors & kErrorBit4) run_and_dispatch(kVblankSetMode4);
    if (errors & kErrorBit8) run_and_dispatch(kVblankSetMode8);
    if (errors & kErrorBit2) run_and_dispatch(kVblankSetMode2);

    for (int32_t event = 0; event < kCallbackCount; ++event) {
        loop_back_edge(0x0C058994);
        const uint32_t bit = 1u << event;
        if ((load<uint32_t>(kEventFlags) & bit) == 0) continue;
        store<uint32_t>(kEventFlags, load<uint32_t>(kEventFlags) & ~bit);
        const uint32_t callback = kCallbacks + 8 * static_cast<uint32_t>(event);
        call_game(kKmiExCallBackFunc, load<uint32_t>(callback), load<uint32_t>(callback + 4));
    }
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C058710, gfx_vblank_frame_handler, game::gfx::vblank_frame_handler)
