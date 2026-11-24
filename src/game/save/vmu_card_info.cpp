// Memory-card queries by drive: the card information record, a directory entry by name, the walk over the file
// entries and the first read of a card's blocks. Each starts, like the file routines, by checking that the drive's
// card can be used (-255 when not, -253 when the card is not ready).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kPortIsReady = 0x0C03F238;       // io_port_is_ready(port)
constexpr uint32_t kPortCanStart = 0x0C03F278;      // io_port_can_start(port)
constexpr uint32_t kResetDrive = 0x0C0334D0;        // vmu_slot_entry_flag_check(drive): called when the port is not ready
constexpr uint32_t kCheckDriveReady = 0x0C022ABC;   // thunk to vmu_slot_check_ready(drive) -> < 0 on error
constexpr uint32_t kCountFreeBlocks = 0x0C033B16;   // vmu_count_free_blocks(drive, mode) -> count or error
constexpr uint32_t kDecodeDate = 0x0C036522;        // rtc_decode_year(destination, source)
constexpr uint32_t kFindEntryByName = 0x0C035DE4;   // vmu_find_entry_by_name(drive, name, entry out) -> < 0 when missing
constexpr uint32_t kSlotAddress = 0x0C036324;       // vmu_slot_addr(drive, index) -> the directory entry's address
constexpr uint32_t kRequestBlockRead = 0x0C035EC8;  // vmu_drive_request_block_read(drive)
constexpr uint32_t kCheckSlotReady = 0x0C03551A;    // vmu_slot_check_ready(drive)
constexpr uint32_t kReadDriveBlocks = 0x0C035F0C;   // vmu_read_drive_blocks(drive)
constexpr uint32_t kReadDirBlocks = 0x0C035A1E;     // vmu_read_dir_blocks(drive)
constexpr uint32_t kBlockReadFlags = 0x0C1B53A8;    // a word per drive: set when a read reported "no data yet"

constexpr int32_t kErrorNoDrive = -255;
constexpr int32_t kErrorDriveNotReady = -253;
constexpr int32_t kErrorNoEntry = -251;
constexpr int32_t kErrorNoData = -65536;

constexpr uint32_t kRecordScanIndex = 24;           // drive record: the file walk's current entry index
constexpr uint32_t kRecordLoaded[] = {10, 11, 12};  // drive record: bytes set once the root block, FAT, directory are read
constexpr uint32_t kEntryBytes = 32, kEntryName = 4;
constexpr uint8_t kEntryData = 51, kEntryGame = 204;   // directory entry types of a file (0x33, 0xCC)

uint32_t record_offset(uint32_t drive) {
    return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(multiply_s16(kDriveRecordBytes, drive))));
}

// The checks every routine starts with: the drive record is enabled, the port is ready and can start and the card
// is mounted, and the card answers its ready check. 0 when the drive can be used.
int32_t check_drive(uint32_t drive, const DriveRecord& record) {
    if (record.enabled() == 0) return kErrorNoDrive;
    if (call_game<int32_t>(kPortIsReady, drive) == 0) {
        call_game(kResetDrive, drive);
        return kErrorNoDrive;
    }
    if (call_game<int32_t>(kPortCanStart, drive) == 0) return kErrorNoDrive;
    if (record.mounted() == 0) return kErrorNoDrive;
    if (call_game<int32_t>(kCheckDriveReady, drive) < 0) return kErrorDriveNotReady;
    return 0;
}

// Walks the directory entries from `entry` (entry index `index`) to the first file entry (type 0x33 or 0xCC) before the
// card's entry count. Returns its address, or 0 when there is none. `counted` is called with the index of each entry
// before it is examined when `countFirst` is set, else after it is rejected (the two routines count differently).
struct Walk {
    uint32_t entry;
    bool found;
};

Walk find_file_entry(uint32_t recordAddress, uint32_t entry, uint32_t index, bool countBeforeExamining,
                     uint32_t loopHead) {
    bool found = false;
    const uint32_t scanIndex = recordAddress + kRecordScanIndex;
    for (;;) {
        const DriveHeader header(DriveRecord(recordAddress).header());
        if (!(static_cast<int32_t>(index) < static_cast<int32_t>(header.block_count()))) break;
        loop_back_edge(loopHead);
        if (countBeforeExamining) store<uint32_t>(scanIndex, load<uint32_t>(scanIndex) + 1);
        const uint32_t type = load<uint8_t>(entry);
        if (type == kEntryData || type == kEntryGame) {
            found = true;
            break;
        }
        if (!countBeforeExamining) store<uint32_t>(scanIndex, load<uint32_t>(scanIndex) + 1);
        entry += kEntryBytes;
        ++index;
    }
    return {entry, found};
}

