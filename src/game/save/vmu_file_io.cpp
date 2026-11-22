// Reading and writing memory-card files block by block through an open file handle.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kPortIsReady = 0x0C03F238;       // io_port_is_ready(port)
constexpr uint32_t kPortCanStart = 0x0C03F278;      // io_port_can_start(port)
constexpr uint32_t kResetDrive = 0x0C0334D0;        // (drive): called when the port is not ready
constexpr uint32_t kCheckDriveReady = 0x0C022ABC;   // thunk to vmu_slot_check_ready(drive) -> < 0 on error
constexpr uint32_t kReadBlocks = 0x0C0325B8;        // vmu_entry_read_blocks(drive, block, buffer) -> status
constexpr uint32_t kReadTableValue = 0x0C03627C;    // vmu_call_mode_handler(drive, block) -> next block
constexpr uint32_t kCountFreeBlocks = 0x0C033B16;   // vmu_count_free_blocks(drive, mode) -> count or error
constexpr uint32_t kExistingFileBlocks = 0x0C0353B8; // vmu_slot_next_entry(drive, name) -> blocks of a same-named file
constexpr uint32_t kCreateFile = 0x0C033F7A;        // vmu_create_file(drive, name, date source, handle_out)
constexpr uint32_t kReadNextBlock = 0x0C03466A;     // vmu_read_next_chain_block(handle, destination) -> status
constexpr uint32_t kWriteNextBlock = 0x0C0343C6;    // vmu_write_next_chain_block(handle, source) -> status
constexpr uint32_t kCloseFile = 0x0C034184;         // vmu_write_dir_entry(handle, restart progress) -> status
constexpr uint32_t kWriteFileVerified = 0x0C0368F0; // vmu_write_file_verified(drive, name, data, blocks; date, flags)

constexpr uint32_t kVerifiedWrite = 0x80000000;     // flags: write through vmu_write_file_verified

constexpr int32_t kErrorNoDrive = -255;
constexpr int32_t kErrorDriveNotReady = -253;
constexpr int32_t kErrorNoSpace = -252;
constexpr int32_t kErrorBrokenChain = -191;
constexpr int32_t kErrorChainEndsEarly = -65536;

DriveRecord drive_record(uint32_t drive) {
    const int32_t offset = static_cast<int16_t>(multiply_s16(kDriveRecordBytes, drive));
    return DriveRecord(kDriveRecords + static_cast<uint32_t>(offset));
}

}  // namespace

// vmu_read_next_chain_block: reads the file's next block into `destination` and advances along its chain.
// Returns the blocks left after this one, 0 when the file was already read to its end, -255/-253 when the drive is
// not usable, -191 when the chain reaches a free or unusable block, -65536 when it ends before the file's size, or
// the read's error.
int32_t vmu_read_next_chain_block(uint32_t handle_address, uint32_t destination) {
    GuestFrame frame(20);  // three saved registers, the return address and the spilled destination
    store<uint32_t>(frame[0], destination);
    const FileHandle handle(handle_address);
    if (call_game<int32_t>(kPortIsReady, handle.drive()) == 0) {
        call_game<void>(kResetDrive, handle.drive());
        return kErrorNoDrive;
    }
    if (call_game<int32_t>(kPortCanStart, handle.drive()) == 0) return kErrorNoDrive;
    if (drive_record(handle.drive()).mounted() == 0) return kErrorNoDrive;
    if (call_game<int32_t>(kCheckDriveReady, handle.drive()) < 0) return kErrorDriveNotReady;

    const uint32_t drive = handle.drive();
    if (handle.block() == kTakenBlock) {
        return handle.blocks_left() != 0 ? kErrorChainEndsEarly : 0;
    }
    if (handle.blocks_left() == 0) return 0;
    if (handle.block() == kFreeBlock || handle.block() == kUnusableBlock) return kErrorBrokenChain;

    const uint32_t block = handle.block();
    const int32_t status = call_game<int32_t>(kReadBlocks, drive, block, load<uint32_t>(frame[0]));
    if (status < 0) return status;
    handle.set_block(call_game<uint32_t>(kReadTableValue, drive, block) & 0xFFFF);
    const uint32_t left = handle.blocks_left() - 1;
    handle.set_blocks_left(left);
    return static_cast<int32_t>(left);
}

