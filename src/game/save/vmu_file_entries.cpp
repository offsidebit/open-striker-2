// Operations on a memory card's directory entries by file name: deleting one file or a list of files, renaming a
// file, changing its header offset and copy-protect byte, reading its information, and finding the card's game
// file (directory type 204).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kPortIsReady = 0x0C03F238;        // io_port_is_ready(port)
constexpr uint32_t kResetDrive = 0x0C0334D0;         // vmu_reset_drive_state(drive): called when the port is not ready
constexpr uint32_t kPortCanStart = 0x0C03F278;       // io_port_can_start(port)
constexpr uint32_t kCheckDriveReady = 0x0C022ABC;    // thunk to vmu_slot_check_ready(drive) -> < 0 on error
constexpr uint32_t kCheckName = 0x0C0363A2;          // vmu_noop_zero(drive, name): name check, always 0
constexpr uint32_t kFindEntryByName = 0x0C035DE4;    // vmu_find_entry_by_name(drive, name, parsed) -> index or < 0
constexpr uint32_t kEntryAddress = 0x0C036324;       // vmu_slot_addr(drive, index) -> directory entry
constexpr uint32_t kMarkEntryDirty = 0x0C03633E;     // vmu_slot_mark_dirty(drive, index)
constexpr uint32_t kDeleteFile = 0x0C034CA6;         // vmu_delete_file(drive, name) -> status
constexpr uint32_t kWriteDirBlocks = 0x0C035BB2;     // vmu_write_dir_blocks(drive) -> status
constexpr uint32_t kWriteFatWithRetry = 0x0C036082;  // vmu_write_fat_with_retry(drive) -> status
constexpr uint32_t kParseEntry = 0x0C035D5C;         // vmu_parse_entry(entry, parsed)
constexpr uint32_t kFindGameEntry = 0x0C035E58;      // vmu_parse_entry_fields(drive, parsed) -> index or -1
constexpr uint32_t kSlotFlag = 0x0C032C38;           // vmu_get_slot_flag(slot): nonzero while the slot is busy
constexpr uint32_t kGetFileInfo = 0x0C0334FC;        // vmu_slot_validate_and_read(drive, name, info)
constexpr uint32_t kDecodeDate = 0x0C036522;         // rtc_decode_year(destination, BCD time stamp)

// Fields of the parsed directory entry vmu_find_entry_by_name / vmu_parse_entry fill in (44 bytes).
constexpr uint32_t kParsedType = 4;           // word
constexpr uint32_t kParsedHeaderOffset = 8;   // halfword
constexpr uint32_t kParsedCopyProtect = 10;   // byte
constexpr uint32_t kParsedName = 16;          // 12 characters
constexpr uint32_t kParsedTimestamp = 32;     // 8 bytes, BCD
constexpr uint32_t kParsedSize = 40;          // word: size in blocks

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
    if (call_game<int32_t>(kPortIsReady, drive) == 0) {
        call_game(kResetDrive, drive);
        return false;
    }
    if (call_game<int32_t>(kPortCanStart, drive) == 0) return false;
    return record.mounted() != 0;
}

// The drive record of `drive`; its offset is kept in the frame word `offsetWord` as the originals do.
DriveRecord drive_record(uint32_t drive, uint32_t offsetWord) {
    const int32_t offset = static_cast<int16_t>(multiply_s16(kDriveRecordBytes, drive));
    store<int32_t>(offsetWord, offset);
    return DriveRecord(kDriveRecords + static_cast<uint32_t>(offset));
}

}  // namespace

