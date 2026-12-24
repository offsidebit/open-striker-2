// Operations on a memory card's directory entries by file name: deleting one file or a list of files, renaming a
// file, changing its header offset and copy-protect byte, reading its information, and finding the card's game
// file (directory type 204).
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "input/functions.h"
#include "save/functions.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {


constexpr int32_t kErrorNoDrive = -255;
constexpr int32_t kErrorDriveNotReady = -253;
constexpr int32_t kErrorFileNotFound = -251;
constexpr int32_t kErrorNameTaken = -250;
constexpr int32_t kErrorSomeNotDeleted = -246;
constexpr int32_t kErrorNameRefused = -245;

uint32_t kind_steps(const DriveRecord& record, uint32_t field) {
    const int32_t kindOffset = static_cast<int16_t>(record.kind() * kKindEntryBytes);
    return load<uint32_t>(kKindTable + field + static_cast<uint32_t>(kindOffset));
}

// The checks in front of a card operation: the drive is enabled, its port answers (else the drive state is reset),
// can start, and the card is mounted.
bool drive_usable(uint32_t drive, const DriveRecord& record) {
    if (record.enabled() == 0) return false;
    if (call::io_port_is_ready(drive) == 0) {
        call::vmu_slot_entry_flag_check(drive);
        return false;
    }
    if (call::io_port_can_start(drive) == 0) return false;
    return record.mounted() != 0;
}

// The drive record of `drive`; its offset is kept in the frame word `offsetWord` as the originals do.
DriveRecord drive_record(uint32_t drive, int32_t& offsetWord) {
    const int32_t offset = static_cast<int16_t>(multiply_s16(kDriveRecordBytes, drive));
    offsetWord = offset;
    return DriveRecord(kDriveRecords + static_cast<uint32_t>(offset));
}

}  // namespace

// vmu_delete_file_checked: deletes the file `name` from `drive` (vmu_delete_file), then writes the directory and
// the allocation table back (a tail call to vmu_write_fat_with_retry). Returns that result, -255/-253 when the drive
// is not usable, -245 when the name is refused, or the first error.
int32_t vmu_delete_file_checked(uint32_t drive, uint32_t name) {
    {
        int32_t offsetWord = 0;
        const DriveRecord record = drive_record(drive, offsetWord);
        record.set_steps_done(1);
        record.set_steps_total(kind_steps(record, 24));
        if (!drive_usable(drive, record)) return kErrorNoDrive;
        if (call::vmu_slot_check_ready_thunk(drive) < 0) return kErrorDriveNotReady;
        if (call::vmu_noop_zero() < 0) return kErrorNameRefused;
        int32_t status = call::vmu_delete_file(drive, name);
        if (status < 0) return status;
        status = call::vmu_write_dir_blocks(drive);
        if (status < 0) return status;
    }
    return call::vmu_write_fat_with_retry.tail(drive);
}

// vmu_delete_file_range: deletes the `count` files whose names `names` points at (an array of name pointers).
// Every name is checked first (-246 when one is refused); then each file is deleted, a failure only remembered, and
// the directory and the FAT are written. Returns 0, -246 when some file could not be deleted, -255/-253 when the
// drive is not usable, or the error of those writes.
int32_t vmu_delete_file_range(uint32_t drive, uint32_t names, int32_t count) {
    int32_t offsetWord = 0;
    const DriveRecord record = drive_record(drive, offsetWord);
    record.set_steps_done(1);
    record.set_steps_total(kind_steps(record, 64));
    if (!drive_usable(drive, record)) return kErrorNoDrive;
    if (call::vmu_slot_check_ready_thunk(drive) < 0) return kErrorDriveNotReady;

    uint32_t name = names;
    for (int32_t i = 0; i < count;) {
        if (call::vmu_noop_zero() < 0) return kErrorSomeNotDeleted;
        ++i;
        name += 4;
        if (i < count) loop_back_edge(0x0C034ED2);
    }
    bool failed = false;
    name = names;
    for (int32_t i = 0; i < count;) {
        if (call::vmu_delete_file(drive, load<uint32_t>(name)) < 0) failed = true;
        ++i;
        name += 4;
        if (i < count) loop_back_edge(0x0C034EF0);
    }
    int32_t status = call::vmu_write_dir_blocks(drive);
    if (status < 0) return status;
    status = call::vmu_write_fat_with_retry(drive);
    if (status < 0) return status;
    return failed ? kErrorSomeNotDeleted : 0;
}

