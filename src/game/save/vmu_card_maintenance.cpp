// Whole-card maintenance of a memory card: formatting it, rewriting its directory chain, finding spare blocks for
// the directory and the allocation table, moving the file blocks together (defragmenting), and copying the whole
// card image block by block.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kPortIsReady = 0x0C03F238;        // io_port_is_ready(port)
constexpr uint32_t kResetDrive = 0x0C0334D0;         // vmu_reset_drive_state(drive): called when the port is not ready
constexpr uint32_t kPortCanStart = 0x0C03F278;       // io_port_can_start(port)
constexpr uint32_t kCheckDriveReady = 0x0C022ABC;    // thunk to vmu_slot_check_ready(drive) -> < 0 on error
constexpr uint32_t kMemSet = 0x0C03CE68;             // mem_set_bytes(destination, value, count)
constexpr uint32_t kReadBlocks = 0x0C0325B8;         // vmu_entry_read_blocks(drive, block, buffer) -> status
constexpr uint32_t kWriteBlocks = 0x0C03268C;        // vmu_entry_write_blocks(drive, block, buffer) -> status
constexpr uint32_t kReadTableValue = 0x0C03627C;     // vmu_call_mode_handler(drive, block) -> table value
constexpr uint32_t kWriteTableValue = 0x0C036248;    // vmu_write_table_value(drive, block, value)
constexpr uint32_t kFindLastValue = 0x0C036138;      // vmu_find_last_table_value(drive, value) -> index or -1
constexpr uint32_t kFindValueDownward = 0x0C0339A8;  // vmu_slot_entry_setup(drive, value, low, high) -> index or -1
constexpr uint32_t kFindSpareBlock = 0x0C03391E;     // vmu_slot_entry_wrap(drive, value) -> block or -1
constexpr uint32_t kRewriteDirectory = 0x0C035A8E;   // vmu_read_dir_blocks_full(drive)
constexpr uint32_t kWriteRootBlock = 0x0C035EE2;     // vmu_slot_write_blocks_by_index(drive)
constexpr uint32_t kWriteDirBlocks = 0x0C035BB2;     // vmu_write_dir_blocks(drive) -> status
constexpr uint32_t kWriteFatWithRetry = 0x0C036082;  // vmu_write_fat_with_retry(drive) -> status
constexpr uint32_t kGetMediaInfo = 0x0C0324E8;       // vmu_entry_get_media_info(drive, header) -> < 0 on error
constexpr uint32_t kCheckHeader = 0x0C03659C;        // vmu_check_slot_valid(drive record) -> < 0 when invalid
constexpr uint32_t kReadDate = 0x0C03649C;           // rtc_read_date_bcd(destination, source)
constexpr uint32_t kReadSystemArea = 0x0C03629E;     // vmu_read_drive_blocks_dispatch(drive) -> status

// Words of the drive header besides the ones DriveHeader names.
constexpr uint32_t kHeaderRootLocation = 8;   // block number of the root block
constexpr uint32_t kHeaderUserBlocks = 28;    // copied to +48 (block_count) when the card is mounted
constexpr uint32_t kHeaderSpareBlocks = 32;   // the blocks after the user blocks

constexpr int32_t kErrorNoDrive = -255;
constexpr int32_t kErrorDriveNotReady = -253;
constexpr int32_t kErrorRefused = -245;
constexpr int32_t kErrorWriteFailed = -192;

DriveRecord drive_record(uint32_t drive) {
    const int32_t offset = static_cast<int16_t>(multiply_s16(kDriveRecordBytes, drive));
    return DriveRecord(kDriveRecords + static_cast<uint32_t>(offset));
}

uint32_t kind_steps(const DriveRecord& record, uint32_t field) {
    const int32_t kindOffset = static_cast<int16_t>(record.kind() * kKindEntryBytes);
    return load<uint32_t>(kKindTable + field + static_cast<uint32_t>(kindOffset));
}

uint32_t write_handler() { return load<uint32_t>(load<uint32_t>(kModeBlockPointer) + kWriteHandlerOffset); }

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

