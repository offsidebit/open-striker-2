// Scans of a memory card's allocation table (FAT) and directory through the drive record (records.h): the first
// block in use, the highest free block, the directory entry of a file by its first block, a consistency check of
// every link, seeking an open file's block chain, and writing a run of blocks of a game file.
//
// Table values and directory fields are read through the mode block's 16-bit read handler, and every header field
// is read again where the library reads it.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kReadTableValue = 0x0C03627C;   // vmu_call_mode_handler(drive, block) -> table value

// The drive record of `drive`, through the library's 16-bit multiplication (left in MACL).
DriveRecord drive_record(uint32_t drive) {
    const int16_t offset = static_cast<int16_t>(multiply_s16(drive, kDriveRecordBytes));
    return DriveRecord(kDriveRecords + static_cast<uint32_t>(static_cast<int32_t>(offset)));
}

// The mode block's handler that reads the 16-bit value at a byte offset of a buffer.
uint32_t read_u16(uint32_t buffer, uint32_t byteOffset) {
    const uint32_t handler = load<uint32_t>(load<uint32_t>(kModeBlockPointer) + kReadHandlerOffset);
    return call_game<uint32_t>(handler, buffer, byteOffset) & 0xFFFF;
}

int32_t block_count(DriveRecord record) { return static_cast<int32_t>(DriveHeader(record.header()).block_count()); }

}  // namespace

// The first block whose table value is neither free (0xFFFC) nor unusable (0xFFFF), or -1.
int32_t vmu_first_used_block(uint32_t drive) {
    constexpr uint32_t kLoopHead = 0x0C035734;
    GuestFrame frame(16);   // r12..r14 and pr
    const DriveRecord record = drive_record(drive);
    for (int32_t block = 0; block < block_count(record); ++block) {
        loop_back_edge(kLoopHead);   // the original enters the loop through its bound check, the back edge
        const uint32_t value = read_u16(record.table(), static_cast<uint32_t>(block) << 1);
        if (value != kFreeBlock && value != kUnusableBlock) return block;
    }
    return -1;
}

// The highest free block (table value 0xFFFC) at or above `lowest`, or -1.
int32_t vmu_last_free_block(uint32_t drive, int32_t lowest) {
    constexpr uint32_t kLoopHead = 0x0C035792;
    GuestFrame frame(24);   // r10..r14 and pr
    const DriveRecord record = drive_record(drive);
    int32_t block = block_count(record) - 1;
    if (block < lowest) return -1;
    for (;;) {
        if (read_u16(record.table(), static_cast<uint32_t>(block) << 1) == kFreeBlock) return block;
        --block;
        if (block < lowest) return -1;
        loop_back_edge(kLoopHead);
    }
}

// The directory entry (its address) whose type byte is set and whose first block is `firstBlock`, or 0. The
// directory is scanned for as many entries as the card has blocks.
uint32_t vmu_entry_by_first_block(uint32_t drive, uint32_t firstBlock) {
    constexpr uint32_t kLoopHead = 0x0C0357F4;
    GuestFrame frame(24);   // r11..r14, pr and the block asked for
    store<uint32_t>(frame[0], firstBlock);
    const DriveRecord record = drive_record(drive);
    uint32_t entry = record.directory();
    for (int32_t index = 0; index < block_count(record); ++index, entry += kEntryStride) {
        loop_back_edge(kLoopHead);   // the original enters the loop through its bound check, the back edge
        if (load<uint8_t>(entry + kEntryType) == 0) continue;
        if (read_u16(entry, kEntryFirstBlock) == load<uint32_t>(frame[0])) return entry;
    }
    return 0;
}

// Checks every table value from block 0 to the header's table limit: a link (anything but 0xFFFA, 0xFFFC and
// 0xFFFF) of a block on the card must name a block on the card, and one of a block past the card must not exceed
// the table limit. Returns 0, or -1 for a bad link.
int32_t vmu_check_table_links(uint32_t drive) {
    constexpr uint32_t kLoopHead = 0x0C035848;
    GuestFrame frame(16);   // r12..r14 and pr
    const DriveRecord record = drive_record(drive);
    const auto table_limit = [record] { return DriveHeader(record.header()).table_limit(); };
    for (int32_t block = 0; block < table_limit() + 1; ++block) {
        loop_back_edge(kLoopHead);   // the original enters the loop through its bound check, the back edge
        const uint32_t value = call_game<uint32_t>(kReadTableValue, drive, static_cast<uint32_t>(block)) & 0xFFFF;
        if (value == kTakenBlock || value == kFreeBlock || value == kUnusableBlock) continue;
        const int32_t link = static_cast<int32_t>(value);
        if (block < block_count(record)) {
            if (link >= block_count(record)) return -1;
        } else if (link >= table_limit() + 1) {
            return -1;
        }
    }
    return 0;
}