// vmu_find_entry_then_write: renames the file `old_name` on `drive` to `new_name` (12 characters copied into its
// directory entry) and writes the directory back. Returns that result, -251 when there is no such file, -250 when
// a file already has the new name, -245 when the old name is refused, or -255/-253 when the drive is not usable.
int32_t vmu_rename_file(uint32_t drive, uint32_t old_name, uint32_t new_name) {
    ParsedEntry parsed = {};
    int32_t recordOffset;
    const DriveRecord record = drive_record(drive, recordOffset);
    record.set_steps_done(1);
    record.set_steps_total(kind_steps(record, 28));
    if (!drive_usable(drive, record)) return kErrorNoDrive;
    if (call::vmu_slot_check_ready_thunk(drive) < 0) return kErrorDriveNotReady;
    if (call::vmu_noop_zero() < 0) return kErrorNameRefused;
    const int32_t index = call::vmu_find_entry_by_name(drive, old_name, parsed);
    if (index < 0) return kErrorFileNotFound;
    if (call::vmu_find_entry_by_name(drive, new_name, parsed) >= 0) return kErrorNameTaken;
    const uint32_t entry = call::vmu_slot_addr(drive, index);
    const uint32_t source = new_name;
    for (uint32_t i = 0; i < kNameBytes; ++i) {
        loop_back_edge(0x0C03505C);
        store<uint8_t>(entry + kEntryName + i, load<uint8_t>(source + i));
    }
    call::vmu_slot_mark_dirty(drive, index);
    return call::vmu_write_dir_blocks(drive);
}

// vmu_find_entry_then_write_block: sets the header offset (only when the word at 0C12A63C is set, through the mode
// block's write handler) and the copy-protect byte of the file `name`'s directory entry, then writes the directory
// back. Returns that result, -251 when there is no such file, -245 when the name is refused, or -255/-253 when the
// drive is not usable.
int32_t vmu_set_file_attributes(uint32_t drive, uint32_t name, uint32_t header_offset, uint32_t copy_protect) {
    constexpr uint32_t kHeaderOffsetEnabled = 0x0C12A63C;  // word: nonzero when header offsets are written
    ParsedEntry parsed = {};
    int32_t recordOffset;
    const DriveRecord record = drive_record(drive, recordOffset);
    record.set_steps_done(1);
    record.set_steps_total(kind_steps(record, 36));
    if (!drive_usable(drive, record)) return kErrorNoDrive;
    if (call::vmu_slot_check_ready_thunk(drive) < 0) return kErrorDriveNotReady;
    if (call::vmu_noop_zero() < 0) return kErrorNameRefused;
    const int32_t index = call::vmu_find_entry_by_name(drive, name, parsed);
    if (index < 0) return kErrorFileNotFound;
    const uint32_t entry = call::vmu_slot_addr(drive, index);
    if (load<uint32_t>(kHeaderOffsetEnabled) != 0) {
        const uint32_t handler = load<uint32_t>(load<uint32_t>(kModeBlockPointer) + kWriteHandlerOffset);
        call_game(handler, entry, kEntryHeaderOffset, static_cast<uint32_t>(static_cast<int16_t>(header_offset)));
    }
    store<uint8_t>(entry + kEntryCopyProtect, static_cast<uint8_t>(copy_protect));
    call::vmu_slot_mark_dirty(drive, index);
    return call::vmu_write_dir_blocks(drive);
}

// vmu_slot_validate_and_read: fills the 18-byte information record `info` of the file `name`: +0 its size in bytes
// (size in blocks times the header word +44 plus one; a mul.l), +4 its size in blocks, +6 1 for a game file (type
// 204) else 0, +7 its copy-protect byte, +8 its header offset, +10 its decoded time stamp. Returns 0, -251 when there
// is no such file, or -255/-253 when the drive is not usable.
int32_t vmu_get_file_info(uint32_t drive, uint32_t name, uint32_t info) {
    constexpr uint32_t kHeaderBlockUnit = 44;  // drive header word: bytes per block less one
    ParsedEntry parsed = {};
    int32_t recordOffset;
    const DriveRecord record = drive_record(drive, recordOffset);
    if (!drive_usable(drive, record)) return kErrorNoDrive;
    if (call::vmu_slot_check_ready_thunk(drive) < 0) return kErrorDriveNotReady;
    if (call::vmu_find_entry_by_name(drive, name, parsed) < 0) return kErrorFileNotFound;
    const uint32_t header = record.header();
    store<uint32_t>(info, multiply_32(load<uint32_t>(header + kHeaderBlockUnit) + 1, parsed.blocks));
    store<uint16_t>(info + 4, static_cast<uint16_t>(parsed.blocks));
    store<uint8_t>(info + 6, static_cast<uint8_t>(parsed.type));
    store<uint8_t>(info + 7, parsed.copyProtect);
    store<uint16_t>(info + 8, parsed.headerOffset);
    store<uint8_t>(info + 6, parsed.type == kEntryTypeGame ? 1 : 0);
    call::rtc_decode_year(info + 10, parsed.date);
    return 0;
}