// Reads or writes every block of the card (0 .. the header's table limit) through `transfer`, `buffer` advancing by
// a block each time; the progress restarts at 1 of the kind's `stepsField` steps.
int32_t transfer_whole_card(uint32_t drive, uint32_t buffer, uint32_t stepsField, uint32_t transfer,
                            uint32_t loopHead) {
    const DriveRecord record = drive_record(drive);
    GuestFrame frame(28);  // six saved registers and pr
    record.set_steps_done(1);
    record.set_steps_total(kind_steps(record, stepsField));
    for (int32_t block = 0; block < DriveHeader(record.header()).table_limit() + 1; ++block, buffer += kBlockBytes) {
        loop_back_edge(loopHead);
        const int32_t status = call_game<int32_t>(transfer, drive, static_cast<uint32_t>(block), buffer);
        if (status < 0) return status;
    }
    return 0;
}

}  // namespace

// vmu_slot_entry_setup: the highest table index in low..high (searching downwards) whose 16-bit value is `value`,
// read through the mode block's read handler; -1 when there is none.
int32_t vmu_find_table_value_downward(uint32_t drive, uint32_t value, int32_t low, int32_t high) {
    GuestFrame frame(24);  // four saved registers, pr and the value
    store<uint16_t>(frame[0], static_cast<uint16_t>(value));
    const DriveRecord record = drive_record(drive);
    for (int32_t index = high; index >= low;) {
        const uint32_t handler = load<uint32_t>(load<uint32_t>(kModeBlockPointer) + kReadHandlerOffset);
        const uint32_t found = call_game<uint32_t>(handler, record.table(), static_cast<uint32_t>(index) << 1) & 0xFFFF;
        if (found == load<uint16_t>(frame[0])) return index;
        --index;
        if (index >= low) loop_back_edge(0x0C0339CC);
    }
    return -1;
}

// vmu_slot_entry_wrap: a block whose table value is `value` (16 bits), searched downwards first in the directory's
// area [root - FAT blocks - directory blocks, root - FAT blocks - 1], then among the spare blocks after the user
// blocks. Only a positive index counts as found; otherwise -1.
int32_t vmu_find_spare_block(uint32_t drive, uint32_t value) {
    GuestFrame frame(20);  // two saved registers, pr and two locals
    store<uint16_t>(frame[4], static_cast<uint16_t>(value));
    const DriveRecord record = drive_record(drive);
    const auto wanted = [&] { return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(frame[4]))); };
    uint32_t header = record.header();
    const int32_t belowTable = load<int32_t>(header + kHeaderRootLocation) - DriveHeader(header).fat_blocks();
    int32_t found = call_game<int32_t>(kFindValueDownward, drive, wanted(),
                                       belowTable - DriveHeader(header).directory_blocks(), belowTable - 1);
    if (found > 0) return found;
    header = record.header();
    store<uint32_t>(frame[0], load<uint32_t>(header + kHeaderUserBlocks));
    const int32_t first = load<int32_t>(frame[0]);
    found = call_game<int32_t>(kFindValueDownward, drive, wanted(), first,
                               first + load<int32_t>(header + kHeaderSpareBlocks) - 1);
    return found > 0 ? found : -1;
}

// vmu_write_fat_blocks_checked: the first block of a run of free blocks (0xFFFC) as long as the allocation table
// (its FAT block count), among the spare blocks after the user blocks: the highest free block is taken as the run's
// end and the run checked downwards; a block in use moves the search below it. -1 when no run fits.
int32_t vmu_find_spare_fat_run(uint32_t drive) {
    GuestFrame frame(32);  // seven saved registers and pr
    const DriveRecord record = drive_record(drive);
    const uint32_t header = record.header();
    const int32_t low = load<int32_t>(header + kHeaderUserBlocks);
    int32_t high = load<int32_t>(header + kHeaderSpareBlocks) + low - 1;
    const int32_t length = DriveHeader(header).fat_blocks();
    for (bool first = true;; first = false) {
        if (!first) loop_back_edge(0x0C036012);
        const int32_t found = call_game<int32_t>(kFindValueDownward, drive, kFreeBlock, low, high);
        if (found < 0) return -1;
        int32_t checked = 0;
        while (checked < length) {
            const uint32_t block = static_cast<uint32_t>(found - checked);
            if ((call_game<uint32_t>(kReadTableValue, drive, block) & 0xFFFF) != kFreeBlock) {
                high = found - checked - 1;
                break;
            }
            ++checked;
            if (checked < length) loop_back_edge(0x0C03604A);
        }
        if (checked == length) return found - length + 1;
    }
}

