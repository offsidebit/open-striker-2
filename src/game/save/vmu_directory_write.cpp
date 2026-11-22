// Writing a memory card's directory and allocation table (FAT) back to the card. A block that fails to write is
// marked unusable and replaced by a free one, and the root block is updated to point at the new location.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kWriteBlocks = 0x0C03268C;       // vmu_entry_write_blocks(drive, block, buffer) -> status
constexpr uint32_t kReadTableValue = 0x0C03627C;    // vmu_call_mode_handler(drive, block) -> next block
constexpr uint32_t kWriteTableValue = 0x0C036248;   // vmu_write_table_value(drive, block, value)
constexpr uint32_t kFindFreeBlock = 0x0C03391E;     // (drive, free marker) -> a free block, < 0 when none
constexpr uint32_t kWriteFatBlocks = 0x0C035F66;    // vmu_write_fat_blocks(drive) -> status
constexpr uint32_t kFindFatLocation = 0x0C035FE6;   // (drive) -> first block of a free run for the FAT, < 0 if none
constexpr uint32_t kWriteFat = 0x0C036082;          // vmu_write_fat_with_retry(drive) -> status
constexpr uint32_t kWriteRootBlock = 0x0C035EE2;    // (drive) -> status
constexpr uint32_t kPortIsReady = 0x0C03F238;       // io_port_is_ready(port)
constexpr uint32_t kPortCanStart = 0x0C03F278;      // io_port_can_start(port)
constexpr uint32_t kResetDrive = 0x0C0334D0;        // (drive): called when the port is not ready
constexpr uint32_t kCheckDriveReady = 0x0C022ABC;   // thunk to vmu_slot_check_ready(drive) -> < 0 on error
constexpr uint32_t kEntryAddress = 0x0C036324;      // vmu_slot_addr(drive, index) -> directory entry
constexpr uint32_t kMarkDirty = 0x0C03633E;         // vmu_slot_mark_dirty(drive, index): its directory block
constexpr uint32_t kReleaseHandle = 0x0C03639A;     // vmu_clear_slot_table(handle)
constexpr uint32_t kWriteDirBlocks = 0x0C035BB2;    // vmu_write_dir_blocks(drive) -> status

constexpr int32_t kOk = 0;
constexpr int32_t kErrorNoDrive = -255;
constexpr int32_t kErrorNoFreeBlock = -252;
constexpr int32_t kErrorWriteFailed = -192;
constexpr int32_t kErrorNoHandle = -256;

DriveRecord drive_record(uint32_t drive) {
    const int32_t offset = static_cast<int16_t>(multiply_s16(kDriveRecordBytes, drive));
    return DriveRecord(kDriveRecords + static_cast<uint32_t>(offset));
}

// Writes a 16-bit value into a block buffer through the mode block's handler.
void write_buffer_value(uint32_t buffer, uint32_t offset, uint32_t value) {
    const uint32_t handler = load<uint32_t>(load<uint32_t>(kModeBlockPointer) + kWriteHandlerOffset);
    call_game<void>(handler, buffer, offset, value);
}

}  // namespace

// vmu_write_dir_blocks: writes every dirty directory block of `drive_index` to the card, following the directory's
// block chain. A block that fails is cut out of the chain: marked unusable, a free block takes its
// place (linked from the previous block, or recorded in the root block for the first one) and the write is retried
// there. After any replacement the FAT and the root block are written too. Returns 0, -255 (no card), -252 (no free
// block) or the error of those writes.
int32_t vmu_write_dir_blocks(uint32_t drive_index) {
    GuestFrame frame(44);  // seven saved registers, the return address and three locals
    const uint32_t blockOffsetWord = frame[0], blockCountWord = frame[4], replacedWord = frame[8];

    const DriveRecord drive = drive_record(drive_index);
    const DriveHeader header(drive.header());
    store<int32_t>(blockCountWord, header.directory_blocks());
    uint32_t block = header.directory_location() & 0xFFFF;
    uint32_t previous = 0;  // always set before the second directory block needs it
    store<uint32_t>(replacedWord, 0);

    for (int32_t index = 0; index < load<int32_t>(blockCountWord); ++index) {
        const uint32_t dirty = drive.directory_dirty(static_cast<uint32_t>(index));
        if (load<int8_t>(dirty) == 0) {
            const uint32_t next = call_game<uint32_t>(kReadTableValue, drive_index, block);
            previous = block;
            block = next & 0xFFFF;
            continue;
        }
        store<uint32_t>(blockOffsetWord, static_cast<uint32_t>(index) << kBlockShift);
        for (;;) {
            const uint32_t buffer = drive.directory() + load<uint32_t>(blockOffsetWord);
            const int32_t status = call_game<int32_t>(kWriteBlocks, drive_index, block, buffer);
            if (status == kOk) {
                const uint32_t next = call_game<uint32_t>(kReadTableValue, drive_index, block);
                previous = block;
                store<uint8_t>(dirty, 0);
                block = next & 0xFFFF;
                break;
            }
            if (status == kErrorNoDrive) return status;

            store<uint32_t>(replacedWord, 1);
            const uint32_t next = call_game<uint32_t>(kReadTableValue, drive_index, block) & 0xFFFF;
            call_game<uint32_t>(kWriteTableValue, drive_index, block, kUnusableBlock);
            const int32_t replacement = call_game<int32_t>(kFindFreeBlock, drive_index, kFreeBlock);
            if (replacement < 0) return kErrorNoFreeBlock;
            call_game<uint32_t>(kWriteTableValue, drive_index, static_cast<uint32_t>(replacement), next);
            if (index == 0) {
                write_buffer_value(drive.root_block(), kRootDirectoryLocation, static_cast<uint32_t>(replacement));
            } else {
                call_game<uint32_t>(kWriteTableValue, drive_index, previous, static_cast<uint32_t>(replacement));
            }
            previous = block;
            block = static_cast<uint32_t>(replacement);
        }
    }

    if (load<uint32_t>(replacedWord) == 0) return kOk;
    int32_t status = call_game<int32_t>(kWriteFat, drive_index);
    if (status < 0) return status;
    status = call_game<int32_t>(kWriteRootBlock, drive_index);
    if (status < 0) return status;
    return kOk;
}