// The found entry's 12-character name into `out`, NUL-terminated.
void copy_name(uint32_t out, uint32_t entry, uint32_t loopHead) {
    uint32_t source = entry + kEntryName;
    uint32_t destination = out;
    for (uint32_t i = 0; i < kNameBytes; ++i) {
        loop_back_edge(loopHead);
        store<uint8_t>(destination++, load<uint8_t>(source++));
    }
    store<uint8_t>(out + kNameBytes, 0);
}

}  // namespace

// vmu_slot_read_card_info(drive, out) @0C0339FC (formerly vmu_slot_count_free_and_check): fills the 48-byte card
// information record at `out`: 32 bytes of the root block's text (+16), the decoded date from its +48, then
// halfwords from +32: the table limit + 1, the card's block count, the free-block count (mode 0, twice into +36 and
// +38), the leading limit, the leading-run free count (mode 1), the header's word +44 + 1 and the root block's
// byte +78. Returns 0, or the drive check's error.
int32_t vmu_slot_read_card_info(uint32_t drive, uint32_t out) {
    GuestFrame frame(28);   // r12..r14, pr and 12 bytes of locals
    const uint32_t offset = record_offset(drive);
    store<uint32_t>(frame[0], offset);
    const DriveRecord record(kDriveRecords + offset);
    const int32_t status = check_drive(drive, record);
    if (status != 0) return status;
    constexpr uint32_t kTextOffset = 16, kTextBytes = 32, kDateOffset = 48;
    for (uint32_t i = 0; i < kTextBytes; ++i) {
        loop_back_edge(0x0C033A64);
        store<uint8_t>(out + i, load<uint8_t>(record.root_block() + kTextOffset + i));
    }
    uint32_t source = record.root_block() + kDateOffset;
    for (uint32_t i = 0; i < kDateBytes; ++i) {
        loop_back_edge(0x0C033AA0);
        store<uint8_t>(frame[4] + i, load<uint8_t>(source++));
    }
    call_game(kDecodeDate, out + kDateOffset, frame[4]);
    const DriveHeader header(record.header());
    constexpr uint32_t kTableLimit = 32, kBlocks = 34, kFreeCopy = 36, kFree = 38, kLeadingLimit = 40, kLeadingFree = 42,
                       kWord44 = 44, kRootByte = 46, kHeaderWord44 = 44;
    store<uint16_t>(out + kTableLimit, static_cast<uint16_t>(header.table_limit() + 1));
    store<uint16_t>(out + kBlocks, static_cast<uint16_t>(header.block_count()));
    store<uint16_t>(out + kFree, static_cast<uint16_t>(call_game<uint32_t>(kCountFreeBlocks, drive, 0u)));
    store<uint16_t>(out + kFreeCopy, load<int16_t>(out + kFree));
    store<uint16_t>(out + kLeadingLimit, static_cast<uint16_t>(header.leading_limit()));
    store<uint16_t>(out + kLeadingFree, static_cast<uint16_t>(call_game<uint32_t>(kCountFreeBlocks, drive, 1u)));
    store<uint16_t>(out + kWord44, static_cast<uint16_t>(load<uint32_t>(record.header() + kHeaderWord44) + 1));
    store<uint16_t>(out + kRootByte, load<uint8_t>(record.root_block() + 78));
    return 0;
}

// vmu_slot_check_find_entry(drive, name) @0C03475A (formerly vmu_find_entry_then_read_chain): looks the directory entry
// of `name` up (into a 44-byte local). Returns 0 when found, -251 when not, or the drive check's error.
int32_t vmu_slot_check_find_entry(uint32_t drive, uint32_t name) {
    GuestFrame frame(56);   // r14, pr and 48 bytes of locals: the name and the entry
    store<uint32_t>(frame[0], name);
    const DriveRecord record(kDriveRecords + record_offset(drive));
    const int32_t status = check_drive(drive, record);
    if (status != 0) return status;
    return call_game<int32_t>(kFindEntryByName, drive, load<uint32_t>(frame[0]), frame[4]) >= 0 ? 0 : kErrorNoEntry;
}