// vmu_slot_write_blocks_by_index: writes the root block buffer to the card's root block (a tail call).
int32_t vmu_write_root_block(uint32_t drive) {
    const DriveRecord record = drive_record(drive);
    return tail_call_game<int32_t>(kWriteBlocks, drive, load<uint32_t>(record.header() + kHeaderRootLocation),
                                   record.root_block());
}

// vmu_read_dir_blocks_full: rewrites the card's whole directory from the drive's directory buffer. The old
// directory chain (from the header's directory location) is freed first, up to its end marker. Then every
// directory block is written, each to a block of its own: a block whose write fails (other than -255, which ends
// with -255) is marked unusable and the write retried on a spare block (vmu_find_spare_block); the blocks are
// linked in the allocation table, the last marked as the end. When the chain now starts elsewhere, the root block's
// directory location is updated and the FAT and the root block are written. Returns 0 (their results are ignored).
int32_t vmu_rewrite_directory(uint32_t drive) {
    GuestFrame frame(48);  // seven saved registers, pr and four locals
    const uint32_t scratch = frame[0], firstWord = frame[4], lastIndexWord = frame[8], blockWord = frame[12];
    const DriveRecord record = drive_record(drive);
    const uint32_t header = record.header();
    store<uint16_t>(firstWord, load<uint16_t>(header + 20));  // the directory location's low halfword
    const int32_t blocks = DriveHeader(header).directory_blocks();
    const auto first_block = [&] { return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(firstWord))); };

    uint32_t block = first_block();
    for (int32_t i = 0; i < blocks;) {
        store<uint32_t>(scratch, block & 0xFFFF);
        block = call_game<uint32_t>(kReadTableValue, drive, block & 0xFFFF);
        call_game(kWriteTableValue, drive, load<uint32_t>(scratch), kFreeBlock);
        if ((block & 0xFFFF) == kTakenBlock || (block & 0xFFFF) == kFreeBlock) break;
        ++i;
        if (i < blocks) loop_back_edge(0x0C035AC6);
    }

    block = first_block();
    store<int32_t>(lastIndexWord, blocks - 1);
    for (int32_t i = 0; i < blocks; ++i) {
        loop_back_edge(0x0C035B0C);
        store<uint32_t>(scratch, static_cast<uint32_t>(i) << kBlockShift);
        for (;;) {
            const int32_t status =
                call_game<int32_t>(kWriteBlocks, drive, block & 0xFFFF, record.directory() + load<uint32_t>(scratch));
            if (status == 0) break;
            if (status == kErrorNoDrive) return status;
            call_game(kWriteTableValue, drive, block & 0xFFFF, kUnusableBlock);
            block = call_game<uint32_t>(kFindSpareBlock, drive, kFreeBlock);
            loop_back_edge(0x0C035B14);
        }
        if (i == 0) store<uint16_t>(firstWord, static_cast<uint16_t>(block));
        store<uint32_t>(blockWord, block & 0xFFFF);
        call_game(kWriteTableValue, drive, block & 0xFFFF, kTakenBlock);
        if (i != load<int32_t>(lastIndexWord)) {
            const uint32_t next = call_game<uint32_t>(kFindSpareBlock, drive, kFreeBlock);
            store<uint16_t>(scratch, static_cast<uint16_t>(next));
            call_game(kWriteTableValue, drive, load<uint32_t>(blockWord), next);
            block = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(scratch)));
        }
    }

    if (load<uint16_t>(firstWord) != DriveHeader(record.header()).directory_location()) {
        call_game(write_handler(), record.root_block(), kRootDirectoryLocation, first_block());
        call_game(kWriteFatWithRetry, drive);
        call_game(kWriteRootBlock, drive);
    }
    return 0;
}

