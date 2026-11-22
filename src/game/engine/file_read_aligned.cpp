// Starting an asynchronous sector read of an open file into a 32-byte aligned buffer.
//
// A file request (0x54 bytes, see file_req_init) starts with the file system server context; its handler table at
// server +12 is the disc device's (0C12A518): entry +4 issues a sector read (gd_read_sectors_cmd), entry +64 polls
// the drive (gd_bios_call_2_ret1, which reads no register). The server's +28 holds the request being served.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

// File request fields.
constexpr uint32_t kFirstSector = 8;         // u32
constexpr uint32_t kSectorCount = 16;        // u32 sectors in the file
constexpr uint32_t kPosition = 20;           // u32 sectors already read
constexpr uint32_t kWord24 = 24;             // u32, cleared when a read is started or there is nothing to read
constexpr uint32_t kQueuedSectors = 28;      // u32
constexpr uint32_t kReadResult = 60;         // u32 what the device's read entry returned
constexpr uint32_t kFlag72 = 72, kFlag74 = 74;   // u16, both set to 1 when a read starts
constexpr uint32_t kOpen = 76;               // s16, zero for a closed request
constexpr uint32_t kReadMode = 78;           // s16, handed to the device's read entry
constexpr uint32_t kStatus = 80;             // u16: 1 idle, 2 reading

constexpr uint32_t kServerCurrentRequest = 28;   // server context: the request being served (0 when idle)
constexpr uint32_t kServerHandlers = 12;         // server context: the device's handler table
constexpr uint32_t kHandlerRead = 4, kHandlerPoll = 64;

constexpr uint16_t kIdle = 1, kReading = 2;
constexpr int32_t kErrorClosed = -10, kErrorUnaligned = -14;
constexpr uint32_t kAlignmentMask = 31;

constexpr uint32_t kImaskShift = 4, kImaskBits = 0xF0;

uint32_t handler(uint32_t request, uint32_t entry) {
    return load<uint32_t>(load<uint32_t>(load<uint32_t>(request) + kServerHandlers) + entry);
}

void set_idle(uint32_t request) {
    store<uint32_t>(request + kWord24, 0);
    store<uint16_t>(request + kStatus, kIdle);
}

}  // namespace

// file_read_start_aligned: starts reading up to `sectors` sectors of the file `request` from its current position
// into `buffer` (32-byte aligned), clamped to the end of the file. Returns the sectors queued, 0 when the server
// is busy, nothing is left or the device refused, -10 for a closed request and -14 for an unaligned buffer. The
// device is called with all interrupts masked; the interrupt level is restored afterwards.
int32_t read_start_aligned(uint32_t request, uint32_t sectors, uint32_t buffer) {
    GuestFrame frame(28);   // r10..r14, pr and the saved level
    if (request == 0 || load<int16_t>(request + kOpen) == 0) return kErrorClosed;
    if (load<uint32_t>(load<uint32_t>(request) + kServerCurrentRequest) != 0) return 0;
    if (buffer & kAlignmentMask) return kErrorUnaligned;
    const uint32_t first = load<uint32_t>(request + kFirstSector);
    const uint32_t start = load<uint32_t>(request + kPosition) + first;
    const uint32_t end = first + load<uint32_t>(request + kSectorCount);
    if (static_cast<int32_t>(start) >= static_cast<int32_t>(end)) {
        set_idle(request);
        return 0;
    }
    uint32_t count = sectors;
    if (static_cast<int32_t>(count + start) > static_cast<int32_t>(end)) count = end - start;
    if (count == 0) {
        set_idle(request);
        return 0;
    }

    const uint32_t savedLevel = (get_sr(&g_cpu) >> kImaskShift) & 15;
    store<uint32_t>(frame[0], savedLevel);
    set_sr(&g_cpu, (get_sr(&g_cpu) & ~kImaskBits) | kImaskBits);
    const int32_t mode = load<int16_t>(request + kReadMode);
    const uint32_t queued = call_game<uint32_t>(handler(request, kHandlerRead), start, count, buffer,
                                                static_cast<uint32_t>(mode));
    if (queued != 0) {
        store<uint32_t>(request + kReadResult, queued);
        store<uint32_t>(request + kQueuedSectors, count);
        store<uint16_t>(request + kStatus, kReading);
        store<uint16_t>(request + kFlag74, 1);
        store<uint16_t>(request + kFlag72, 1);
        store<uint32_t>(request + kWord24, 0);
        store<uint32_t>(load<uint32_t>(request) + kServerCurrentRequest, request);
        // The poll entry takes no arguments; it gets the argument registers the read entry left, as in the original.
        call_game(handler(request, kHandlerPoll));
    } else {
        store<uint16_t>(request + kStatus, kIdle);
    }
    set_sr(&g_cpu, (get_sr(&g_cpu) & ~kImaskBits) | (load<uint32_t>(frame[0]) & 15) << kImaskShift);
    return queued == 0 ? 0 : static_cast<int32_t>(count);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C0217E0, file_read_start_aligned, game::engine::read_start_aligned)
