// VMU directory and allocation-table helpers. Each drive has a 328-byte record
// that points at the drive header, the allocation table (a table of 16-bit
// block numbers read and written through the mode block's handlers) and the
// directory (32-byte entries in the standard memory card layout).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kSlotAddress = 0x0C036324;       // (drive, entry index) -> address of directory entry
constexpr uint32_t kReadBlock = 0x0C0325B8;         // (drive, block number, buffer) -> negative on error
constexpr uint32_t kNameLength = 0x0C035D12;        // (name a, name b) -> nonzero when equal over 12 characters
constexpr uint32_t kCopyEntryFields = 0x0C035D5C;
constexpr uint32_t kFindTableValue = 0x0C036138;
constexpr uint32_t kCheckBlockConflict = 0x0C0361D2;
constexpr uint32_t kWriteTableValue = 0x0C036248;

constexpr int32_t kNotFound = -1;

// Parsed entry layout written by copy_entry_fields.
constexpr uint32_t kParsedType = 4;          // word
constexpr uint32_t kParsedFirstBlock = 12;   // word
constexpr uint32_t kParsedName = 16;         // 12 bytes plus a terminating zero at +28
constexpr uint32_t kParsedNameEnd = 28;
constexpr uint32_t kParsedTimestamp = 32;    // 8 bytes
constexpr uint32_t kParsedSize = 40;         // word
constexpr uint32_t kParsedCopyProtect = 10;  // byte
constexpr uint32_t kParsedHeaderOffset = 8;  // halfword

uint32_t drive_record(uint32_t drive) {
    const int16_t offset = static_cast<int16_t>(multiply_s16(drive, kDriveRecordBytes));
    return kDriveRecords + static_cast<uint32_t>(static_cast<int32_t>(offset));
}

uint32_t read_handler() { return load<uint32_t>(load<uint32_t>(kModeBlockPointer) + kReadHandlerOffset); }

uint32_t entry_count(uint32_t record) { return DriveHeader(DriveRecord(record).header()).block_count(); }

}  // namespace

// Reads the card's directory into the drive's directory buffer: from the header's directory location, one 512-byte
// block after the other, following the allocation table (vmu_call_mode_handler gives the next block) until the
// header's block count is reached or the chain ends (0xFFFA). Returns 0, or the read's negative error.
int32_t vmu_read_dir_blocks(uint32_t drive) {
    constexpr uint32_t kFrameBytes = 32;   // r8..r14 and pr
    constexpr uint32_t kNextBlock = 0x0C03627C;   // vmu_call_mode_handler(drive, block) -> next block
    constexpr uint32_t kEndOfChain = 0xFFFA;
    GuestFrame frame(kFrameBytes);
    const DriveRecord record(drive_record(drive));
    const DriveHeader header(record.header());
    const int32_t blocks = header.directory_blocks();
    uint32_t block = header.directory_location();
    uint32_t buffer = record.directory();
    if (blocks <= 0) return 0;
    for (int32_t i = 0; i < blocks; ++i, buffer += kBlockBytes) {
        const int32_t result = call_game<int32_t>(kReadBlock, drive, block & 0xFFFF, buffer);
        if (result < 0) return result;
        const uint32_t next = call_game<uint32_t>(kNextBlock, drive, block & 0xFFFF);
        if ((next & 0xFFFF) == kEndOfChain) return 0;
        block = next;
    }
    return 0;
}

