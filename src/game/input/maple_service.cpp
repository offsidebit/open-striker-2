// The Maple driver's service poll (maple_service_poll): receives the frames of the last DMA, stamps the frame
// buffer with the video position, kicks the next DMA when frames are queued and runs the completion callbacks of
// the finished requests.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::input {
namespace {

// Driver counters (the 56-byte block maple_vblank_handler also counts in).
class MapleCounters : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t polls() const { return load<uint32_t>(at(4)); }             // completed service polls
    void set_polls(uint32_t n) const { store<uint32_t>(at(4), n); }
    uint32_t vblanks() const { return load<uint32_t>(at(8)); }           // every vertical blank
    // Per frame buffer (0/1): the video position stamp written here, and the halfword factor it uses.
    uint32_t stamp_address(uint32_t buffer) const { return at(48 + 2 * buffer); }
    int16_t stamp_factor(uint32_t buffer) const { return load<int16_t>(at(52 + 2 * buffer)); }
};
constexpr uint32_t kCounters = 0x0C1B1C98;

constexpr uint32_t kServiceActive = 0x0C1B1F20;    // word: 1 while the poll runs (vblank work suspended)
constexpr uint32_t kCurrentBuffer = 0x0C1B1F1C;    // word: frame buffer in use, toggles 0/1 every poll
constexpr uint32_t kFrameCount = 0x0C1B1F2C;       // word: number of frames queued for the next DMA
constexpr uint32_t kSavedDmaAddress = 0x0C1B1F24;  // word: the DMA address register before the restart
constexpr uint32_t kDmaStarted = 0x0C1B1F28;       // word
constexpr uint32_t kDmaStarts = 0x0C1B1F48;        // word: DMA restarts counter
constexpr uint32_t kErrorCallback = 0x0C1B1CD0;    // word: callback(2, -8, vblank count, error), or 0
constexpr uint32_t kQueueHook = 0x0C1B1CD4;        // word: hook deciding whether frames are queued, or 0
constexpr uint32_t kRequestTable = 0x0C1B1CD8;     // 48 request slots of 12 bytes
constexpr uint32_t kRequestSlots = 48;
constexpr uint32_t kRequestSlotSize = 12;

// A request slot: the request's port and argument, and its completion callback (0 = slot free).
class RequestSlot : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t port() const { return load<uint32_t>(at(0)); }
    uint32_t argument() const { return load<uint32_t>(at(4)); }
    uint32_t callback() const { return load<uint32_t>(at(8)); }
    void set_callback(uint32_t v) const { store<uint32_t>(at(8), v); }
};

// Context fields (see MapleContext).
constexpr uint32_t kCtxDmaAddress = 4028;          // word: address of the next DMA command list (0 = none)
constexpr uint32_t kCtxPollPending = 4328;         // word: the poll must run again

// Video and Maple registers.
constexpr uint32_t kSpgStatus = 0xA05F810C;        // bits 0..9: current scan line
constexpr uint32_t kSpgVblank = 0xA05F80DC;
constexpr uint32_t kLineMask = 1023;
constexpr uint32_t kMapleDmaAddress = 0xA05F8040;
constexpr uint32_t kMapleControl = 0xA05F80E8;
constexpr uint32_t kMapleControlStart = 0x8;

constexpr uint32_t kCheckReady = 0x0C03D682;       // maple_check_ready() -> 0.. ready, -2 busy, other < 0 error
constexpr uint32_t kFrameReceive = 0x0C03D6DA;     // mpdrv_frame_recv_main()
constexpr uint32_t kSnapshotPorts = 0x0C030A46;    // maple_snapshot_ports()
constexpr uint32_t kSetBusyFlag = 0x0C03D6C4;      // maple_set_busy_flag()
constexpr uint32_t kStatusWord = 0x0C03DA14;       // maple_get_status_word()
constexpr uint32_t kCountQueued = 0x0C030E22;      // sub_0c030e22() -> frames queued
constexpr uint32_t kRequestDone =
    0x0C03111E;      // maple_device_entry_word32_equals_thunk(port, argument) -> nonzero when done
constexpr uint32_t kTouchRequest = 0x0C031102;     // maple_touch_request_entry(port)
constexpr uint32_t kPortEntry = 0x0C0310EE;        // maple_get_port_entry(port)