// vmu_slot_dir_scan_main: formats the card in `drive`: the root block is cleared and written (a -192 failure gives
// -127, any other -255), the media information is read again (-255) and checked (-125); the root block is rebuilt
// with the volume `label` (32 bytes), the time stamp from `date_source`, the byte `icon` (+78) and the layout
// words of the drive header; every block of the card is then written with zeros when the
// stack argument asks for it (otherwise only the table is reset, and the progress counts a tenth of the steps),
// a block whose write fails with -192 being marked unusable; the directory is cleared and rewritten, the root,
// FAT and directory blocks are marked in use, the FAT is written, and the root block is written once with its
// first 16 bytes set to 0x55, then those bytes are cleared again. Ends by reading the system area anew and returns
// that result.
int32_t vmu_format_card(uint32_t drive, uint32_t label, uint32_t icon, uint32_t date_source) {
    constexpr uint32_t kKindFormatSteps = 8;
    constexpr uint32_t kFormatBuffers = 0x0C1B9874;  // one 512-byte block per drive
    constexpr uint8_t kFormatMark = 85;              // 0x55: the first 16 bytes of the root block when it is written
    constexpr int32_t kErrorFormatWrite = -127, kErrorBadHeader = -125;
    const uint32_t writeEveryBlock = stack_argument(0);
    GuestFrame frame(56);  // seven saved registers, pr and 24 bytes of locals
    const int32_t offset = static_cast<int16_t>(multiply_s16(kDriveRecordBytes, drive));
    store<uint32_t>(frame[8], label);
    store<uint32_t>(frame[12], icon);
    store<uint32_t>(frame[0], date_source);
    store<int32_t>(frame[4], offset);
    const DriveRecord record(kDriveRecords + static_cast<uint32_t>(offset));
    if (record.enabled() == 0) return kErrorNoDrive;
    record.set_steps_done(1);
    const uint32_t steps = kind_steps(record, kKindFormatSteps);
    record.set_steps_total(writeEveryBlock != 0 ? steps : static_cast<uint32_t>(game_div(static_cast<int32_t>(steps), 10)));
    if (call_game<int32_t>(kPortCanStart, drive) == 0) return kErrorNoDrive;
    if (record.mounted() == 0) return kErrorNoDrive;

    const uint32_t blockBuffer = kFormatBuffers + (drive << kBlockShift);
    const auto header = [record] { return record.header(); };
    const auto set_root_word = [record](uint32_t field, uint32_t value) {
        call_game(write_handler(), record.root_block(), field, value);
    };
    call_game(kMemSet, record.root_block(), 0u, kBlockBytes);
    int32_t status = call_game<int32_t>(kWriteBlocks, drive, load<uint32_t>(header() + kHeaderRootLocation),
                                        record.root_block());
    if (status < 0) return status == kErrorWriteFailed ? kErrorFormatWrite : kErrorNoDrive;
    if (call_game<int32_t>(kGetMediaInfo, drive, header()) < 0) return kErrorNoDrive;
    if (call_game<int32_t>(kCheckHeader, record.address()) < 0) return kErrorBadHeader;
    store<uint32_t>(header() + 48, load<uint32_t>(header() + kHeaderUserBlocks));

    // The root block: volume label at +16 (32 bytes), time stamp at +48, layout words at +64..+87.
    call_game(kMemSet, record.root_block(), 0u, kBlockBytes);
    call_game(kMemSet, record.root_block() + 16, 32u, 32u);
    for (uint32_t i = 0; i < 32; ++i) {
        loop_back_edge(0x0C033720);
        store<uint8_t>(record.root_block() + 16 + i, load<uint8_t>(label + i));
    }
    call_game(kReadDate, frame[16], load<uint32_t>(frame[0]));
    const uint32_t dateField = record.root_block() + 48;
    for (uint32_t i = 0; i < kDateBytes; ++i) {
        loop_back_edge(0x0C03374A);
        store<uint8_t>(dateField + i, load<uint8_t>(frame[16] + i));
    }
    store<uint32_t>(frame[0], header());
    store<uint32_t>(frame[4], DriveHeader(load<uint32_t>(frame[0])).fat_location());
    store<uint32_t>(frame[8], DriveHeader(load<uint32_t>(frame[0])).directory_location());
    set_root_word(66, load<uint32_t>(load<uint32_t>(frame[0]) + 4));
    store<uint8_t>(record.root_block() + 78, static_cast<uint8_t>(load<uint32_t>(frame[12])));
    store<uint8_t>(record.root_block() + 79, 0);
    set_root_word(64, load<uint32_t>(header()));
    set_root_word(kRootDirectoryLocation, load<uint32_t>(frame[8]));
    set_root_word(kRootFatLocation, load<uint32_t>(frame[4]));
    set_root_word(76, load<uint32_t>(header() + 24));
    set_root_word(72, load<uint32_t>(header() + 16));
    set_root_word(80, load<uint32_t>(header() + kHeaderUserBlocks));
    set_root_word(82, load<uint32_t>(header() + kHeaderSpareBlocks));
    set_root_word(84, load<uint32_t>(header() + 52));
    set_root_word(86, load<uint32_t>(header() + 56));
    set_root_word(68, load<uint32_t>(header()));

    // Every block: written with zeros (when asked) and marked free, or unusable when its write fails with -192.
    call_game(kMemSet, blockBuffer, 0u, kBlockBytes);
    for (int32_t block = 0; block < load<int32_t>(header()); ++block) {
        loop_back_edge(0x0C033816);
        status = writeEveryBlock != 0
                     ? call_game<int32_t>(kWriteBlocks, drive, static_cast<uint32_t>(block), blockBuffer)
                     : 0;
        if (status == kErrorNoDrive) return kErrorNoDrive;
        call_game(kWriteTableValue, drive, static_cast<uint32_t>(block),
                  status == kErrorWriteFailed ? kUnusableBlock : kFreeBlock);
    }

    const uint32_t directoryBlocks = load<uint32_t>(header() + 24);
    store<uint32_t>(frame[0], directoryBlocks);
    call_game(kMemSet, record.directory(), 0u, directoryBlocks << kBlockShift);
    call_game(kRewriteDirectory, drive);
    // The root block and the FAT blocks are in use (the original does this twice).
    for (const uint32_t loopHead : {0x0C0338A0u, 0x0C0338C8u}) {
        call_game(kWriteTableValue, drive, load<uint32_t>(header() + kHeaderRootLocation), kTakenBlock);
        for (int32_t i = 0; i < DriveHeader(header()).fat_blocks(); ++i) {
            loop_back_edge(loopHead);
            call_game(kWriteTableValue, drive, DriveHeader(header()).fat_location() + static_cast<uint32_t>(i),
                      kTakenBlock);
        }
    }
    call_game(kWriteFatWithRetry, drive);
    call_game(kMemSet, record.root_block(), static_cast<uint32_t>(kFormatMark), 16u);
    call_game(kWriteRootBlock, drive);
    call_game(kMemSet, record.root_block(), 0u, 16u);
    record.set_state_byte(11, 0);
    record.set_state_byte(12, 0);
    record.set_state_byte(10, 0);
    return call_game<int32_t>(kReadSystemArea, drive);
}

