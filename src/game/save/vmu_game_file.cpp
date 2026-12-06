// The memory card's game file (directory type 204), whose blocks lie one after the other from block 0: creating
// it, writing its blocks in order, writing it whole (optionally read back and compared); and the generic block
// loops over an open file handle (writing through the chain or the game-file writer, reading, reading a part).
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
constexpr uint32_t kFindGameEntry = 0x0C035E58;      // vmu_parse_entry_fields(drive, parsed) -> index or -1
constexpr uint32_t kReadTableValue = 0x0C03627C;     // vmu_call_mode_handler(drive, block) -> table value
constexpr uint32_t kWriteTableValue = 0x0C036248;    // vmu_write_table_value(drive, block, value)
constexpr uint32_t kFindFreeEntry = 0x0C035E98;      // vmu_find_free_entry(drive) -> index or -1
constexpr uint32_t kEntryAddress = 0x0C036324;       // vmu_slot_addr(drive, index)
constexpr uint32_t kClaimHandle = 0x0C03636C;        // vmu_claim_name_slot(drive) -> handle or 0
constexpr uint32_t kReadDate = 0x0C03649C;           // rtc_read_date_bcd(destination, source)
constexpr uint32_t kWriteBlocks = 0x0C03268C;        // vmu_entry_write_blocks(drive, block, source) -> status
constexpr uint32_t kWriteNextChainBlock = 0x0C0343C6;  // vmu_write_next_chain_block(handle, source) -> status
constexpr uint32_t kWriteNextGameBlock = 0x0C0344E6;   // vmu_write_next_chain_block_checked(handle, source)
constexpr uint32_t kReadNextBlock = 0x0C03466A;      // vmu_read_next_chain_block(handle, destination) -> status
constexpr uint32_t kCloseFile = 0x0C034184;          // vmu_write_dir_entry(handle, 0)
constexpr uint32_t kCreateGameFile = 0x0C033E12;     // vmu_slot_open_entry_checked(drive, name, date, handle_out)
constexpr uint32_t kOpenFile = 0x0C033CFC;           // vmu_slot_open_entry(drive, name, handle_out) -> status
constexpr uint32_t kCountFreeBlocks = 0x0C033B16;    // vmu_count_free_blocks(drive, mode) -> count or error
constexpr uint32_t kWriteGameFileVerified = 0x0C036AFC;  // vmu_read_file_verify_compare(drive, name, data, blocks;
                                                         // date, flags)

constexpr int32_t kModeGameFile = 2;   // handle mode of a game file being written (blocks in order)
constexpr uint32_t kVerifiedWrite = 0x80000000;  // flags: write through the verifying variant
constexpr uint32_t kKindBlockSteps = 44;          // kind table word: steps of writing a file before its blocks

constexpr int32_t kErrorNoHandle = -256;
constexpr int32_t kErrorNoDrive = -255;
constexpr int32_t kErrorDriveNotReady = -253;
constexpr int32_t kErrorNoSpace = -252;
constexpr int32_t kErrorNameTaken = -250;
constexpr int32_t kErrorNoNameSlot = -249;
constexpr int32_t kErrorCannotCreate = -248;
constexpr int32_t kErrorGameFileExists = -247;
constexpr int32_t kErrorBadMode = -245;
constexpr int32_t kErrorMismatch = -240;

DriveRecord drive_record(uint32_t drive) {
    const int32_t offset = static_cast<int16_t>(multiply_s16(kDriveRecordBytes, drive));
    return DriveRecord(kDriveRecords + static_cast<uint32_t>(offset));
}

uint32_t kind_steps(const DriveRecord& record, uint32_t field) {
    const int32_t kindOffset = static_cast<int16_t>(record.kind() * kKindEntryBytes);
    return load<uint32_t>(kKindTable + field + static_cast<uint32_t>(kindOffset));
}