// vmu_slot_first_file_name(drive, out) @0C03481C (formerly vmu_slot_addr_check_ready): restarts the file walk (the drive
// record's +24 index) and puts the first file entry's name into `out`. The index counts the entries passed and ends
// one past the one found. Returns 0, -251 when there is none, or the drive check's error.
int32_t vmu_slot_first_file_name(uint32_t drive, uint32_t out) {
    GuestFrame frame(24);   // r12..r14, pr and 8 bytes of locals
    store<uint32_t>(frame[0], out);
    const uint32_t offset = record_offset(drive);
    store<uint32_t>(frame[4], offset);
    const DriveRecord record(kDriveRecords + offset);
    const int32_t status = check_drive(drive, record);
    if (status != 0) return status;
    const uint32_t scanIndex = kDriveRecords + offset + kRecordScanIndex;
    store<uint32_t>(scanIndex, 0);
    const uint32_t first = call_game<uint32_t>(kSlotAddress, drive, 0u);
    const Walk walk = find_file_entry(kDriveRecords + offset, first, 0, false, 0x0C034894);
    if (!walk.found) return kErrorNoEntry;
    copy_name(load<uint32_t>(frame[0]), walk.entry, 0x0C0348F8);
    store<uint32_t>(scanIndex, load<uint32_t>(scanIndex) + 1);
    return 0;
}

// vmu_slot_next_file_name(drive, out) @0C03491E (formerly vmu_slot_addr_check_loop): continues the file walk from the
// drive record's index, which it counts before examining each entry, and puts the next file entry's name into `out`.
// Returns 0, -251 when there is none, or the drive check's error.
int32_t vmu_slot_next_file_name(uint32_t drive, uint32_t out) {
    GuestFrame frame(24);   // r11, r13, r14, pr and 8 bytes of locals
    store<uint32_t>(frame[0], out);
    const uint32_t offset = record_offset(drive);
    store<uint32_t>(frame[4], offset);
    const DriveRecord record(kDriveRecords + offset);
    const int32_t status = check_drive(drive, record);
    if (status != 0) return status;
    const uint32_t scanIndex = kDriveRecords + offset + kRecordScanIndex;
    const uint32_t first = call_game<uint32_t>(kSlotAddress, drive, load<uint32_t>(scanIndex));
    const Walk walk = find_file_entry(kDriveRecords + offset, first, load<uint32_t>(scanIndex), true, 0x0C034994);
    if (!walk.found) return kErrorNoEntry;
    copy_name(load<uint32_t>(frame[0]), walk.entry, 0x0C0349D0);
    return 0;
}

// vmu_read_drive_blocks_dispatch @0C03629E: reads what of the drive's blocks is still missing: the drive record's
// bytes +10, +11 and +12 say whether the first request, the root block / FAT and the directory were read. Returns
// 0 (also when the card is not ready), or the error of a read. A read that reports -65536 sets the drive's word of
// 0C1B53A8; when all three reads went through the three bytes are set.
int32_t vmu_read_drive_blocks_dispatch(uint32_t drive) {
    GuestFrame frame(20);   // r12..r14, pr and the saved drive index * 4
    const uint32_t flagSlot = drive << 2;
    store<uint32_t>(frame[0], flagSlot);
    const uint32_t record = kDriveRecords + record_offset(drive);
    int32_t status;
    store<uint32_t>(kBlockReadFlags + flagSlot, 0);
    if (load<int8_t>(record + kRecordLoaded[0]) == 0) {
        status = call_game<int32_t>(kRequestBlockRead, drive);
        if (status < 0) return status;
    }
    if (call_game<int32_t>(kCheckSlotReady, drive) < 0) return 0;
    if (load<int8_t>(record + kRecordLoaded[1]) == 0) {
        status = call_game<int32_t>(kReadDriveBlocks, drive);
        if (status < 0) goto failed;
    }
    if (load<int8_t>(record + kRecordLoaded[2]) == 0) {
        status = call_game<int32_t>(kReadDirBlocks, drive);
        if (status < 0) goto failed;
    }
    for (const uint32_t field : kRecordLoaded) store<uint8_t>(record + field, 1);
    return 0;
failed:
    if (status != kErrorNoData) return status;
    store<uint32_t>(kBlockReadFlags + load<uint32_t>(frame[0]), 1);
    return 0;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C0339FC, vmu_slot_read_card_info, game::save::vmu_slot_read_card_info)
VS2_GAME_FUNCTION(0x0C03475A, vmu_slot_check_find_entry, game::save::vmu_slot_check_find_entry)
VS2_GAME_FUNCTION(0x0C03481C, vmu_slot_first_file_name, game::save::vmu_slot_first_file_name)
VS2_GAME_FUNCTION(0x0C03491E, vmu_slot_next_file_name, game::save::vmu_slot_next_file_name)
VS2_GAME_FUNCTION(0x0C03629E, vmu_read_drive_blocks_dispatch, game::save::vmu_read_drive_blocks_dispatch)