// vmu_slot_next_entry_loop: moves the file blocks of the card in `drive` together, one block at a time through
// `buffer`, while 0C03571A names a block to move and 0C03576A a place for it after that block: the block is read
// and written there, the link to it (from the previous block of its chain, or from its directory entry's first
// block field through the mode block's write handler) is redirected, the new block takes over its table value and
// the old one is freed. Refused (-245) when the card has no leading-run limit, holds a game file, or 0C03582E
// reports an error. Afterwards every directory block is marked dirty and the directory and the FAT are written.
// Returns 0, -255/-253 when the drive is not usable, or the first error.
int32_t vmu_defragment(uint32_t drive, uint32_t buffer) {
    constexpr uint32_t kGameFileName = 0x0C035458;   // vmu_slot_next_entry_checked(drive, name_out) -> 0 when found
    constexpr uint32_t kCheckTable = 0x0C03582E;     // vmu_call_mode_handler_mask(drive) -> < 0 on error
    constexpr uint32_t kBlockToMove = 0x0C03571A;    // vmu_clear_slot_flags_mask65535(drive) -> block or < 0
    constexpr uint32_t kPlaceAfter = 0x0C03576A;     // vmu_clear_slot_flags_mask65532(drive, from) -> block or < 0
    constexpr uint32_t kEntryLinkTo = 0x0C0357BE;    // vmu_clear_slot_flags(drive, block) -> entry pointing at it
    constexpr uint32_t kEntryFirstBlockField = 2;
    constexpr uint32_t kDirectoryDirtyBytes = 256;
    GuestFrame frame(48);  // seven saved registers, pr and 20 bytes of locals
    const int32_t offset = static_cast<int16_t>(multiply_s16(kDriveRecordBytes, drive));
    store<int32_t>(frame[0], offset);
    const DriveRecord record(kDriveRecords + static_cast<uint32_t>(offset));
    if (!drive_usable(drive, record)) return kErrorNoDrive;
    if (call_game<int32_t>(kCheckDriveReady, drive) < 0) return kErrorDriveNotReady;
    if (DriveHeader(record.header()).leading_limit() == 0) return kErrorRefused;
    if (call_game<int32_t>(kGameFileName, drive, frame[4]) == 0) return kErrorRefused;
    if (call_game<int32_t>(kCheckTable, drive) < 0) return kErrorRefused;

    for (;;) {
        const int32_t from = call_game<int32_t>(kBlockToMove, drive);
        if (from < 0) break;
        const int32_t to = call_game<int32_t>(kPlaceAfter, drive, from + 1);
        if (to < 0) break;
        int32_t status = call_game<int32_t>(kReadBlocks, drive, from, buffer);
        if (status < 0) return status;
        status = call_game<int32_t>(kWriteBlocks, drive, to, buffer);
        if (status < 0) return status;
        const int32_t previous = call_game<int32_t>(kFindLastValue, drive, from);
        if (previous > 0) {
            call_game(kWriteTableValue, drive, previous, to);
        } else {
            const uint32_t entry = call_game<uint32_t>(kEntryLinkTo, drive, from);
            call_game(write_handler(), entry, kEntryFirstBlockField, to);
        }
        call_game(kWriteTableValue, drive, to, call_game<uint32_t>(kReadTableValue, drive, from));
        call_game(kWriteTableValue, drive, from, kFreeBlock);
        loop_back_edge(0x0C035944);
    }
    for (uint32_t i = 0; i < kDirectoryDirtyBytes; ++i) {
        loop_back_edge(0x0C0359F0);
        store<uint8_t>(record.directory_dirty(i), 1);
    }
    int32_t status = call_game<int32_t>(kWriteDirBlocks, drive);
    if (status >= 0) status = call_game<int32_t>(kWriteFatWithRetry, drive);
    return status;
}