// vmu_delete_file_checked: deletes the file `name` from `drive` (vmu_delete_file), then writes the directory and
// the allocation table back (a tail call to vmu_write_fat_with_retry). Returns that result, -255/-253 when the drive
// is not usable, -245 when the name is refused, or the first error.
int32_t vmu_delete_file_checked(uint32_t drive, uint32_t name) {
    {
        GuestFrame frame(20);  // two saved registers, pr, the name and the record offset
        store<uint32_t>(frame[0], name);
        const DriveRecord record = drive_record(drive, frame[4]);
        record.set_steps_done(1);
        record.set_steps_total(kind_steps(record, 24));
        if (!drive_usable(drive, record)) return kErrorNoDrive;
        if (call_game<int32_t>(kCheckDriveReady, drive) < 0) return kErrorDriveNotReady;
        if (call_game<int32_t>(kCheckName, drive, load<uint32_t>(frame[0])) < 0) return kErrorNameRefused;
        int32_t status = call_game<int32_t>(kDeleteFile, drive, load<uint32_t>(frame[0]));
        if (status < 0) return status;
        status = call_game<int32_t>(kWriteDirBlocks, drive);
        if (status < 0) return status;
    }
    return tail_call_game<int32_t>(kWriteFatWithRetry, drive);
}

// vmu_delete_file_range: deletes the `count` files whose names `names` points at (an array of name pointers).
// Every name is checked first (-246 when one is refused); then each file is deleted, a failure only remembered, and
// the directory and the FAT are written. Returns 0, -246 when some file could not be deleted, -255/-253 when the
// drive is not usable, or the error of those writes.
int32_t vmu_delete_file_range(uint32_t drive, uint32_t names, int32_t count) {
    GuestFrame frame(40);  // seven saved registers, pr, the name list and the record offset
    store<uint32_t>(frame[0], names);
    const DriveRecord record = drive_record(drive, frame[4]);
    record.set_steps_done(1);
    record.set_steps_total(kind_steps(record, 64));
    if (!drive_usable(drive, record)) return kErrorNoDrive;
    if (call_game<int32_t>(kCheckDriveReady, drive) < 0) return kErrorDriveNotReady;

    uint32_t name = load<uint32_t>(frame[0]);
    for (int32_t i = 0; i < count;) {
        if (call_game<int32_t>(kCheckName, drive, load<uint32_t>(name)) < 0) return kErrorSomeNotDeleted;
        ++i;
        name += 4;
        if (i < count) loop_back_edge(0x0C034ED2);
    }
    bool failed = false;
    name = load<uint32_t>(frame[0]);
    for (int32_t i = 0; i < count;) {
        if (call_game<int32_t>(kDeleteFile, drive, load<uint32_t>(name)) < 0) failed = true;
        ++i;
        name += 4;
        if (i < count) loop_back_edge(0x0C034EF0);
    }
    int32_t status = call_game<int32_t>(kWriteDirBlocks, drive);
    if (status < 0) return status;
    status = call_game<int32_t>(kWriteFatWithRetry, drive);
    if (status < 0) return status;
    return failed ? kErrorSomeNotDeleted : 0;
}

// vmu_find_entry_then_write: renames the file `old_name` on `drive` to `new_name` (12 characters copied into its
// directory entry) and writes the directory back. Returns that result, -251 when there is no such file, -250 when
// a file already has the new name, -245 when the old name is refused, or -255/-253 when the drive is not usable.
int32_t vmu_rename_file(uint32_t drive, uint32_t old_name, uint32_t new_name) {
    GuestFrame frame(68);  // two saved registers, pr, the names, the record offset and the parsed entry
    store<uint32_t>(frame[4], old_name);
    store<uint32_t>(frame[0], new_name);
    const DriveRecord record = drive_record(drive, frame[8]);
    record.set_steps_done(1);
    record.set_steps_total(kind_steps(record, 28));
    if (!drive_usable(drive, record)) return kErrorNoDrive;
    if (call_game<int32_t>(kCheckDriveReady, drive) < 0) return kErrorDriveNotReady;
    if (call_game<int32_t>(kCheckName, drive, load<uint32_t>(frame[4])) < 0) return kErrorNameRefused;
    const int32_t index = call_game<int32_t>(kFindEntryByName, drive, load<uint32_t>(frame[4]), frame[12]);
    if (index < 0) return kErrorFileNotFound;
    if (call_game<int32_t>(kFindEntryByName, drive, load<uint32_t>(frame[0]), frame[12]) >= 0) return kErrorNameTaken;
    const uint32_t entry = call_game<uint32_t>(kEntryAddress, drive, index);
    const uint32_t source = load<uint32_t>(frame[0]);
    for (uint32_t i = 0; i < kNameBytes; ++i) {
        loop_back_edge(0x0C03505C);
        store<uint8_t>(entry + kEntryName + i, load<uint8_t>(source + i));
    }
    call_game(kMarkEntryDirty, drive, index);
    return call_game<int32_t>(kWriteDirBlocks, drive);
}