// Runs `step(handle, buffer)` `count` times (signed count), the buffer advancing a block each time, after
// restarting the drive's progress at 1 of `count`. Returns 0 or the first negative status.
int32_t block_loop(uint32_t handle_address, uint32_t buffer, int32_t count, uint32_t step, uint32_t loopHead) {
    const DriveRecord record = drive_record(FileHandle(handle_address).drive());
    record.set_steps_done(1);
    record.set_steps_total(static_cast<uint32_t>(count));
    for (int32_t i = 0; i < count;) {
        const int32_t status = call_game<int32_t>(step, handle_address, buffer);
        if (status < 0) return status;
        ++i;
        buffer += kBlockBytes;
        if (i < count) loop_back_edge(loopHead);
    }
    return 0;
}

}  // namespace

// vmu_slot_open_entry_checked: creates the game file `name` on `drive` and stores a handle for writing it in
// *handle_out (cleared first). The card must have room for it (a nonzero leading-run limit and block 0 free), no
// file may have that name (-250) and no game file may exist yet (-247); otherwise -248 (also when the name is
// refused or the directory is full), -249 when no handle is free, -255/-253 when the drive is not usable. The handle
// is set up as a game file (kind 1, mode 2) with no block yet, header offset 1, and `date_source`'s time stamp.
int32_t vmu_create_game_file(uint32_t drive, uint32_t name, uint32_t date_source, uint32_t handle_out) {
    GuestFrame frame(84);  // five saved registers, pr, four locals and the parsed entry
    store<uint32_t>(frame[8], date_source);
    store<uint32_t>(frame[4], handle_out);
    const int32_t offset = static_cast<int16_t>(multiply_s16(kDriveRecordBytes, drive));
    store<int32_t>(frame[12], offset);
    store<uint32_t>(frame[0], kDriveRecords + static_cast<uint32_t>(offset));
    store<uint32_t>(load<uint32_t>(frame[4]), 0);
    const DriveRecord record(load<uint32_t>(frame[0]));
    if (record.enabled() == 0) return kErrorNoDrive;
    if (call_game<int32_t>(kPortIsReady, drive) == 0) {
        call_game(kResetDrive, drive);
        return kErrorNoDrive;
    }
    if (call_game<int32_t>(kPortCanStart, drive) == 0) return kErrorNoDrive;
    if (record.mounted() == 0) return kErrorNoDrive;
    if (call_game<int32_t>(kCheckDriveReady, drive) < 0) return kErrorDriveNotReady;

    if (DriveHeader(record.header()).leading_limit() == 0) return kErrorCannotCreate;
    if (call_game<int32_t>(kCheckName, drive, name) < 0) return kErrorCannotCreate;
    if (call_game<int32_t>(kFindEntryByName, drive, name, frame[16]) >= 0) return kErrorNameTaken;
    if (call_game<int32_t>(kFindGameEntry, drive, frame[16]) >= 0) return kErrorGameFileExists;
    if ((call_game<uint32_t>(kReadTableValue, drive, 0u) & 0xFFFF) != kFreeBlock) return kErrorCannotCreate;
    const int32_t entry = call_game<int32_t>(kFindFreeEntry, drive);
    if (entry < 0) return kErrorCannotCreate;
    call_game(kEntryAddress, drive, entry);  // (result unused)
    const FileHandle handle(call_game<uint32_t>(kClaimHandle, drive));
    if (!handle) return kErrorNoNameSlot;

    handle.set_kind(static_cast<int32_t>(kGameFile));
    handle.set_mode(kModeGameFile);
    handle.set_entry(entry);
    handle.set_first_block(kNoBlock);
    handle.set_size(0);
    handle.set_drive(drive);
    handle.set_header_offset(1);
    handle.set_copy_protect(0);
    uint32_t destination = handle.name();
    for (uint32_t source = name; load<int8_t>(source) != 0; ++source) {
        loop_back_edge(0x0C033F4C);
        store<int8_t>(destination++, load<int8_t>(source));
    }
    store<uint8_t>(destination, 0);
    call_game(kReadDate, handle.date(), load<uint32_t>(frame[8]));
    store<uint32_t>(load<uint32_t>(frame[4]), handle.address());
    return 0;
}