constexpr int32_t kNotReadyBusy = -2;
constexpr uint32_t kErrorCallbackKind = 2;
constexpr int32_t kErrorCallbackCode = -8;

}  // namespace

// One service poll. Returns maple_check_ready's result: on -2 (busy) only the context's pending flag is raised
// (the active flag stays set), on another negative value the error callback runs.
int32_t service_poll() {
    GuestFrame frame(36);  // seven saved registers, the return address and one local word
    const MapleCounters counters(kCounters);
    store<uint32_t>(kServiceActive, 1);
    const int32_t ready = call_game<int32_t>(kCheckReady);
    if (ready == kNotReadyBusy) {
        store<uint32_t>(MapleContext::current().address() + kCtxPollPending, 1);
        return ready;
    }

    if (ready < 0) {
        const uint32_t callback = load<uint32_t>(kErrorCallback);
        if (callback != 0) {
            call_game<uint32_t>(callback, kErrorCallbackKind, kErrorCallbackCode, counters.vblanks(), ready);
        }
    } else {
        call_game<void>(kFrameReceive);

        // Stamp the buffer with the video position: scan line + SPG_VBLANK's low bits * the buffer's factor
        // (an unsigned 16-bit multiply).
        const uint32_t buffer = load<uint32_t>(kCurrentBuffer);
        const uint32_t line = load<uint32_t>(kSpgStatus) & kLineMask;
        const uint32_t vblank = load<uint32_t>(kSpgVblank) & kLineMask;
        const uint32_t product =
            multiply_u16(vblank, static_cast<uint32_t>(static_cast<int32_t>(counters.stamp_factor(buffer))));
        store<uint16_t>(counters.stamp_address(buffer), static_cast<uint16_t>(line + product));

        call_game<void>(kSnapshotPorts);
        call_game<void>(kSetBusyFlag);
        if (call_game<uint32_t>(kStatusWord) != 0) {
            // The hook (never registered by the game: its setter 0C031780 has no callers) can veto the recount.
            const uint32_t hook = load<uint32_t>(kQueueHook);
            if (hook == 0 || call_game<uint32_t>(hook) != 0) {
                store<uint32_t>(kFrameCount, call_game<uint32_t>(kCountQueued));
            }
            if (load<uint32_t>(MapleContext::current().address() + kCtxDmaAddress) != 0 &&
                load<uint32_t>(kFrameCount) != 0) {
                // Restart the Maple DMA on the next command list.
                store<uint32_t>(kSavedDmaAddress, load<uint32_t>(kMapleDmaAddress));
                store<uint32_t>(kMapleDmaAddress, load<uint32_t>(MapleContext::current().address() + kCtxDmaAddress));
                store<uint32_t>(kMapleControl, load<uint32_t>(kMapleControl) | kMapleControlStart);
                store<uint32_t>(kDmaStarted, 1);
                store<uint32_t>(kDmaStarts, load<uint32_t>(kDmaStarts) + 1);
            }
        }

        // Completion callbacks: callback(port, argument, port entry, request entry), the slot freed first.
        for (uint32_t i = 0; i < kRequestSlots; ++i) {
            const RequestSlot slot(kRequestTable + i * kRequestSlotSize);
            if (slot.callback() == 0) continue;
            if (call_game<uint32_t>(kRequestDone, slot.port(), slot.argument()) == 0) continue;
            const uint32_t callback = slot.callback();
            store<uint32_t>(frame[0], callback);
            slot.set_callback(0);
            uint32_t request, port_entry;
            {
                // The original keeps the callback, then the request entry, pushed across these two calls.
                const PushedWords saved_callback{load<uint32_t>(frame[0])};
                request = call_game<uint32_t>(kTouchRequest, slot.port());
                const PushedWords saved_request{request};
                port_entry = call_game<uint32_t>(kPortEntry, slot.port());
            }
            call_game<uint32_t>(callback, slot.port(), slot.argument(), port_entry, request);
        }
        store<uint32_t>(MapleContext::current().address() + kCtxPollPending, 0);
        store<uint32_t>(kCurrentBuffer, load<uint32_t>(kCurrentBuffer) ^ 1);
        counters.set_polls(counters.polls() + 1);
    }
    store<uint32_t>(kServiceActive, 0);
    return ready;
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C030EEC, maple_service_poll, game::input::service_poll)
