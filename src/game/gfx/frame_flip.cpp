// The frame flip: hands the finished tile accelerator lists of the current slot to the hardware, waits for the
// previous render to finish and, when the display changes, reprograms the frame buffer registers.
//
// The frame slots and their states are the ones of pvr_frame_events.cpp (state per slot at 0C23A9A8, the filling
// slot at 0C23A9B8/0C23A9C0). The two render-done waits call the wait callback (0C23A8C4, empty by default) with the
// return addresses of the original's calls: src/port/idle.cpp lets time pass only for calls from those two sites.
#include "abi.h"
#include "guest.h"
#include "ta.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kFlipDisabled = 0x0C18AB78;      // 1: flip without rendering (only the display registers)
constexpr uint32_t kRenderEnabled = 0x0C23A9A0;     // 0: mark the slot done without sending anything
constexpr uint32_t kFillingSlot = 0x0C23A9B8;       // slot counter (0..3) the tile accelerator fills
constexpr uint32_t kSlotStates = 0x0C23A9A8;        // int state per slot
constexpr uint32_t kCurrentSlot = 0x0C23A9C0;
constexpr uint32_t kRenderPending = 0x0C23A9D0;     // cleared by the render-done interrupt
constexpr uint32_t kRenderPendingAlt = 0x0C23A9D8;
constexpr uint32_t kWaitCount = 0x0C23A9CC;         // counted up by the interrupt handlers while we wait
constexpr uint32_t kListEndPending = 0x0C23A868;
constexpr uint32_t kRenderBusy = 0x0C23A864;
constexpr uint32_t kListsDone = 0x0C23A9C8, kListsExpected = 0x0C23A9C4, kListsPerFrame = 0x0C23AAC4;
constexpr uint32_t kFrameTimes = 0x0C23AB64;        // +4 cleared, +72 the timer at the flip
constexpr uint32_t kTimerCount = 0xFFD8000C;        // TMU channel 0 count
constexpr uint32_t kFlipOptions = 0x0C23AA7C, kStoreQueueFlip = 0x20;
constexpr uint32_t kListParity = 0x0C23AA80;        // which half of the per-slot list tables is in use
constexpr uint32_t kListSources = 0x0C23A9DC;       // u32 source address per slot and parity (16-byte rows)
constexpr uint32_t kListSizes = 0x0C23AA2C;         // u32 list size per slot and parity
constexpr uint32_t kWaitCallback = 0x0C23A8C4;      // {function, argument}
constexpr uint32_t kWaitLimitBase = 0x0C23A880, kWaitLimitExtra = 0x0C23A884;
constexpr uint32_t kTimeoutWaitLimit = 20;
constexpr uint32_t kDisplayRegisters = 0x0C23AAD4;  // per buffer parity (32-byte rows): +0 292, +4 300, +8 356,
                                                    // +12 296, +16 304
constexpr uint32_t kStoreQueue = 0xE0000000, kQueueAddressControl0 = 0xFF000038, kQueueAddressControl1 = 0xFF00003C;
constexpr uint32_t kFlipCommand = 0x0C12B264;       // the 16 bytes sent through the store queue in that mode
constexpr uint32_t kTaFifo = 0x10000000;
constexpr uint32_t kSendBlockFull = 256;            // ta_dma_send_block: the queue was full, send again

// PVR register ids (pvr_write_reg / pvr_read_reg take the offset from 005F8000).
constexpr uint32_t kSoftResetRegister = 8;
constexpr uint32_t kFbReadStart1 = 292, kFbReadStart2 = 300, kFbReadControl = 296, kFbReadSize = 304;
constexpr uint32_t kFbReadStartOffset = 356, kSpgLoadRegister = 324, kSpgLoadValue = 0x80000000;
constexpr uint32_t kRenderTimeoutEvent = 4;

constexpr uint32_t kSqCopyWords = 0x0C058A3E;
constexpr uint32_t kTaFlushPendingListsExcept = 0x0C04BAE0;
constexpr uint32_t kTaDmaSendBlock = 0x0C0546A0;
constexpr uint32_t kGfxIndirectDispatch = 0x0C0579E8;
constexpr uint32_t kPvrWriteReg = 0x0C058AC4, kPvrReadReg = 0x0C058AF6;