// vmu_find_entry_then_write_block: sets the header offset (only when the word at 0C12A63C is set, through the mode
// block's write handler) and the copy-protect byte of the file `name`'s directory entry, then writes the directory
// back. Returns that result, -251 when there is no such file, -245 when the name is refused, or -255/-253 when the
// drive is not usable.
int32_t vmu_set_file_attributes(uint32_t drive, uint32_t name, uint32_t header_offset, uint32_t copy_protect) {
    constexpr uint32_t kHeaderOffsetEnabled = 0x0C12A63C;  // word: nonzero when header offsets are written
    GuestFrame frame(76);  // three saved registers, pr, the arguments, the record offset and the parsed entry
    store<uint32_t>(frame[0], name);
    store<uint16_t>(frame[8], static_cast<uint16_t>(header_offset));
    store<uint8_t>(frame[4], static_cast<uint8_t>(copy_protect));
    const DriveRecord record = drive_record(drive, frame[12]);
    record.set_steps_done(1);
    record.set_steps_total(kind_steps(record, 36));
    if (!drive_usable(drive, record)) return kErrorNoDrive;
    if (call_game<int32_t>(kCheckDriveReady, drive) < 0) return kErrorDriveNotReady;
    if (call_game<int32_t>(kCheckName, drive, load<uint32_t>(frame[0])) < 0) return kErrorNameRefused;
    const int32_t index = call_game<int32_t>(kFindEntryByName, drive, load<uint32_t>(frame[0]), frame[16]);
    if (index < 0) return kErrorFileNotFound;
    const uint32_t entry = call_game<uint32_t>(kEntryAddress, drive, index);
    if (load<uint32_t>(kHeaderOffsetEnabled) != 0) {
        const uint32_t handler = load<uint32_t>(load<uint32_t>(kModeBlockPointer) + kWriteHandlerOffset);
        call_game(handler, entry, kEntryHeaderOffset, static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(frame[8]))));
    }
    store<uint8_t>(entry + kEntryCopyProtect, load<uint8_t>(frame[4]));
    call_game(kMarkEntryDirty, drive, index);
    return call_game<int32_t>(kWriteDirBlocks, drive);
}

// vmu_slot_validate_and_read: fills the 18-byte information record `info` of the file `name`: +0 its size in bytes
// (size in blocks times the header word +44 plus one; a mul.l), +4 its size in blocks, +6 1 for a game file (type
// 204) else 0, +7 its copy-protect byte, +8 its header offset, +10 its decoded time stamp. Returns 0, -251 when there
// is no such file, or -255/-253 when the drive is not usable.
int32_t vmu_get_file_info(uint32_t drive, uint32_t name, uint32_t info) {
    constexpr uint32_t kHeaderBlockUnit = 44;  // drive header word: bytes per block less one
    GuestFrame frame(68);  // two saved registers, pr, record, name, offset and the parsed entry
    store<uint32_t>(frame[4], name);
    const DriveRecord record = drive_record(drive, frame[8]);
    store<uint32_t>(frame[0], record.address());
    if (!drive_usable(drive, record)) return kErrorNoDrive;
    if (call_game<int32_t>(kCheckDriveReady, drive) < 0) return kErrorDriveNotReady;
    const uint32_t parsed = frame[12];
    if (call_game<int32_t>(kFindEntryByName, drive, load<uint32_t>(frame[4]), parsed) < 0) return kErrorFileNotFound;
    const uint32_t header = DriveRecord(load<uint32_t>(frame[0])).header();
    store<uint32_t>(info, multiply_32(load<uint32_t>(header + kHeaderBlockUnit) + 1, load<uint32_t>(parsed + kParsedSize)));
    store<uint16_t>(info + 4, static_cast<uint16_t>(load<uint32_t>(parsed + kParsedSize)));
    store<uint8_t>(info + 6, static_cast<uint8_t>(load<uint32_t>(parsed + kParsedType)));
    store<uint8_t>(info + 7, load<uint8_t>(parsed + kParsedCopyProtect));
    store<uint16_t>(info + 8, load<uint16_t>(parsed + kParsedHeaderOffset));
    store<uint8_t>(info + 6, load<uint32_t>(parsed + kParsedType) == kEntryTypeGame ? 1 : 0);
    call_game(kDecodeDate, info + 10, parsed + kParsedTimestamp);
    return 0;
}