// vmu_write_next_chain_block: writes one 512-byte block from `source` into a newly allocated block of the file being
// written and links it at the chain's end (the first block becomes the file's first block). A block whose write
// fails is marked unusable (0xFFFF) and the write retried on the last free block of the table, until one succeeds
// or none is left. Returns 0, -255/-253 when the drive is not usable (also when the first write reports -255), or
// -252 when no free block remains. Note the retry counts any nonzero result as a failure, the first write only a
// negative one, as in the original.
int32_t vmu_write_next_chain_block(uint32_t handle_address, uint32_t source) {
    constexpr uint32_t kAllocateBlock = 0x0C03618C;   // vmu_allocate_block(drive) -> block or < 0
    constexpr uint32_t kWriteBlock = 0x0C03268C;      // vmu_entry_write_blocks(drive, block, source) -> status
    constexpr uint32_t kWriteTableValue = 0x0C036248; // vmu_write_table_value(drive, index, value)
    constexpr uint32_t kFindLastValue = 0x0C036138;   // vmu_find_last_table_value(drive, value) -> index or -1
    GuestFrame frame(32);  // seven saved registers and the return address
    const FileHandle handle(handle_address);
    if (call_game<int32_t>(kPortIsReady, handle.drive()) == 0) {
        call_game<void>(kResetDrive, handle.drive());
        return kErrorNoDrive;
    }
    if (call_game<int32_t>(kPortCanStart, handle.drive()) == 0) return kErrorNoDrive;
    if (drive_record(handle.drive()).mounted() == 0) return kErrorNoDrive;
    if (call_game<int32_t>(kCheckDriveReady, handle.drive()) < 0) return kErrorDriveNotReady;

    const uint32_t drive = handle.drive();
    int32_t block = call_game<int32_t>(kAllocateBlock, drive);
    if (block < 0) return kErrorNoSpace;
    int32_t status = call_game<int32_t>(kWriteBlock, drive, block, source);
    if (status < 0) {
        if (status == kErrorNoDrive) return status;
        do {
            call_game(kWriteTableValue, drive, block, kUnusableBlock);
            block = call_game<int32_t>(kFindLastValue, drive, kFreeBlock);
            if (block < 0) return kErrorNoSpace;
            status = call_game<int32_t>(kWriteBlock, drive, block, source);
        } while (status != 0);
    }
    call_game(kWriteTableValue, drive, block, kTakenBlock);
    const uint32_t chainBlock = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(block)));
    if (handle.first_block() == kUnusableBlock) {
        handle.set_first_block(chainBlock);
    } else {
        call_game(kWriteTableValue, drive, handle.last_block(), block);
    }
    handle.set_last_block(chainBlock);
    handle.set_size(static_cast<int32_t>(handle.size() + 1));
    return 0;
}