// vmu_write_next_chain_block_checked: writes one 512-byte block from `source` as the game file's next block: the
// block numbered by the file's current size, which must be free and below the card's leading-run limit (else -252).
// It is marked as the chain's end and linked from the previous block (or becomes the first block). Returns 0,
// -255/-253 when the drive is not usable, or the write's error.
int32_t vmu_write_next_game_block(uint32_t handle_address, uint32_t source) {
    GuestFrame frame(28);  // four saved registers, pr, the source and the drive record
    store<uint32_t>(frame[0], source);
    const FileHandle handle(handle_address);
    store<uint32_t>(frame[4], drive_record(handle.drive()).address());
    if (call_game<int32_t>(kPortIsReady, handle.drive()) == 0) {
        call_game(kResetDrive, handle.drive());
        return kErrorNoDrive;
    }
    if (call_game<int32_t>(kPortCanStart, handle.drive()) == 0) return kErrorNoDrive;
    if (drive_record(handle.drive()).mounted() == 0) return kErrorNoDrive;
    if (call_game<int32_t>(kCheckDriveReady, handle.drive()) < 0) return kErrorDriveNotReady;

    const uint32_t block = handle.size();
    const uint32_t drive = handle.drive();
    if ((call_game<uint32_t>(kReadTableValue, drive, block) & 0xFFFF) != kFreeBlock) return kErrorNoSpace;
    const DriveHeader header(DriveRecord(load<uint32_t>(frame[4])).header());
    if (static_cast<int32_t>(handle.size()) >= header.leading_limit()) return kErrorNoSpace;
    const int32_t status = call_game<int32_t>(kWriteBlocks, drive, block, load<uint32_t>(frame[0]));
    if (status < 0) return status;
    call_game(kWriteTableValue, drive, block, kTakenBlock);
    const uint32_t shortBlock = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(block)));
    if (handle.first_block() == kUnusableBlock) {
        handle.set_first_block(shortBlock);
    } else {
        call_game(kWriteTableValue, drive, handle.last_block(), block);
    }
    handle.set_last_block(shortBlock);
    handle.set_size(static_cast<int32_t>(handle.size() + 1));
    return 0;
}

// vmu_write_dir_entry_chain: writes `count` 512-byte blocks from `source` to the open file `handle`, through the
// chain writer (mode 1) or the game-file writer (mode 2). Returns 0, -256 without a handle, -255 when the drive is
// not enabled, -245 for another mode, or the first error.
int32_t vmu_write_file_blocks(uint32_t handle_address, uint32_t source, int32_t count) {
    GuestFrame frame(28);  // six saved registers and pr
    const FileHandle handle(handle_address);
    if (!handle) return kErrorNoHandle;
    if (drive_record(handle.drive()).enabled() == 0) return kErrorNoDrive;
    uint32_t step;
    if (handle.mode() == 1) {
        step = kWriteNextChainBlock;
    } else if (handle.mode() == 2) {
        step = kWriteNextGameBlock;
    } else {
        return kErrorBadMode;
    }
    return block_loop(handle_address, source, count, step, 0x0C03439C);
}

// vmu_read_next_chain_block_wrap: reads `count` blocks of the open file `handle` into `destination`. Returns 0, -256
// without a handle, -255 when the drive is not enabled, or the first error.
int32_t vmu_read_file_blocks(uint32_t handle_address, uint32_t destination, int32_t count) {
    GuestFrame frame(24);  // five saved registers and pr
    const FileHandle handle(handle_address);
    if (!handle) return kErrorNoHandle;
    if (drive_record(handle.drive()).enabled() == 0) return kErrorNoDrive;
    return block_loop(handle_address, destination, count, kReadNextBlock, 0x0C034642);
}