// vmu_entry_read_blocks_checked: reads the whole card (every block up to the header's table limit) into `buffer`.
// Returns 0 or the first read error.
int32_t vmu_read_whole_card(uint32_t drive, uint32_t buffer) {
    return transfer_whole_card(drive, buffer, 56, kReadBlocks, 0x0C036698);
}

// vmu_entry_write_blocks_checked: writes the whole card from `buffer`, block by block. Returns 0 or the first write
// error.
int32_t vmu_write_whole_card(uint32_t drive, uint32_t buffer) {
    return transfer_whole_card(drive, buffer, 60, kWriteBlocks, 0x0C036708);
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C0339A8, vmu_slot_entry_setup, game::save::vmu_find_table_value_downward)
VS2_GAME_FUNCTION(0x0C03391E, vmu_slot_entry_wrap, game::save::vmu_find_spare_block)
VS2_GAME_FUNCTION(0x0C035FE6, vmu_write_fat_blocks_checked, game::save::vmu_find_spare_fat_run)
VS2_GAME_FUNCTION(0x0C035EE2, vmu_slot_write_blocks_by_index, game::save::vmu_write_root_block)
VS2_GAME_FUNCTION(0x0C035A8E, vmu_read_dir_blocks_full, game::save::vmu_rewrite_directory)
VS2_GAME_FUNCTION(0x0C0335EE, vmu_slot_dir_scan_main, game::save::vmu_format_card)
VS2_GAME_FUNCTION(0x0C03589E, vmu_slot_next_entry_loop, game::save::vmu_defragment)
VS2_GAME_FUNCTION(0x0C03663C, vmu_entry_read_blocks_checked, game::save::vmu_read_whole_card)
VS2_GAME_FUNCTION(0x0C0366CA, vmu_entry_write_blocks_checked, game::save::vmu_write_whole_card)