// The original's two calls of the wait callback, by the address after each call.
constexpr uint32_t kFirstWaitReturn = 0x0C04BD40, kTimeoutWaitReturn = 0x0C04BD80;

void call_wait_callback(uint32_t returnAddress) {
    const uint32_t savedReturn = g_cpu.pr;
    call_game_returning_to(returnAddress, load<uint32_t>(kWaitCallback), load<uint32_t>(kWaitCallback + 4));
    g_cpu.pr = savedReturn;
}

// Calls the wait callback until the render-done interrupt clears kRenderPending; true when the wait count the
// interrupt handlers advance exceeded `limit` first (`limit` is re-read after each call when it is a function).
// The interrupt the wait is for is taken in the callback, and the exception entry saves the interrupted registers
// into the context slot; so the registers are the original's there: r12 = r13 = 0 and r14 = 1 (r11 = 20 in the
// timeout wait), r3 the callback record, r2 the callback, r0/r1 the original's last loads, T clear. (The first wait's
// first call keeps the r0 the path before left.)
template <typename Limit>
bool wait_for_render(uint32_t returnAddress, uint32_t loopHead, Limit limit) {
    if (load<uint32_t>(kRenderPending) == 0) return false;
    Sh4Ctx& cpu = g_cpu;
    const bool timeoutWait = returnAddress == kTimeoutWaitReturn;
    LentRegister r11(11, timeoutWait ? 20 : cpu.r[11]), r12(12, 0), r13(13, 0), r14(14, 1);
    for (bool first = true;; first = false) {
        if (timeoutWait) {
            cpu.r[0] = kRenderPending;
            cpu.r[1] = first ? load<uint32_t>(kRenderPending) : load<uint32_t>(kWaitCount);
        } else {
            if (!first) cpu.r[0] = kWaitLimitExtra;
            cpu.r[1] = kWaitCount;
        }
        cpu.r[3] = kWaitCallback;
        cpu.r[2] = load<uint32_t>(kWaitCallback);
        cpu.t = 0;
        call_wait_callback(returnAddress);
        const uint32_t bound = limit();
        if (load<uint32_t>(kWaitCount) > bound) return true;
        if (load<uint32_t>(kRenderPending) == 0) return false;
        loop_back_edge(loopHead);
    }
}

void write_display_registers(uint32_t parity) {
    const uint32_t row = kDisplayRegisters + 32 * parity;
    call_game(kPvrWriteReg, kSoftResetRegister, 1u);
    call_game(kPvrWriteReg, kSoftResetRegister, 0u);
    call_game(kPvrWriteReg, kFbReadStart1, load<uint32_t>(row + 0));
    call_game(kPvrWriteReg, kFbReadStart2, load<uint32_t>(row + 4));
    call_game(kPvrWriteReg, kFbReadControl, load<uint32_t>(row + 12));
    call_game(kPvrWriteReg, kFbReadSize, load<uint32_t>(row + 16));
    call_game(kPvrWriteReg, kFbReadStartOffset, load<uint32_t>(row + 8));
    call_game(kPvrWriteReg, kSpgLoadRegister, kSpgLoadValue);
    call_game(kPvrReadReg, kSpgLoadRegister);
}

}  // namespace