// Writes the drive's allocation table back to the card, block by block from the header's table location, and marks
// each written block in the table as the end of a chain (0xFFFA). A failed write marks that block 0xFFFF and returns
// the error; otherwise 0.
int32_t vmu_write_fat_blocks(uint32_t drive) {
    constexpr uint32_t kFrameBytes = 32;   // r8..r14 and pr
    constexpr uint32_t kWriteBlock = 0x0C03268C;   // vmu_entry_write_blocks(drive, block number, buffer)
    constexpr uint32_t kEndOfChain = 0xFFFA, kUnreadable = 0xFFFF;
    GuestFrame frame(kFrameBytes);
    const DriveRecord record(drive_record(drive));
    const int32_t blocks = DriveHeader(record.header()).fat_blocks();
    for (int32_t i = 0; i < blocks; ++i) {
        const uint32_t offset = static_cast<uint32_t>(i);
        const uint32_t buffer = (offset << kBlockShift) + record.table();
        const int32_t result = call_game<int32_t>(kWriteBlock, drive,
                                                  DriveHeader(record.header()).fat_location() + offset, buffer);
        const uint32_t written = DriveHeader(record.header()).fat_location() + offset;
        if (result < 0) {
            call_game(kWriteTableValue, drive, written, kUnreadable);
            return result;
        }
        call_game(kWriteTableValue, drive, written, kEndOfChain);
    }
    return 0;
}

// Last table index whose value equals `value` (16 bits), searching downwards;
// -1 when there is none.
int32_t find_last_table_value(uint32_t drive, uint32_t value) {
    GuestFrame frame(20);
    const uint32_t record = drive_record(drive);
    for (int32_t index = static_cast<int32_t>(entry_count(record)) - 1; index >= 0; --index) {
        const uint32_t found = call_game<uint32_t>(read_handler(), DriveRecord(record).table(),
                                                  static_cast<uint32_t>(index) << 1) & 0xFFFF;
        if (found == (value & 0xFFFF)) return index;
    }
    return kNotFound;
}

// Writes `value` at table index `index` through the mode block's write
// handler (a tail call). Indices above the header limit are returned as is.
uint32_t write_table_value(uint32_t drive, uint32_t index, uint32_t value) {
    const uint32_t record = drive_record(drive);
    if (static_cast<int32_t>(index) > DriveHeader(DriveRecord(record).header()).table_limit()) {
        return index;
    }
    const uint32_t handler = load<uint32_t>(load<uint32_t>(kModeBlockPointer) + kWriteHandlerOffset);
    // The original jumps with r0 still holding the index (its `mov r5,r0` for the compare), and some handlers
    // return that r0 unchanged.
    g_cpu.r[0] = index;
    return tail_call_game<uint32_t>(handler, DriveRecord(record).table(), index << 1, value);
}

// -1 when a file entry (data or game type) of the drive has its first block
// equal to `value`; otherwise the value (16 bits) itself.
int32_t check_first_block_conflict(uint32_t drive, uint32_t value) {
    GuestFrame frame(24);
    const uint32_t record = drive_record(drive);
    const uint32_t wanted = value & 0xFFFF;
    for (uint32_t index = 0; static_cast<int32_t>(index) < static_cast<int32_t>(entry_count(record)); ++index) {
        const uint32_t entry = call_game<uint32_t>(kSlotAddress, drive, index);
        const uint32_t type = load<uint8_t>(entry + kEntryType);
        if (type == kEntryTypeData || type == kEntryTypeGame) {
            const uint32_t first_block = call_game<uint32_t>(read_handler(), entry, kEntryFirstBlock) & 0xFFFF;
            if (first_block == wanted) return -1;
        }
    }
    return static_cast<int32_t>(wanted);
}

// Finds a free block in the table whose directory has no conflict; blocks
// that conflict are marked bad and the search continues. -1 when no free
// block is left.
int32_t allocate_block(uint32_t drive) {
    GuestFrame frame(20);
    for (;;) {
        const int32_t index = call_game<uint32_t>(kFindTableValue, drive, kFreeBlock);
        if (index < 0) return -1;
        if (static_cast<int32_t>(call_game<uint32_t>(kCheckBlockConflict, drive, static_cast<uint32_t>(index))) >= 0) {
            return index;
        }
        call_game<uint32_t>(kWriteTableValue, drive, static_cast<uint32_t>(index), kTakenBlock);
    }
}

