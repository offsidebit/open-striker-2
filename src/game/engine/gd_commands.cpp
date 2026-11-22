// GD-ROM command wrappers: queueing a read and translating a command's status.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kGdCheckCommand = 0x0C02FD04;   // gd_bios_call_1(command, status block)
constexpr uint32_t kGdIssueCommand = 0x0C02FCF0;   // gd_bios_call_0(code, parameter block)
constexpr uint32_t kCacheInvalidate = 0x0C051854;  // (address, bytes), block-aligned
constexpr uint32_t kCachePurge = 0x0C051A82;       // (address, bytes), any alignment

// Status values the BIOS returns for a command.
constexpr int32_t kStatusFailed = -1;
constexpr int32_t kStatusIdle = 0;
constexpr int32_t kStatusDone = 1;
constexpr int32_t kStatusBusy = 2;
constexpr int32_t kStatusPaused = 3;
constexpr int32_t kStatusAborted = 4;

// What the wrapper reports.
constexpr uint32_t kResultIdle = 0;
constexpr uint32_t kResultBusy = 1;
constexpr uint32_t kResultDone = 4;
constexpr uint32_t kResultFailed = 5;
constexpr uint32_t kResultPaused = 65;
constexpr uint32_t kResultAborted = 67;

constexpr int32_t kErrorUnknown = -26;
constexpr int32_t kErrorBase = -27;   // error codes 0-7 map to -27 - code

// Maps the drive's error code (word 0 of the failed status block) to the wrapper's error number.
int32_t translate_drive_error(uint32_t code) {
    if (code <= 7) return kErrorBase - static_cast<int32_t>(code);
    if (code == 11) return -35;
    if (code == 16) return -36;
    return kErrorUnknown;
}

constexpr uint32_t kReadCommandPio = 16;
constexpr uint32_t kReadCommandDma = 17;
constexpr uint32_t kPhysicalMask = 0x1FFFFFFF;
constexpr uint32_t kUncachedBase = 0xA0000000;
constexpr int32_t kErrorBadMode = -18;
constexpr uint32_t kSectorShift = 11;     // 2048-byte sectors
constexpr uint32_t kCacheLineMask = 31;
constexpr uint32_t kSegmentShift = 28;
constexpr uint32_t kUncachedSegmentMask = 0xE;
constexpr uint32_t kUncachedSegments = 10;

}  // namespace

// Polls `command` and translates the BIOS status into the wrapper's result, filling `status` on the way:
//   failed (-1): word 1 is copied and word 0 receives the translated drive error; returns 5
//   idle (0): returns 0;  paused (3): returns 65;  aborted (4): returns 67
//   done (1): words 0 and 2 receive BIOS words 2 and 3; returns 4
//   busy (2): word 0 receives BIOS word 2; returns 1
// Any other BIOS result is returned unchanged.
uint32_t check_command_result(uint32_t command, uint32_t status) {
    GuestFrame frame(24);  // two saved registers, the return address and the 16-byte status block
    const uint32_t block = frame[0];
    const uint32_t result = call_game<uint32_t>(kGdCheckCommand, command, block);
    const uint32_t word2 = load<uint32_t>(block + 8);
    switch (static_cast<int32_t>(result)) {
        case kStatusFailed:
            store<uint32_t>(status + 4, load<uint32_t>(block + 4));
            store<int32_t>(status, translate_drive_error(load<uint32_t>(block)));
            return kResultFailed;
        case kStatusIdle: return kResultIdle;
        case kStatusDone:
            store<uint32_t>(status, word2);
            store<uint32_t>(status + 8, load<uint32_t>(block + 12));
            return kResultDone;
        case kStatusBusy: store<uint32_t>(status, word2); return kResultBusy;
        case kStatusPaused: return kResultPaused;
        case kStatusAborted: return kResultAborted;
        default: return result;
    }
}

// Issues a sector read of `sector_count` sectors from `lba` into `destination`. `mode` 0 reads through the
// uncached mirror, 1 through the physical address; any other mode gives -18 without a command. When the
// command is accepted and the destination is outside the uncached segments, the cache is invalidated (or
// purged, for an unaligned destination) over the sectors. Returns the BIOS result.
int32_t read_sectors_command(uint32_t lba, uint32_t sector_count, uint32_t destination, uint32_t mode) {
    GuestFrame frame(32);  // two saved registers, the return address and 20 bytes of locals
    store<uint32_t>(frame[0], sector_count);
    const uint32_t request = frame[4];  // parameter block: lba, count, address, zero
    store<uint32_t>(request, lba);
    store<uint32_t>(request + 4, load<uint32_t>(frame[0]));
    store<uint32_t>(request + 12, 0);
    uint32_t address = destination & kPhysicalMask;
    uint32_t command;
    if (mode == 1) {
        command = kReadCommandDma;
    } else if (mode == 0) {
        command = kReadCommandPio;
        address |= kUncachedBase;
    } else {
        return kErrorBadMode;
    }
    store<uint32_t>(request + 8, address);

    const int32_t result = static_cast<int32_t>(call_game<uint32_t>(kGdIssueCommand, command, request));
    if (result == 0) return result;
    if (((static_cast<int32_t>(destination) >> kSegmentShift) & kUncachedSegmentMask) == kUncachedSegments) {
        return result;
    }
    const uint32_t bytes = load<uint32_t>(frame[0]) << kSectorShift;
    if ((destination & kCacheLineMask) == 0) {
        call_game<void>(kCacheInvalidate, destination, bytes);
    } else {
        call_game<void>(kCachePurge, destination, bytes);
    }
    return result;
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C03010E, gd_check_command_result, game::engine::check_command_result)
VS2_GAME_FUNCTION(0x0C03001A, gd_read_sectors_cmd, game::engine::read_sectors_command)
