// Katana Maple driver: starting the DMA transfer of one frame of commands.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "records.h"

namespace vs2::game::input {
namespace {

constexpr uint32_t kBusyByteHolder = 0x0C052610;   // word: address of the byte used as a busy lock
constexpr uint32_t kBusyMessage = 0x0C12A818;      // message handed to the fatal-error reporter
constexpr uint32_t kReportError = 0x0C03D820;      // takes a message pointer on the stack
constexpr uint32_t kDispatchRequests = 0x0C03D3B0; // maple_dispatch_port_requests()
constexpr uint32_t kPhysicalAddress = 0x0C03ECC6;  // maple_mask_addr_28(address)
constexpr uint32_t kTimeoutSetting = 0x0C12A580;   // word: the bus time-out setting, scaled by 1000 / 20 for the register

// Driver context words.
constexpr uint32_t kTimeoutRequested = 4012;       // the time-out setting to use (0: the hardware default)
constexpr uint32_t kTimeoutApplied = 4016;
constexpr uint32_t kSystemTimeout = 4288;          // time-out field of the system register (bits 16..31)
constexpr uint32_t kSystemBits = 4304;             // the rest of the system register
constexpr uint32_t kBuffers = 4264;                // two command buffers, used alternately
constexpr uint32_t kCurrentBuffer = 4272;
constexpr uint32_t kWritePosition = 4044;         // word: start of the last command (the next write position while 4056 is 0)
constexpr uint32_t kBufferIndex = 4280;            // word: 0 or 1
constexpr uint32_t kReplyBank = 4276;              // word: 0 or 1, the reply bank being filled
constexpr uint32_t kLastCommandWords = 4056, kQueuedBytes = 4060;
constexpr uint32_t kPortRecordBytes = 44;
constexpr int32_t kPortCount = 24;

constexpr uint32_t kDefaultTimeout = 0xC3500000;   // 50000, in the system register's time-out field
constexpr int32_t kTimeoutScale = 1000, kTimeoutDivisor = 20;

// Maple DMA registers.
constexpr uint32_t kDmaCommandTable = 4;           // MDSTAR
constexpr uint32_t kDmaEnable = 20;                // MDEN
constexpr uint32_t kDmaStart = 24;                 // MDST: bit 0 set while a transfer runs
constexpr uint32_t kDmaSystem = 128;               // MSYS

// Per-port command state: the command of the frame just sent moves to the "previous" fields.
class PortRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void start_frame() const {
        store<int8_t>(at(7), load<int8_t>(at(6)));
        store<int8_t>(at(6), 0);
        store<uint32_t>(at(28), load<uint32_t>(at(24)));
        store<uint32_t>(at(24), 0);
    }
};

constexpr int32_t kErrorNotReady = -3, kErrorDmaBusy = -1, kErrorLocked = -2;

uint32_t context() { return load<uint32_t>(kMapleContextPointer); }
// The Maple DMA registers (the context's DMA state word).
uint32_t dma_registers() { return MapleContext::current().dma_state(); }
uint32_t buffer(uint32_t index) { return load<uint32_t>(context() + kBuffers + 4 * index); }

}  // namespace

// maple_begin_frame: when the driver is ready and no transfer runs, takes the bus lock, applies a changed time-out
// (DMA disabled meanwhile), queues the ports' requested commands, points the DMA at the current command buffer and
// starts it, then switches to the other buffer and reply bank and moves every active port's command to its
// "previous" fields. Returns 0, -3 (not ready), -1 (transfer running) or -2 (lock taken: reported, with
// `reporter_argument` - whatever the caller left in the first argument register - handed on).
int32_t maple_begin_frame(uint32_t reporter_argument) {
    GuestFrame frame(20);  // four saved registers and the return address
    // The context's stop flag word doubles as the ready flag: 1 between frames, cleared once a frame is started.
    if (MapleContext::current().stop_flag() != 1) return kErrorNotReady;
    if ((load<uint32_t>(dma_registers() + kDmaStart) & 1) != 0) return kErrorDmaBusy;

    const uint32_t lock = load<uint32_t>(kBusyByteHolder);
    const uint8_t previousLock = load<uint8_t>(lock);
    store<uint8_t>(lock, previousLock | 0x80);
    if (previousLock != 0) {
        const PushedWords message{kBusyMessage};
        call_game<void>(kReportError, reporter_argument);
        return kErrorLocked;
    }

    if (load<uint32_t>(context() + kTimeoutRequested) != load<uint32_t>(context() + kTimeoutApplied)) {
        store<uint32_t>(context() + kTimeoutApplied, load<uint32_t>(context() + kTimeoutRequested));
        if (load<uint32_t>(context() + kTimeoutRequested) != 0) {
            const uint32_t scaled = multiply_32(load<uint32_t>(kTimeoutSetting), kTimeoutScale);
            store<uint32_t>(context() + kSystemTimeout,
                            static_cast<uint32_t>(game_div(static_cast<int32_t>(scaled), kTimeoutDivisor)) << 16);
        } else {
            store<uint32_t>(context() + kSystemTimeout, kDefaultTimeout);
        }
        store<uint32_t>(dma_registers() + kDmaEnable, 0);
        const uint32_t system = load<uint32_t>(context() + kSystemTimeout) | load<uint32_t>(context() + kSystemBits);
        store<uint32_t>(dma_registers() + kDmaSystem, system);
        store<uint32_t>(dma_registers() + kDmaEnable, 1);
    }
    call_game<void>(kDispatchRequests);

    store<uint32_t>(context() + kCurrentBuffer, buffer(load<uint32_t>(context() + kBufferIndex)));
    const uint32_t commandTable = dma_registers() + kDmaCommandTable;
    store<uint32_t>(commandTable,
                    call_game<uint32_t>(kPhysicalAddress, buffer(load<uint32_t>(context() + kBufferIndex))));
    store<uint32_t>(dma_registers() + kDmaStart, 1);
    store<uint32_t>(context() + kLastCommandWords, 0);
    store<uint32_t>(context() + kBufferIndex, load<uint32_t>(context() + kBufferIndex) ^ 1);
    store<uint32_t>(context() + kWritePosition, buffer(load<uint32_t>(context() + kBufferIndex)));
    store<uint32_t>(context() + kReplyBank, load<uint32_t>(context() + kReplyBank) ^ 1);
    store<uint32_t>(context() + kQueuedBytes, 0);

    for (int32_t port = 0; port < kPortCount; ++port) {
        if (MapleContext::current().port_active_signed(static_cast<uint32_t>(port)) == 0) continue;
        PortRecord(MapleContext::current().port_table() + kPortRecordBytes * static_cast<uint32_t>(port)).start_frame();
    }
    MapleContext::current().set_stop_flag(0);
    store<uint8_t>(load<uint32_t>(kBusyByteHolder), 0);
    return 0;
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C03D4B2, maple_begin_frame, game::input::maple_begin_frame)