// vmu_get_file_info_by_name_unless_busy: -1 while the slot's flag word is set, else vmu_get_file_info (a tail call).
int32_t vmu_get_file_info_unless_busy(uint32_t drive, uint32_t name, uint32_t info) {
    {
        const uint32_t keptDrive = drive;
        const uint32_t keptName = name;
        const uint32_t keptInfo = info;
        if (static_cast<int32_t>(call::vmu_get_slot_flag(keptDrive)) != 0) return -1;
        drive = keptDrive;
        name = keptName;
        info = keptInfo;
    }
    return call::vmu_slot_validate_and_read.tail(drive, name, info);
}

// vmu_parse_entry_fields: the index of the first game file entry (type 204) in the drive's directory buffer, its
// fields parsed into `parsed`; -1 when there is none.
int32_t vmu_find_game_file_entry(uint32_t drive, ParsedEntry& parsed) {
    const int32_t offset = static_cast<int16_t>(multiply_s16(kDriveRecordBytes, drive));
    const DriveRecord record(kDriveRecords + static_cast<uint32_t>(offset));
    uint32_t entry = record.directory();
    for (int32_t index = 0; index < static_cast<int32_t>(DriveHeader(record.header()).block_count());
         ++index, entry += kEntryStride) {
        loop_back_edge(0x0C035E72);
        if (load<uint8_t>(entry + kEntryType) == kEntryTypeGame) {
            call::vmu_parse_entry(entry, parsed);
            return index;
        }
    }
    return -1;
}

// vmu_slot_next_entry_checked: the 12-character name of the card's game file into `name_out`, NUL-terminated.
// Returns 0, -251 when the card holds no game file, or -255/-253 when the drive is not usable.
int32_t vmu_get_game_file_name(uint32_t drive, uint32_t name_out) {
    const auto record = [drive] {
        const int32_t offset = static_cast<int16_t>(multiply_s16(kDriveRecordBytes, drive));
        return DriveRecord(kDriveRecords + static_cast<uint32_t>(offset));
    };
    if (record().enabled() == 0) return kErrorNoDrive;
    if (call::io_port_is_ready(drive) == 0) {
        call::vmu_slot_entry_flag_check(drive);
        return kErrorNoDrive;
    }
    if (call::io_port_can_start(drive) == 0) return kErrorNoDrive;
    if (record().mounted() == 0) return kErrorNoDrive;
    if (call::vmu_slot_check_ready_thunk(drive) < 0) return kErrorDriveNotReady;
    ParsedEntry parsed = {};
    if (call::vmu_parse_entry_fields(drive, parsed) < 0) return kErrorFileNotFound;
    for (uint32_t i = 0; i < kNameBytes; ++i) {
        loop_back_edge(0x0C0354FA);
        store<char>(name_out + i, parsed.name[i]);
    }
    store<uint8_t>(name_out + kNameBytes, 0);
    return 0;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C034D60, vmu_delete_file_checked, game::save::vmu_delete_file_checked)
VS2_GAME_FUNCTION(0x0C034E44, vmu_delete_file_range, game::save::vmu_delete_file_range)
VS2_GAME_FUNCTION(0x0C034F66, vmu_find_entry_then_write, game::save::vmu_rename_file)
VS2_GAME_FUNCTION(0x0C035298, vmu_find_entry_then_write_block, game::save::vmu_set_file_attributes)
VS2_GAME_FUNCTION(0x0C0334FC, vmu_slot_validate_and_read, game::save::vmu_get_file_info)
VS2_GAME_FUNCTION(0x0C022FD2, vmu_get_file_info_by_name_unless_busy, game::save::vmu_get_file_info_unless_busy)
VS2_GAME_FUNCTION(0x0C035E58, vmu_parse_entry_fields, game::save::vmu_find_game_file_entry)
VS2_GAME_FUNCTION(0x0C035458, vmu_slot_next_entry_checked, game::save::vmu_get_game_file_name)
