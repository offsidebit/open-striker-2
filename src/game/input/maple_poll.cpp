// The Maple driver's per-vblank poll (maple_poll_frame_state, tail-called by maple_vblank_handler): latches the
// video position the DMA sampled, restarts a pending DMA, reports bus errors to the error callback and begins the
// next frame.
//
// The original keeps its constants and pointers in r10..r14 across its calls (r12 = the error register, later the
// begin-frame result); the rewrite keeps them there the same way and restores the caller's values on return.
#include "abi.h"
#include "guest.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kDriverStarted = 0x0C1B1F18;
constexpr uint32_t kCurrentPort = 0x0C1B1F1C;       // index of the halfword slots written below
constexpr uint32_t kDmaRestartAddress = 0x0C1B1F24;  // written to SB_MDSTAR when a restart is pending
constexpr uint32_t kDmaRestartPending = 0x0C1B1F28;
constexpr uint32_t kFrameCount = 0x0C1B1F2C;        // frames queued for the last DMA
constexpr uint32_t kLastFrameNumber = 0x0C1B1F30;
constexpr uint32_t kFrameNumber = 0x0C1B1F34;
constexpr uint32_t kSampledPosition = 0x0C1B1F38;   // horizontal, vertical (10 bits each)
constexpr uint32_t kFrameInFlight = 0x0C1B1F4C;
constexpr uint32_t kErrorCallback = 0x0C1B1CD0;     // word: callback(1, code, driver word +8, detail), or 0

// The driver's counters (0x0C1B1C98).
constexpr uint32_t kCounters = 0x0C1B1C98;
constexpr uint32_t kFramesBegun = 0, kDriverWord = 8, kBeginFailures = 16;
constexpr uint32_t kErrorCounts = 28;               // four words, one per error bit (bit 11 down to bit 8)
constexpr uint32_t kPortPositions = 44, kPortStates = 52;  // halfword per port

constexpr uint32_t kMapleDmaPosition = 0xA05F80C4;  // SB_MSHTCL: latched position, low and high 10 bits
constexpr uint32_t kMapleDmaStart = 0xA05F8040;     // SB_MDSTAR
constexpr uint32_t kMapleDmaTrigger = 0xA05F80E8;   // SB_MSYS... bit 3 cleared to restart
constexpr uint32_t kMapleErrors = 0xA05F6908;       // SB_ISTERR: Maple error bits 8..11, written back to clear
constexpr uint32_t kVideoPosition = 0xA05F810C;     // SPG_STATUS: current scan line in the low 10 bits
constexpr uint32_t kPositionMask = 1023;
constexpr uint32_t kMapleErrorBits = 0xF00;

constexpr uint32_t kServicePoll = 0x0C030EEC;       // maple_service_poll
constexpr uint32_t kBeginFrame = 0x0C03D4B2;        // maple_begin_frame: < 0 on error
constexpr uint32_t kSnapshotPorts = 0x0C030A46;     // maple_snapshot_ports

// r10..r14 as the caller had them, put back on return (the original pops them).
class CalleeSavedRegisters {
public:
    CalleeSavedRegisters() {
        for (int i = 0; i < 5; ++i) saved_[i] = g_cpu.r[10 + i];
    }
    ~CalleeSavedRegisters() {
        for (int i = 0; i < 5; ++i) g_cpu.r[10 + i] = saved_[i];
    }
    CalleeSavedRegisters(const CalleeSavedRegisters&) = delete;
    CalleeSavedRegisters& operator=(const CalleeSavedRegisters&) = delete;

private:
    uint32_t saved_[5];
};

// Calls the error callback, if one is set, with error `code` and `detail`.
void report_error(int32_t code, uint32_t detail) {
    if (load<uint32_t>(kErrorCallback) == 0) return;
    const uint32_t callback = load<uint32_t>(kErrorCallback);
    call_game(callback, 1u, static_cast<uint32_t>(code), load<uint32_t>(kCounters + kDriverWord), detail);
}