// vmu_slot_next_entry_open: reads `count` blocks (the stack argument; 0 = up to the end of the file) of the file
// `name` from its block `first` into `destination`, and closes it. Returns 0 or the first error.
int32_t vmu_read_file_part(uint32_t drive, uint32_t name, uint32_t destination, uint32_t first) {
    constexpr uint32_t kFileBlocks = 0x0C0353B8;  // vmu_slot_next_entry(drive, name) -> blocks of the file
    constexpr uint32_t kSkipBlocks = 0x0C036C1C;  // vmu_call_mode_handler_clear_65530(handle, blocks, 0)
    uint32_t count = stack_argument(0);
    GuestFrame frame(40);  // five saved registers, pr, the handle word and copies of the arguments
    store<uint32_t>(frame[8], name);
    store<uint32_t>(frame[12], destination);
    store<uint32_t>(frame[4], first);
    if (count == 0) {
        const int32_t blocks = call_game<int32_t>(kFileBlocks, drive, load<uint32_t>(frame[8]));
        if (blocks < 0) return blocks;
        count = static_cast<uint32_t>(blocks) - load<uint32_t>(frame[4]);
    }
    int32_t status = call_game<int32_t>(kOpenFile, drive, load<uint32_t>(frame[8]), frame[0]);
    if (status < 0) return status;
    const DriveRecord record = drive_record(drive);
    record.set_steps_done(1);
    record.set_steps_total(count);
    call_game(kSkipBlocks, load<uint32_t>(frame[0]), load<uint32_t>(frame[4]), 0u);
    status = 0;
    uint32_t buffer = load<uint32_t>(frame[12]);
    for (uint32_t i = 0; i < count;) {
        const int32_t read = call_game<int32_t>(kReadNextBlock, load<uint32_t>(frame[0]), buffer);
        if (read < 0) {
            status = read;
            break;
        }
        ++i;
        buffer += kBlockBytes;
        if (i < count) loop_back_edge(0x0C036CEC);
    }
    call_game(kCloseFile, load<uint32_t>(frame[0]), 0u);
    return status;
}

// vmu_read_file_verify_compare: creates the game file `name` (date source and the handle's byte +1 are the two
// stack arguments), writes its `blocks` blocks from `data`, then reopens it and compares every block read back
// (through the drive's 2 KB buffer at 0C1B53C8) with the data. The directory entry is written after the writes and
// again at the end, also when a block fails. Returns 0, a negative error of the callees, or -240 when a block
// differs.
int32_t vmu_write_game_file_verified(uint32_t drive, uint32_t name, uint32_t data, uint32_t blocks) {
    constexpr uint32_t kCompareBlock = 0x0C03F218;  // vmsfs_memcmp(a, b): 0 when equal
    constexpr uint32_t kReadBuffers = 0x0C1B53C8;
    constexpr uint32_t kReadBufferShift = 11;       // 2 KB per drive
    const uint32_t dateSource = stack_argument(0), handleByte = stack_argument(1);
    GuestFrame frame(44);  // seven saved registers, pr, the handle word and copies of `name` and `data`
    store<uint32_t>(frame[4], name);
    store<uint32_t>(frame[8], data);
    const uint32_t handleWord = frame[0];
    const auto handle = [handleWord] { return load<uint32_t>(handleWord); };

    int32_t status = call_game<int32_t>(kCreateGameFile, drive, load<uint32_t>(frame[4]), dateSource, handleWord);
    if (status < 0) return status;
    FileHandle(handle()).set_copy_protect(static_cast<uint8_t>(handleByte));
    const DriveRecord record = drive_record(drive);
    record.set_steps_done(1);
    record.set_steps_total(kind_steps(record, kKindBlockSteps) + 2 * blocks);

    const auto finish = [&](int32_t result) {
        call_game(kCloseFile, handle(), 0u);
        return result;
    };
    uint32_t source = load<uint32_t>(frame[8]);
    for (uint32_t block = 0; block < blocks;) {
        status = call_game<int32_t>(kWriteNextGameBlock, handle(), source);
        if (status < 0) return finish(status);
        ++block;
        source += kBlockBytes;
        if (block < blocks) loop_back_edge(0x0C036B64);
    }
    call_game(kCloseFile, handle(), 0u);

    status = call_game<int32_t>(kOpenFile, drive, load<uint32_t>(frame[4]), handleWord);
    if (status < 0) return status;
    const uint32_t buffer = kReadBuffers + (drive << kReadBufferShift);
    uint32_t expected = load<uint32_t>(frame[8]);
    for (uint32_t block = 0; block < blocks;) {
        status = call_game<int32_t>(kReadNextBlock, handle(), buffer);
        if (status < 0) return finish(status);
        if (call_game<uint32_t>(kCompareBlock, buffer, expected) != 0) return finish(kErrorMismatch);
        ++block;
        expected += kBlockBytes;
        if (block < blocks) loop_back_edge(0x0C036BAA);
    }
    return finish(0);
}