// vmu_write_file: writes `blocks` 512-byte blocks from `data` as the file `name` on `drive`. There must be room for
// them (the free blocks plus those of a same-named file it replaces), else -252 or the count's error. With bit 31 of
// `flags` the verified writer does the work. Otherwise the file is created (its copy protection byte from `flags`),
// the drive's progress restarts at 1 of the write's steps plus one per block, the blocks are written and the file is
// closed - also after a failed block. Stack arguments: the date source, then the flags. Returns 0 or the error.
int32_t vmu_write_file(uint32_t drive, uint32_t name, uint32_t data, uint32_t blocks) {
    const uint32_t dateSource = stack_argument(0);
    const uint32_t flags = stack_argument(1);
    GuestFrame frame(32);  // five saved registers, the return address, the handle word and the spilled data address
    const uint32_t handleWord = frame[0];
    store<uint32_t>(frame[4], data);

    int32_t room = call_game<int32_t>(kCountFreeBlocks, drive, 0u);
    const int32_t replaced = call_game<int32_t>(kExistingFileBlocks, drive, name);
    if (replaced > 0) room += replaced;
    if (room < 0) return room;
    if (static_cast<uint32_t>(room) < blocks) return kErrorNoSpace;

    if ((flags & kVerifiedWrite) != 0) {
        const PushedWords pushed{flags, dateSource};
        return call_game<int32_t>(kWriteFileVerified, drive, name, load<uint32_t>(frame[4]), blocks);
    }

    int32_t status = call_game<int32_t>(kCreateFile, drive, name, dateSource, handleWord);
    if (status < 0) return status;
    FileHandle(load<uint32_t>(handleWord)).set_copy_protect(static_cast<uint8_t>(flags));
    const DriveRecord record = drive_record(drive);
    uint32_t source = load<uint32_t>(frame[4]);
    record.set_steps_done(1);
    const int32_t kindOffset = static_cast<int16_t>(record.kind() * kKindEntryBytes);
    record.set_steps_total(load<uint32_t>(kKindTable + kKindWriteSteps + static_cast<uint32_t>(kindOffset)) + blocks);

    status = 0;
    for (uint32_t written = 0; written < blocks; ++written, source += kBlockBytes) {
        status = call_game<int32_t>(kWriteNextBlock, load<uint32_t>(handleWord), source);
        if (status < 0) break;
    }
    if (status >= 0) status = 0;
    call_game<int32_t>(kCloseFile, load<uint32_t>(handleWord), 0u);
    return status;
}

// vmu_read_file: reads `blocks` 512-byte blocks of the file `name` on `drive` into `destination` - with `blocks` 0,
// as many as the file has (vmu_slot_next_entry). The file is opened (its handle in the frame), the drive's progress
// restarts at 1 of `blocks` steps, the blocks are read along the file's chain and the directory entry is written
// back - also after a failed read. Returns 0 or the error.
int32_t vmu_read_file(uint32_t drive, uint32_t name, uint32_t destination, uint32_t blocks) {
    constexpr uint32_t kOpenFile = 0x0C033CFC;   // vmu_slot_open_entry(drive, name, handle_out) -> status
    GuestFrame frame(36);  // five saved registers, the return address, the handle word and the spilled arguments
    const uint32_t handleWord = frame[0];
    if (blocks == 0) {
        const int32_t fileBlocks = call_game<int32_t>(kExistingFileBlocks, drive, name);
        if (fileBlocks < 0) return fileBlocks;
        blocks = static_cast<uint32_t>(fileBlocks);
    }
    int32_t status = call_game<int32_t>(kOpenFile, drive, name, handleWord);
    if (status < 0) return status;
    const DriveRecord record = drive_record(drive);
    record.set_steps_done(1);
    record.set_steps_total(blocks);
    status = 0;
    uint32_t target = destination;
    for (uint32_t read = 0; read < blocks; ++read, target += kBlockBytes) {
        status = call_game<int32_t>(kReadNextBlock, load<uint32_t>(handleWord), target);
        if (status < 0) break;
    }
    if (status >= 0) status = 0;
    call_game<int32_t>(kCloseFile, load<uint32_t>(handleWord), 0u);
    return status;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C03466A, vmu_read_next_chain_block, game::save::vmu_read_next_chain_block)
VS2_GAME_FUNCTION(0x0C0367DE, vmu_write_file, game::save::vmu_write_file)
VS2_GAME_FUNCTION(0x0C03673A, vmu_read_file, game::save::vmu_read_file)
VS2_GAME_FUNCTION(0x0C0343C6, vmu_write_next_chain_block, game::save::vmu_write_next_chain_block)
