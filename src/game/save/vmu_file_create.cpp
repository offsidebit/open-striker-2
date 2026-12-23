// Creating a file on a memory card: replace any file of the same name, take a free directory
// entry and open a file handle for writing it; and writing a whole file that way, then reading it
// back to check it.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "input/functions.h"
#include "save/functions.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kCheckDriveReady = 0x0C022ABC;  // thunk to vmu_slot_check_ready(drive) -> < 0 on error
constexpr uint32_t kCheckName = 0x0C0363A2;        // vmu_noop_zero(drive, name): name check, always 0
constexpr uint32_t kClaimHandle = 0x0C03636C;      // vmu_claim_name_slot() -> handle or 0

constexpr int32_t kErrorNoDrive = -255;
constexpr int32_t kErrorDriveNotReady = -253;
constexpr int32_t kErrorDirectoryFull = -248;  // also returned when the name is refused
constexpr int32_t kErrorNoHandle = -249;

DriveRecord drive_record(uint32_t drive) {
    const int32_t offset = static_cast<int16_t>(multiply_s16(kDriveRecordBytes, drive));
    return DriveRecord(kDriveRecords + static_cast<uint32_t>(offset));
}

}  // namespace

// Creates the file `name` on `drive` (an existing file of that name is deleted first) and stores
// a handle for writing it in *handle_out. `date_source` is passed to the time-stamp reader.
// Returns 0 or a negative error.
int32_t vmu_create_file(uint32_t drive, uint32_t name, uint32_t date_source, uint32_t handle_out) {
    GuestFrame frame(76);  // five saved registers, pr and 13 locals
    const uint32_t parsed = frame[8];
    store<uint32_t>(handle_out, 0);
    if (drive_record(drive).enabled() == 0) return kErrorNoDrive;
    if (call::io_port_is_ready(drive) == 0) {
        call::vmu_slot_entry_flag_check(drive);
        return kErrorNoDrive;
    }
    if (call::io_port_can_start(drive) == 0) return kErrorNoDrive;
    if (drive_record(drive).mounted() == 0) return kErrorNoDrive;
    if (call_game<int32_t>(kCheckDriveReady, drive) < 0) return kErrorDriveNotReady;
    if (call_game<int32_t>(kCheckName, drive, name) < 0) return kErrorDirectoryFull;

    if (call::vmu_find_entry_by_name(drive, name, parsed) >= 0) {
        const int32_t status = call::vmu_delete_file(drive, name);
        if (status < 0) return status;
    }
    const int32_t entry = call::vmu_find_free_entry(drive);
    if (entry < 0) return kErrorDirectoryFull;
    call::vmu_slot_addr(drive, entry);  // (result unused)
    const FileHandle handle(call_game<uint32_t>(kClaimHandle, drive));
    if (!handle) return kErrorNoHandle;

    handle.set_kind(0);
    handle.set_mode(kModeWrite);
    handle.set_entry(entry);
    handle.set_first_block(kNoBlock);
    handle.set_size(0);
    handle.set_drive(drive);
    handle.set_header_offset(0);
    handle.set_copy_protect(0);
    uint32_t destination = handle.name();
    for (uint32_t source = name; load<int8_t>(source) != 0; ++source) {
        store<int8_t>(destination++, load<int8_t>(source));
    }
    store<uint8_t>(destination, 0);
    call::rtc_read_date_bcd(handle.date(), date_source);
    store<uint32_t>(handle_out, handle.address());
    return 0;
}

// Creates the file `name` on `drive` (date source and the handle's byte +1 are the two stack arguments), writes
// `blocks` 512-byte blocks from `data`, then reopens the file and compares every block read back (through the
// drive's 2 KB buffer at 0C1B53C8) with the data. The directory entry is written after the writes and again at the
// end, also when a block fails. Returns 0, a negative error of the callees, or -240 when a block differs.
int32_t vmu_write_file_verified(uint32_t drive, uint32_t name, uint32_t data, uint32_t blocks) {
    constexpr uint32_t kReadBuffers = 0x0C1B53C8;
    constexpr uint32_t kReadBufferShift = 11;          // 2 KB per drive
    constexpr int32_t kErrorMismatch = -240;

    const uint32_t dateSource = stack_argument(0), handleByte = stack_argument(1);
    GuestFrame frame(44);   // seven saved registers, pr, the handle word and copies of `name` and `data`
    const uint32_t handleWord = frame[0];
    const auto handle = [handleWord] { return load<uint32_t>(handleWord); };

    int32_t status = call::vmu_create_file(drive, name, dateSource, handleWord);
    if (status < 0) return status;
    FileHandle(handle()).set_copy_protect(static_cast<uint8_t>(handleByte));
    const DriveRecord record = drive_record(drive);
    record.set_steps_done(1);
    const int32_t kindOffset = static_cast<int16_t>(record.kind() * kKindEntryBytes);
    const uint32_t kindBase = load<uint32_t>(kKindTable + kKindWriteSteps + static_cast<uint32_t>(kindOffset));
    record.set_steps_total(kindBase + 2 * blocks);

    const auto finish = [&](int32_t result) {
        call::vmu_write_dir_entry(handle(), 0u);
        return result;
    };
    for (uint32_t block = 0; block < blocks; ++block) {
        status = call::vmu_write_next_chain_block(handle(), data + kBlockBytes * block);
        if (status < 0) return finish(status);
    }
    call::vmu_write_dir_entry(handle(), 0u);

    status = call::vmu_slot_open_entry(drive, name, handleWord);
    if (status < 0) return status;
    const uint32_t buffer = kReadBuffers + (drive << kReadBufferShift);
    for (uint32_t block = 0; block < blocks; ++block) {
        status = call::vmu_read_next_chain_block(handle(), buffer);
        if (status < 0) return finish(status);
        if (static_cast<uint32_t>(call::vmsfs_memcmp(buffer,
                                                     data + kBlockBytes * block)) != 0) return finish(kErrorMismatch);
    }
    return finish(0);
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C033F7A, vmu_create_file, game::save::vmu_create_file)
VS2_GAME_FUNCTION(0x0C0368F0, vmu_write_file_verified, game::save::vmu_write_file_verified)