// vmu_write_fat_with_retry: writes the FAT of `drive_index`. When that fails (-192) the FAT moves to a free run of
// blocks: its new location goes into the drive header and the root block, the blocks of the new run are marked
// taken, and the write is retried; after a move the root block is written as well. Other errors are not
// reported. Returns 0, -255 (no card) or -192 (no room for the FAT).
int32_t vmu_write_fat_with_retry(uint32_t drive_index) {
    GuestFrame frame(32);  // seven saved registers and the return address
    const DriveRecord drive = drive_record(drive_index);
    bool moved = false;
    for (;;) {
        const int32_t status = call_game<int32_t>(kWriteFatBlocks, drive_index);
        if (status == kErrorNoDrive) return kErrorNoDrive;
        if (status != kErrorWriteFailed) break;

        const int32_t location = call_game<int32_t>(kFindFatLocation, drive_index);
        if (location < 0) return kErrorWriteFailed;
        DriveHeader(drive.header()).set_fat_location(static_cast<uint32_t>(location));
        write_buffer_value(drive.root_block(), kRootFatLocation, static_cast<uint32_t>(location));
        for (int32_t i = 0; i < DriveHeader(drive.header()).fat_blocks(); ++i) {
            const uint32_t fatBlock = DriveHeader(drive.header()).fat_location() + static_cast<uint32_t>(i);
            call_game<uint32_t>(kWriteTableValue, drive_index, fatBlock, kTakenBlock);
        }
        moved = true;
    }
    if (moved) call_game<int32_t>(kWriteRootBlock, drive_index);
    return kOk;
}

// vmu_write_dir_entry: closes the file `handle_address`. When the drive is usable and the file was written, its
// directory entry (type, copy protection, first block, size, header offset, name, time stamp) is filled in and the
// directory and FAT are written; `restart_progress` restarts the drive's progress at 1 of the close's steps first.
// The handle is released in every case but a null one (-256). Returns 0 - also when the drive is not usable - or the
// directory write's error.
int32_t vmu_write_dir_entry(uint32_t handle_address, uint32_t restart_progress) {
    GuestFrame frame(28);  // five saved registers, the return address and the spilled second argument
    store<uint32_t>(frame[0], restart_progress);
    if (handle_address == 0) return kErrorNoHandle;
    const FileHandle handle(handle_address);

    int32_t status = kOk;
    [&] {
        if (drive_record(handle.drive()).enabled() == 0) return;
        if (call_game<int32_t>(kPortCanStart, handle.drive()) == 0) return;
        if (drive_record(handle.drive()).mounted() == 0) return;
        if (call_game<int32_t>(kPortIsReady, handle.drive()) == 0) {
            call_game<void>(kResetDrive, handle.drive());
            return;
        }
        if (call_game<int32_t>(kCheckDriveReady, handle.drive()) < 0) return;
        const uint32_t drive = handle.drive();
        if (handle.mode() == 0) return;

        if (load<uint32_t>(frame[0]) != 0) {
            const DriveRecord record = drive_record(drive);
            record.set_steps_done(1);
            const int32_t kindOffset = static_cast<int16_t>(record.kind() * kKindEntryBytes);
            record.set_steps_total(load<uint32_t>(kKindTable + kKindCloseSteps + static_cast<uint32_t>(kindOffset)));
        }
        const uint32_t entry = call_game<uint32_t>(kEntryAddress, drive, handle.entry());
        store<uint8_t>(entry + kEntryType, handle.kind() == kGameFile ? kEntryTypeGame : kEntryTypeData);
        store<int8_t>(entry + kEntryCopyProtect, handle.copy_protect());
        write_buffer_value(entry, kEntryFirstBlock, handle.first_block());
        write_buffer_value(entry, kEntrySize, handle.size());
        write_buffer_value(entry, kEntryHeaderOffset,
                           static_cast<uint32_t>(static_cast<int32_t>(handle.header_offset())));
        for (uint32_t i = 0; i < kNameBytes; ++i)
            store<int8_t>(entry + kEntryName + i, load<int8_t>(handle.name() + i));
        for (uint32_t i = 0; i < kDateBytes; ++i)
            store<int8_t>(entry + kEntryDate + i, load<int8_t>(handle.date() + i));
        call_game<void>(kMarkDirty, drive, handle.entry());
        status = call_game<int32_t>(kWriteDirBlocks, drive);
        if (status < 0) return;
        call_game<int32_t>(kWriteFat, drive);
        status = kOk;
    }();
    call_game<void>(kReleaseHandle, handle.address());
    return status;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C034184, vmu_write_dir_entry, game::save::vmu_write_dir_entry)
VS2_GAME_FUNCTION(0x0C035BB2, vmu_write_dir_blocks, game::save::vmu_write_dir_blocks)
VS2_GAME_FUNCTION(0x0C036082, vmu_write_fat_with_retry, game::save::vmu_write_fat_with_retry)