// maple_poll_frame_state: nothing before the driver is started (returns 0). Otherwise records the frame number,
// latches the sampled position when frames were queued, restarts a pending DMA, and then either - after Maple bus
// errors - counts and reports each error bit (codes -2..-5 with the error register), clears them and services the
// bus before beginning the frame (failure: code -6), or begins the frame directly and stamps the port's slots
// (failure: services the bus, counts it, code -7). Returns maple_begin_frame's result.
int32_t poll_frame_state() {
    constexpr uint32_t kFrameBytes = 24;  // r14..r10 and pr
    const CalleeSavedRegisters calleeSaved;
    GuestFrame frame(kFrameBytes);
    for (int reg = 14, offset = 20; reg >= 10; --reg, offset -= 4) store<uint32_t>(frame[offset], g_cpu.r[reg]);
    store<uint32_t>(frame[0], g_cpu.pr);
    if (load<uint32_t>(kDriverStarted) == 0) return 0;

    store<uint32_t>(kLastFrameNumber, load<uint32_t>(kFrameNumber) - 1);
    store<uint32_t>(kFrameNumber, 0);
    if (load<uint32_t>(kFrameCount) != 0) {
        store<uint32_t>(kSampledPosition, load<uint32_t>(kMapleDmaPosition) & kPositionMask);
        store<uint32_t>(kSampledPosition + 4, (load<uint32_t>(kMapleDmaPosition) >> 16) & kPositionMask);
    }
    store<uint32_t>(kFrameCount, 0);
    if (load<uint32_t>(kDmaRestartPending) != 0) {
        store<uint32_t>(kMapleDmaStart, load<uint32_t>(kDmaRestartAddress));
        store<uint32_t>(kMapleDmaTrigger, load<uint32_t>(kMapleDmaTrigger) & ~8u);
        store<uint32_t>(kDmaRestartPending, 0);
    }

    g_cpu.r[10] = kPositionMask;
    g_cpu.r[11] = 0;
    g_cpu.r[12] = kMapleErrors;
    g_cpu.r[13] = kErrorCallback;
    g_cpu.r[14] = kCounters;
    int32_t result;
    if ((load<uint32_t>(kMapleErrors) & kMapleErrorBits) != 0) {
        for (uint32_t i = 0; i < 4; ++i) {
            if ((load<uint32_t>(kMapleErrors) & (0x800u >> i)) == 0) continue;
            const uint32_t count = kCounters + kErrorCounts + 4 * i;
            store<uint32_t>(count, load<uint32_t>(count) + 1);
            if (load<uint32_t>(kErrorCallback) == 0) continue;
            const uint32_t callback = load<uint32_t>(kErrorCallback);
            const uint32_t errors = load<uint32_t>(kMapleErrors);
            call_game(callback, 1u, static_cast<uint32_t>(-2 - static_cast<int32_t>(i)),
                      load<uint32_t>(kCounters + kDriverWord), errors);
        }
        store<uint32_t>(kMapleErrors, kMapleErrorBits);
        call_game(kServicePoll);
        result = call_game<int32_t>(kBeginFrame);
        g_cpu.r[12] = static_cast<uint32_t>(result);
        if (result >= 0)
            call_game(kSnapshotPorts);
        else
            report_error(-6, static_cast<uint32_t>(result));
        return result;
    }

    result = call_game<int32_t>(kBeginFrame);
    g_cpu.r[12] = static_cast<uint32_t>(result);
    if (result >= 0) {
        store<uint32_t>(kFrameInFlight, 0);
        store<uint16_t>(kCounters + kPortStates + 2 * load<uint32_t>(kCurrentPort), 0);
        const uint32_t positionSlot = kCounters + kPortPositions + 2 * load<uint32_t>(kCurrentPort);
        store<uint16_t>(positionSlot, static_cast<uint16_t>(load<uint32_t>(kVideoPosition) & kPositionMask));
        call_game(kSnapshotPorts);
        store<uint32_t>(kCounters + kFramesBegun, load<uint32_t>(kCounters + kFramesBegun) + 1);
    } else {
        call_game(kServicePoll);
        store<uint32_t>(kCounters + kBeginFailures, load<uint32_t>(kCounters + kBeginFailures) + 1);
        report_error(-7, static_cast<uint32_t>(result));
    }
    return result;
}

}  // namespace
}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C030C44, maple_poll_frame_state, game::input::poll_frame_state)