// Moves the open file `handle` back to its first block and then `count` blocks along its chain, counting them off
// its blocks left. Returns the blocks left; 0 when the chain ends exactly as the blocks run out, -65536 (0xFFFF0000)
// when the chain and the count of blocks left disagree.
int32_t vmu_file_seek_blocks(uint32_t handleAddress, uint32_t count) {
    constexpr uint32_t kLoopHead = 0x0C036C3A;
    constexpr int32_t kMismatch = -65536;
    GuestFrame frame(20);   // r11..r14 and pr
    const FileHandle handle(handleAddress);
    const uint32_t drive = handle.drive();
    handle.set_block(handle.first_block());
    for (uint32_t step = 0; step < count;) {
        if (handle.block() == kTakenBlock) return handle.blocks_left() != 0 ? kMismatch : 0;
        if (handle.blocks_left() == 0) return kMismatch;
        const uint32_t next = call_game<uint32_t>(kReadTableValue, drive, handle.block());
        ++step;
        handle.set_block(next & 0xFFFF);
        handle.set_blocks_left(handle.blocks_left() - 1);
        if (step >= count) break;
        loop_back_edge(kLoopHead);
    }
    return static_cast<int32_t>(handle.blocks_left());
}

// Writes `count` blocks from `source` (512 bytes each) to blocks `first`, `first` + 1, ... of the game file `name`
// on `drive` (`count` is the fifth argument, on the caller's stack), after checking the file and its block chain;
// the drive's progress (+48/+52) is set to 1 of `count` first. Returns 0, the first negative result of the
// checks or writes, -245 when the file is not a game file, -256 when the blocks do not lie within the file.
int32_t vmu_write_game_file_blocks(uint32_t drive, uint32_t name, uint32_t source, uint32_t first) {
    constexpr uint32_t kGetFileInfo = 0x0C0334FC;      // vmu_slot_validate_and_read(drive, name, info)
    constexpr uint32_t kCheckBlockChain = 0x0C0363A6;  // vmu_check_chain_links(drive, name)
    constexpr uint32_t kWriteBlock = 0x0C03268C;       // vmu_entry_write_blocks(drive, block, source)
    constexpr uint32_t kInfoSize = 4, kInfoIsGame = 6;  // of the information record: u16 blocks, u8 game file
    constexpr int32_t kErrorNotGame = -245, kErrorRange = -256;
    constexpr uint32_t kLoopHead = 0x0C036E28;
    const uint32_t count = stack_argument(0);
    GuestFrame frame(56);   // r9..r14, pr, the name and the 18-byte information record
    const uint32_t info = frame[4];
    store<uint32_t>(frame[0], name);
    const DriveRecord record = drive_record(drive);
    record.set_steps_done(1);
    record.set_steps_total(count);
    int32_t result = call_game<int32_t>(kGetFileInfo, drive, load<uint32_t>(frame[0]), info);
    if (result < 0) return result;
    if (load<uint8_t>(info + kInfoIsGame) != 1) return kErrorNotGame;
    const uint32_t blocks = load<uint16_t>(info + kInfoSize);
    if (first >= blocks || count > blocks || first + count > blocks) return kErrorRange;
    result = call_game<int32_t>(kCheckBlockChain, drive, load<uint32_t>(frame[0]));
    if (result < 0) return result;
    for (uint32_t i = 0; i < count;) {
        result = call_game<int32_t>(kWriteBlock, drive, first + i, source);
        if (result < 0) return result;
        ++i;
        source += kBlockBytes;
        if (i >= count) break;
        loop_back_edge(kLoopHead);
    }
    return 0;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C03571A, vmu_clear_slot_flags_mask65535, game::save::vmu_first_used_block)
VS2_GAME_FUNCTION(0x0C03576A, vmu_clear_slot_flags_mask65532, game::save::vmu_last_free_block)
VS2_GAME_FUNCTION(0x0C0357BE, vmu_clear_slot_flags, game::save::vmu_entry_by_first_block)
VS2_GAME_FUNCTION(0x0C03582E, vmu_call_mode_handler_mask, game::save::vmu_check_table_links)
VS2_GAME_FUNCTION(0x0C036C1C, vmu_call_mode_handler_clear_65530, game::save::vmu_file_seek_blocks)
VS2_GAME_FUNCTION(0x0C036DAA, vmu_check_chain_write_entry, game::save::vmu_write_game_file_blocks)