// vmu_write_file_verified_dir: writes the game file `name` on `drive` from `blocks` blocks at `data` (stack
// arguments: the date source and flags; flags bit 31 = read it back and compare, the low byte is the copy-protect
// byte). There must be `blocks` free blocks (-252). Returns 0 or a negative error.
int32_t vmu_write_game_file(uint32_t drive, uint32_t name, uint32_t data, uint32_t blocks) {
    const uint32_t dateSource = stack_argument(0), flags = stack_argument(1);
    GuestFrame frame(36);  // five saved registers, pr, the handle word and copies of `name` and `data`
    store<uint32_t>(frame[8], name);
    store<uint32_t>(frame[4], data);
    const uint32_t handleWord = frame[0];
    const int32_t free = call_game<int32_t>(kCountFreeBlocks, drive, 1u);
    if (free < 0) return free;
    if (static_cast<uint32_t>(free) < blocks) return kErrorNoSpace;
    if ((flags & kVerifiedWrite) != 0) {
        const PushedWords pushed{flags, dateSource};
        return call_game<int32_t>(kWriteGameFileVerified, drive, load<uint32_t>(frame[8]), load<uint32_t>(frame[4]),
                                  blocks);
    }
    int32_t status = call_game<int32_t>(kCreateGameFile, drive, load<uint32_t>(frame[8]), dateSource, handleWord);
    if (status < 0) return status;
    FileHandle(load<uint32_t>(handleWord)).set_copy_protect(static_cast<uint8_t>(flags));
    const DriveRecord record = drive_record(drive);
    record.set_steps_done(1);
    record.set_steps_total(kind_steps(record, kKindBlockSteps) + blocks);
    status = 0;
    uint32_t source = load<uint32_t>(frame[4]);
    for (uint32_t block = 0; block < blocks;) {
        const int32_t written = call_game<int32_t>(kWriteNextGameBlock, load<uint32_t>(handleWord), source);
        if (written < 0) {
            status = written;
            break;
        }
        ++block;
        source += kBlockBytes;
        if (block < blocks) loop_back_edge(0x0C036AAC);
    }
    call_game(kCloseFile, load<uint32_t>(handleWord), 0u);
    return status;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C033E12, vmu_slot_open_entry_checked, game::save::vmu_create_game_file)
VS2_GAME_FUNCTION(0x0C0344E6, vmu_write_next_chain_block_checked, game::save::vmu_write_next_game_block)
VS2_GAME_FUNCTION(0x0C034300, vmu_write_dir_entry_chain, game::save::vmu_write_file_blocks)
VS2_GAME_FUNCTION(0x0C0345F2, vmu_read_next_chain_block_wrap, game::save::vmu_read_file_blocks)
VS2_GAME_FUNCTION(0x0C036C82, vmu_slot_next_entry_open, game::save::vmu_read_file_part)
VS2_GAME_FUNCTION(0x0C036AFC, vmu_read_file_verify_compare, game::save::vmu_write_game_file_verified)
VS2_GAME_FUNCTION(0x0C0369E4, vmu_write_file_verified_dir, game::save::vmu_write_game_file)
