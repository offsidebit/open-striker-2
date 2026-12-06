// Starting an asynchronous sector read of an open file into a buffer of any alignment: file_read_start_aligned
// (file_read_aligned.cpp) without the alignment check, with read mode 0 instead of the request's own.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

// File request fields (see file_read_aligned.cpp).
constexpr uint32_t kFirstSector = 8;         // u32
constexpr uint32_t kSectorCount = 16;        // u32 sectors in the file
constexpr uint32_t kPosition = 20;           // u32 sectors already read
constexpr uint32_t kWord24 = 24;             // u32, cleared when a read is started or there is nothing to read
constexpr uint32_t kQueuedSectors = 28;      // u32
constexpr uint32_t kReadResult = 60;         // u32 what the device's read entry returned
constexpr uint32_t kFlag72 = 72, kFlag74 = 74;   // u16, both set to 1 when a read starts
constexpr uint32_t kOpen = 76;               // s16, zero for a closed request
constexpr uint32_t kStatus = 80;             // u16: 1 idle, 2 reading

constexpr uint32_t kServerCurrentRequest = 28;   // server context: the request being served (0 when idle)
constexpr uint32_t kServerHandlers = 12;         // server context: the device's handler table
constexpr uint32_t kHandlerRead = 4, kHandlerPoll = 64;

constexpr uint16_t kIdle = 1, kReading = 2;
constexpr int32_t kErrorClosed = -10;
constexpr uint32_t kReadMode = 0;

uint32_t request_handler(uint32_t request, uint32_t entry) {
    return load<uint32_t>(load<uint32_t>(load<uint32_t>(request) + kServerHandlers) + entry);
}

void set_request_idle(uint32_t request) {
    store<uint32_t>(request + kWord24, 0);
    store<uint16_t>(request + kStatus, kIdle);
}

}  // namespace

// gdfs_start_request_device_slot_04 @0C021708: starts reading up to `sectors` sectors of the file `request` from its
// current position into `buffer`, clamped to the end of the file. Returns the sectors queued, 0 when the server is
// busy, nothing is left or the device refused, and -10 for a closed request. The device is called with all
// interrupts masked; the interrupt level is restored afterwards.
int32_t read_start_unaligned(uint32_t request, uint32_t sectors, uint32_t buffer) {
    GuestFrame frame(24);   // r11..r14, pr and the saved level
    if (request == 0 || load<int16_t>(request + kOpen) == 0) return kErrorClosed;
    if (load<uint32_t>(load<uint32_t>(request) + kServerCurrentRequest) != 0) return 0;
    const uint32_t first = load<uint32_t>(request + kFirstSector);
    const uint32_t start = load<uint32_t>(request + kPosition) + first;
    const uint32_t end = first + load<uint32_t>(request + kSectorCount);
    if (static_cast<int32_t>(start) >= static_cast<int32_t>(end)) {
        set_request_idle(request);
        return 0;
    }
    uint32_t count = sectors;
    if (static_cast<int32_t>(count + start) > static_cast<int32_t>(end)) count = end - start;
    if (count == 0) {
        set_request_idle(request);
        return 0;
    }

    store<uint32_t>(frame[0], (get_sr(&g_cpu) >> kInterruptMaskShift) & 15);
    set_sr(&g_cpu, (get_sr(&g_cpu) & ~kInterruptMaskBits) | kInterruptMaskBits);
    const uint32_t queued = call_game<uint32_t>(request_handler(request, kHandlerRead), start, count, buffer, kReadMode);
    if (queued != 0) {
        store<uint32_t>(request + kReadResult, queued);
        store<uint32_t>(request + kQueuedSectors, count);
        store<uint16_t>(request + kStatus, kReading);
        store<uint16_t>(request + kFlag74, 1);
        store<uint16_t>(request + kFlag72, 1);
        store<uint32_t>(request + kWord24, 0);
        store<uint32_t>(load<uint32_t>(request) + kServerCurrentRequest, request);
        // The poll entry takes no arguments; it gets the argument registers the read entry left, as in the original.
        call_game(request_handler(request, kHandlerPoll));
    } else {
        store<uint16_t>(request + kStatus, kIdle);
    }
    set_sr(&g_cpu, (get_sr(&g_cpu) & ~kInterruptMaskBits) | (load<uint32_t>(frame[0]) & 15) << kInterruptMaskShift);
    return queued == 0 ? 0 : static_cast<int32_t>(count);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C021708, gdfs_start_request_device_slot_04, game::engine::read_start_unaligned)
