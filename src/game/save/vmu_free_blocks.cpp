// Counting the free blocks of a memory card's allocation table.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kPortIsReady = 0x0C03F238;       // io_port_is_ready(port)
constexpr uint32_t kResetDrive = 0x0C0334D0;        // (drive): called when the port is not ready
constexpr uint32_t kPortCanStart = 0x0C03F278;      // io_port_can_start(port)
constexpr uint32_t kCheckDriveReady = 0x0C022ABC;   // thunk to vmu_slot_check_ready(drive) -> < 0 on error
constexpr uint32_t kReadTableValue = 0x0C03627C;    // vmu_call_mode_handler(drive, block) -> table value
constexpr uint32_t kFirstBlockConflict = 0x0C0361D2;  // (drive, block) -> < 0 when a file starts there
constexpr uint32_t kSkipFileStarts = 0x0C12A638;    // word: nonzero = don't count blocks a file starts at

constexpr int32_t kModeLeadingRun = 1;
constexpr int32_t kErrorNoDrive = -255;
constexpr int32_t kErrorDriveNotReady = -253;

bool block_is_free(uint32_t drive, int32_t block) {
    return (call_game<uint32_t>(kReadTableValue, drive, block) & 0xFFFF) == kFreeBlock;
}

}  // namespace

// Returns the number of free blocks on the card in `drive`; with mode 1 only the run of free
// blocks at the start of the table is counted. -255 when there is no usable card, -253 when
// its system area is not ready.
int32_t vmu_count_free_blocks(uint32_t drive, int32_t mode) {
    GuestFrame frame(32);  // five saved registers, pr and two locals
    const int32_t record_offset = static_cast<int16_t>(multiply_s16(kDriveRecordBytes, drive));
    const uint32_t record = kDriveRecords + record_offset;
    if (DriveRecord(record).enabled() == 0) return kErrorNoDrive;
    if (call_game<int32_t>(kPortIsReady, drive) == 0) {
        call_game(kResetDrive, drive);
        return kErrorNoDrive;
    }
    if (call_game<int32_t>(kPortCanStart, drive) == 0) return kErrorNoDrive;
    if (DriveRecord(record).mounted() == 0) return kErrorNoDrive;
    if (call_game<int32_t>(kCheckDriveReady, drive) < 0) return kErrorDriveNotReady;

    // The header pointer and the limits are re-read every iteration, as in the original.
    const auto header = [record] { return DriveHeader(DriveRecord(record).header()); };
    int32_t count = 0;
    if (mode == kModeLeadingRun) {
        while (count < header().leading_limit() && block_is_free(drive, count)) ++count;
    } else if (load<uint32_t>(kSkipFileStarts) != 0) {
        for (int32_t block = 0; block < static_cast<int32_t>(header().block_count()); ++block) {
            if (block_is_free(drive, block) && call_game<int32_t>(kFirstBlockConflict, drive, block) >= 0) ++count;
        }
    } else {
        for (int32_t block = 0; block < static_cast<int32_t>(header().block_count()); ++block) {
            if (block_is_free(drive, block)) ++count;
        }
    }
    return count;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C033B16, vmu_count_free_blocks, game::save::vmu_count_free_blocks)
