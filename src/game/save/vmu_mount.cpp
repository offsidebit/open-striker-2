// Mounting a memory card: reading its media information into the drive header and checking it, before the
// system area is read.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kModeWord = 8;
constexpr uint32_t kModeAlternate = 1;
constexpr uint32_t kMountAlternate = 0x0C033432;    // (drive): the mount of the alternate mode
constexpr uint32_t kReadSystemArea = 0x0C03629E;    // (drive): continues the mount
constexpr uint32_t kInvokeSlotHook = 0x0C032B7E;    // vmu_invoke_slot_hook(slot, word B, steps done, steps total)
constexpr uint32_t kGetMediaInfo = 0x0C0324E8;      // vmu_entry_get_media_info(drive, info) -> < 0 on error
constexpr uint32_t kCheckHeader = 0x0C03659C;       // vmu_check_slot_valid(drive record) -> < 0 when invalid

constexpr uint32_t kSlotRecords = 0x0C1B2550, kSlotRecordShift = 7;
constexpr uint32_t kSlotWordB = 8;

// Drive header words: the media information's word at +28 is copied to +48.
constexpr uint32_t kHeaderSourceWord = 28, kHeaderCopiedWord = 48;

constexpr int32_t kErrorNoDrive = -255;
constexpr int32_t kErrorBadHeader = -125;

}  // namespace

// vmu_slot_dispatch: mounts the card in `drive`. In the alternate mode another routine does the work. Otherwise
// the drive must be enabled; the progress count restarts at 1 of the kind's mount steps and is reported to the
// slot's hook, the media information is read (failure: not mounted, -255) and checked (-125), and the mount
// continues by reading the system area. Returns the error or that routine's result.
int32_t vmu_slot_dispatch(uint32_t drive_index) {
    const int32_t recordOffset = static_cast<int16_t>(multiply_s16(kDriveRecordBytes, drive_index));
    const DriveRecord drive(kDriveRecords + static_cast<uint32_t>(recordOffset));
    if (load<uint32_t>(load<uint32_t>(kModeBlockPointer) + kModeWord) == kModeAlternate) {
        return tail_call_game<int32_t>(kMountAlternate, drive_index);
    }
    int32_t status;
    {
        GuestFrame frame(24);  // four saved registers, the return address and the hook record address
        if (drive.enabled() == 0) return kErrorNoDrive;
        drive.set_steps_done(1);
        const int32_t kindOffset = static_cast<int16_t>(drive.kind() * kKindEntryBytes);
        drive.set_steps_total(load<uint32_t>(kKindTable + static_cast<uint32_t>(kindOffset)));
        store<uint32_t>(frame[0], kSlotRecords + (drive_index << kSlotRecordShift));
        const uint32_t done = drive.steps_done();
        const uint32_t total = drive.steps_total();
        drive.set_steps_done(done + 1);
        call_game<uint32_t>(kInvokeSlotHook, drive_index, load<uint32_t>(load<uint32_t>(frame[0]) + kSlotWordB), done,
                            total);
        status = call_game<int32_t>(kGetMediaInfo, drive_index, drive.header());
        if (status < 0) {
            drive.set_state_byte(9, 0);
            drive.set_mounted(0);
            return kErrorNoDrive;
        }
        status = call_game<int32_t>(kCheckHeader, drive.address());
        if (status < 0) return kErrorBadHeader;
    }
    const uint32_t header = drive.header();
    store<uint32_t>(header + kHeaderCopiedWord, load<uint32_t>(header + kHeaderSourceWord));
    drive.set_state_byte(9, 1);
    drive.set_mounted(1);
    drive.set_state_byte(10, 0);
    drive.set_state_byte(11, 0);
    drive.set_state_byte(12, 0);
    return tail_call_game<int32_t>(kReadSystemArea, drive_index);
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C033256, vmu_slot_dispatch, game::save::vmu_slot_dispatch)