// vmu_get_file_info_by_name_unless_busy: -1 while the slot's flag word is set, else vmu_get_file_info (a tail call).
int32_t vmu_get_file_info_unless_busy(uint32_t drive, uint32_t name, uint32_t info) {
    {
        GuestFrame frame(16);  // pr and the three arguments
        store<uint32_t>(frame[0], drive);
        store<uint32_t>(frame[4], name);
        store<uint32_t>(frame[8], info);
        if (call_game<int32_t>(kSlotFlag, load<uint32_t>(frame[0])) != 0) return -1;
        drive = load<uint32_t>(frame[0]);
        name = load<uint32_t>(frame[4]);
        info = load<uint32_t>(frame[8]);
    }
    return tail_call_game<int32_t>(kGetFileInfo, drive, name, info);
}

// vmu_parse_entry_fields: the index of the first game file entry (type 204) in the drive's directory buffer, its
// fields parsed into `parsed`; -1 when there is none.
int32_t vmu_find_game_file_entry(uint32_t drive, uint32_t parsed) {
    const int32_t offset = static_cast<int16_t>(multiply_s16(kDriveRecordBytes, drive));
    const DriveRecord record(kDriveRecords + static_cast<uint32_t>(offset));
    GuestFrame frame(12);  // two saved registers and pr
    uint32_t entry = record.directory();
    for (int32_t index = 0; index < static_cast<int32_t>(DriveHeader(record.header()).block_count());
         ++index, entry += kEntryStride) {
        loop_back_edge(0x0C035E72);
        if (load<uint8_t>(entry + kEntryType) == kEntryTypeGame) {
            call_game(kParseEntry, entry, parsed);
            return index;
        }
    }
    return -1;
}

// vmu_slot_next_entry_checked: the 12-character name of the card's game file into `name_out`, NUL-terminated.
// Returns 0, -251 when the card holds no game file, or -255/-253 when the drive is not usable.
int32_t vmu_get_game_file_name(uint32_t drive, uint32_t name_out) {
    GuestFrame frame(56);  // two saved registers, pr and the parsed entry
    const auto record = [drive] {
        const int32_t offset = static_cast<int16_t>(multiply_s16(kDriveRecordBytes, drive));
        return DriveRecord(kDriveRecords + static_cast<uint32_t>(offset));
    };
    if (record().enabled() == 0) return kErrorNoDrive;
    if (call_game<int32_t>(kPortIsReady, drive) == 0) {
        call_game(kResetDrive, drive);
        return kErrorNoDrive;
    }
    if (call_game<int32_t>(kPortCanStart, drive) == 0) return kErrorNoDrive;
    if (record().mounted() == 0) return kErrorNoDrive;
    if (call_game<int32_t>(kCheckDriveReady, drive) < 0) return kErrorDriveNotReady;
    const uint32_t parsed = frame[0];
    if (call_game<int32_t>(kFindGameEntry, drive, parsed) < 0) return kErrorFileNotFound;
    for (uint32_t i = 0; i < kNameBytes; ++i) {
        loop_back_edge(0x0C0354FA);
        store<uint8_t>(name_out + i, load<uint8_t>(parsed + kParsedName + i));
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