// Reads the drive's blocks one by one into its buffer; the first negative
// result is returned, 0 when all were read.
int32_t read_drive_blocks(uint32_t drive) {
    GuestFrame frame(24);
    const uint32_t record = drive_record(drive);
    const uint32_t count = static_cast<uint32_t>(DriveHeader(DriveRecord(record).header()).fat_blocks());
    if (static_cast<int32_t>(count) <= 0) return 0;
    for (uint32_t index = 0; static_cast<int32_t>(index) < static_cast<int32_t>(count); ++index) {
        const uint32_t header = DriveRecord(record).header();
        const uint32_t block = DriveHeader(header).fat_location() + index;
        const uint32_t buffer = (index << kBlockShift) + DriveRecord(record).table();
        const int32_t result = static_cast<int32_t>(call_game<uint32_t>(kReadBlock, drive, block, buffer));
        if (result < 0) return result;
    }
    return 0;
}

// Parses a 32-byte directory entry into the 44-byte record `parsed`: type,
// first block, name (zero-terminated), timestamp, size, copy-protect byte
// and header offset.
void copy_entry_fields(uint32_t entry, uint32_t parsed) {
    GuestFrame frame(16);
    {
        GuestFrame local(4);
        store<uint32_t>(parsed + kParsedType, load<uint8_t>(entry + kEntryType));
        for (uint32_t i = 0; i < kNameBytes; ++i) {
            store<uint8_t>(parsed + kParsedName + i, load<uint8_t>(entry + kEntryName + i));
        }
        store<uint8_t>(parsed + kParsedNameEnd, 0);
        for (uint32_t i = 0; i < kDateBytes; ++i) {
            store<uint8_t>(parsed + kParsedTimestamp + i, load<uint8_t>(entry + kEntryDate + i));
        }
        store<uint32_t>(parsed + kParsedFirstBlock,
                        call_game<uint32_t>(read_handler(), entry, kEntryFirstBlock) & 0xFFFF);
        store<uint32_t>(parsed + kParsedSize, call_game<uint32_t>(read_handler(), entry, kEntrySize) & 0xFFFF);
        store<uint8_t>(parsed + kParsedCopyProtect, load<uint8_t>(entry + kEntryCopyProtect));
    }
    // The original releases its local before this last read.
    store<uint16_t>(parsed + kParsedHeaderOffset, call_game<uint32_t>(read_handler(), entry, kEntryHeaderOffset));
}

// Index of the file entry (data or game type) whose name equals `name`
// (compared over up to 12 characters); its fields are copied to `parsed`.
// -1 when there is none.
int32_t find_entry_by_name(uint32_t drive, uint32_t name, uint32_t parsed) {
    GuestFrame frame(24);
    const uint32_t record = drive_record(drive);
    uint32_t entry = DriveRecord(record).directory();
    for (uint32_t index = 0; static_cast<int32_t>(index) < static_cast<int32_t>(entry_count(record)); ++index) {
        const uint32_t type = load<uint8_t>(entry + kEntryType);
        if (type == kEntryTypeData || type == kEntryTypeGame) {
            if (call_game<uint32_t>(kNameLength, name, entry + kEntryName) != 0) {
                call_game<void>(kCopyEntryFields, entry, parsed);
                return static_cast<int32_t>(index);
            }
        }
        entry += kEntryStride;
    }
    return kNotFound;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C036138, vmu_find_last_table_value, game::save::find_last_table_value)
VS2_GAME_FUNCTION(0x0C036248, vmu_write_table_value, game::save::write_table_value)
VS2_GAME_FUNCTION(0x0C0361D2, vmu_check_first_block_conflict, game::save::check_first_block_conflict)
VS2_GAME_FUNCTION(0x0C03618C, vmu_allocate_block, game::save::allocate_block)
VS2_GAME_FUNCTION(0x0C035F0C, vmu_read_drive_blocks, game::save::read_drive_blocks)
VS2_GAME_FUNCTION(0x0C035D5C, vmu_parse_entry, game::save::copy_entry_fields)
VS2_GAME_FUNCTION(0x0C035DE4, vmu_find_entry_by_name, game::save::find_entry_by_name)
VS2_GAME_FUNCTION(0x0C035A1E, vmu_read_dir_blocks, game::save::vmu_read_dir_blocks)
VS2_GAME_FUNCTION(0x0C035F66, vmu_write_fat_blocks, game::save::vmu_write_fat_blocks)