// pvr_flip_wait: returns 0. The original keeps eight registers and an 8-byte local area on the stack; the second
// local word holds the parity of the next slot, and the first one is handed to ta_dma_send_block as its fifth
// argument.
uint32_t pvr_flip_wait() {
    Sh4Ctx& cpu = g_cpu;
    GuestFrame frame(40);
    store<uint32_t>(frame[36], cpu.r[14]);
    store<uint32_t>(frame[32], cpu.r[13]);
    store<uint32_t>(frame[28], cpu.r[12]);
    store<uint32_t>(frame[24], cpu.r[11]);
    store<uint32_t>(frame[20], cpu.r[10]);
    store<uint32_t>(frame[16], cpu.r[9]);
    store<uint32_t>(frame[12], cpu.r[8]);
    store<uint32_t>(frame[8], cpu.pr);

    if (load<uint32_t>(kFlipDisabled) == 0) {
        if (load<uint32_t>(kRenderEnabled) == 0) {
            store<uint32_t>(kSlotStates + 4 * load<uint32_t>(kFillingSlot), 1);
            store<uint32_t>(kRenderPending, 1);
        } else {
            store<uint32_t>(kFrameTimes + 72, load<uint32_t>(kTimerCount));
            const uint32_t slot = load<uint32_t>(kFillingSlot);
            store<uint32_t>(kCurrentSlot, slot);
            store<uint32_t>(kListEndPending, 1);
            store<uint32_t>(kListsDone, 0);
            store<uint32_t>(kListsExpected, load<uint32_t>(kListsPerFrame));
            store<uint32_t>(kRenderPending, 1);
            store<uint32_t>(kFrameTimes + 4, 0);
            store<uint32_t>(kSlotStates + 4 * slot, 2);
            if (load<uint32_t>(kFlipOptions) & kStoreQueueFlip) {
                store<uint32_t>(kQueueAddressControl0, 16);
                store<uint32_t>(kQueueAddressControl1, 16);
                call_game(kSqCopyWords, kStoreQueue, kFlipCommand, 4u);
                if (ta_native_enabled() && ta_fifo_destination(ta_queue_destination(kStoreQueue)))
                    ta_native_end_of_list_direct();   // the direct list's end, as a value
                else
                    mem_pref(kStoreQueue);
                call_game(kTaFlushPendingListsExcept, load<uint32_t>(kListParity));
            } else {
                const uint32_t row = 16 * load<uint32_t>(kListParity);
                const uint32_t source = kListSources + 4 * load<uint32_t>(kFillingSlot) + row;
                const uint32_t size = kListSizes + 4 * load<uint32_t>(kFillingSlot) + row;
                for (;;) {
                    uint32_t result;
                    {
                        PushedWords localArea{frame[0]};
                        result = call_game<uint32_t>(kTaDmaSendBlock, kTaFifo, load<uint32_t>(source),
                                                     load<uint32_t>(size) + 32, 16u);
                    }
                    if (result != kSendBlockFull) break;
                    loop_back_edge(0x0C04BD0E);
                }
                call_game(kTaFlushPendingListsExcept, load<uint32_t>(kListParity));
            }
        }
    }

    store<uint32_t>(kWaitCount, 0);
    const bool timedOut = wait_for_render(kFirstWaitReturn, 0x0C04BD38, [] {
        return load<uint32_t>(kWaitLimitBase) + load<uint32_t>(kWaitLimitExtra) + 1;
    });
    if (timedOut) {
        // The render did not finish in time: wait a little longer, then report the timeout.
        store<uint32_t>(kRenderBusy, 0);
        store<uint32_t>(kWaitCount, 0);
        if (wait_for_render(kTimeoutWaitReturn, 0x0C04BD78, [] { return kTimeoutWaitLimit; }))
            call_game(kGfxIndirectDispatch, kRenderTimeoutEvent);
    }

    store<uint32_t>(kFillingSlot, load<uint32_t>(kFillingSlot) + 1);
    store<uint32_t>(kFillingSlot, load<uint32_t>(kFillingSlot) & 3);
    store<uint32_t>(kSlotStates + 4 * load<uint32_t>(kFillingSlot), 0);
    if (load<uint32_t>(kRenderEnabled) == 1 || load<uint32_t>(kFlipDisabled) == 1) {
        store<uint32_t>(frame[4], load<uint32_t>(kFillingSlot) & 1);
        write_display_registers(load<uint32_t>(frame[4]));
        store<uint32_t>(kListsDone, 0);
        store<uint32_t>(kListsExpected, load<uint32_t>(kListsPerFrame));
        if (load<uint32_t>(kFlipDisabled) != 0) {
            store<uint32_t>(kCurrentSlot, load<uint32_t>(kFillingSlot));
            store<uint32_t>(kSlotStates + 4 * load<uint32_t>(kFillingSlot), 2);
            store<uint32_t>(kListEndPending, 1);
            store<uint32_t>(kRenderPendingAlt, 1);
        }
    }
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C04BBE0, pvr_flip_wait, game::gfx::pvr_flip_wait)
