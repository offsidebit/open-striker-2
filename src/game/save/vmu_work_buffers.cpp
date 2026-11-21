// Setting up the memory-card drive records: each enabled port gets a slice of the caller's
// work buffer holding a cached copy of the card's system block, allocation table and directory.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kModeIndex = 4;                  // mode block word: layout index chosen here (0..3)

// The four supported card layouts, selected by the number of system blocks cached per drive.
constexpr int kLayoutCount = 4;
constexpr int32_t kLayoutBlocks[kLayoutCount] = {15, 33, 65, 122};
constexpr uint32_t kTableBlocksByLayout = 0x0C18A984;      // words: allocation-table blocks (1, 2, 4, 8)
constexpr uint32_t kDirectoryBlocksByLayout = 0x0C18A994;  // words: directory blocks (13, 30, 60, 113)
constexpr int32_t kUnsupportedLayout = -256;

// Layout of a drive's slice of the work buffer: a 32-byte prefix, then 512-byte blocks.
constexpr uint32_t kPrefixBytes = 32;
constexpr uint32_t kTableOffset = kPrefixBytes + 512;  // after the system block
constexpr uint32_t kFillBytes = 32;
constexpr uint16_t kWord14Value = 1;
constexpr uint16_t kWord20Value = 32;
// Each area starts with 32 bytes of a recognisable fill character.
constexpr uint8_t kFillBuffer = 'G', kFillSystem = 'S', kFillTable = 'F', kFillDirectory = 'D';

constexpr uint32_t kMemSet = 0x0C03CE68;  // mem_set_bytes(destination, value, count)

}  // namespace

// Initialises the drive records of the ports in `port_mask` for the card layout `layout_blocks`
// (15, 33, 65 or 122 cached blocks), carving their caches out of `buffer` one after another.
// Returns 0, or -256 for an unknown layout.
int32_t vmu_init_work_buffers(int32_t layout_blocks, uint32_t port_mask, uint32_t buffer) {
    const uint32_t mode_block = load<uint32_t>(kModeBlockPointer);
    int layout = 0;
    while (layout < kLayoutCount && kLayoutBlocks[layout] != layout_blocks) ++layout;
    if (layout == kLayoutCount) return kUnsupportedLayout;
    store<uint32_t>(mode_block + kModeIndex, static_cast<uint32_t>(layout));
    const uint32_t table_blocks = load<uint32_t>(kTableBlocksByLayout + 4 * layout);
    const uint32_t directory_blocks = load<uint32_t>(kDirectoryBlocksByLayout + 4 * layout);

    GuestFrame frame(52);  // seven saved registers, pr and five locals
    const uint32_t slice_bytes = (static_cast<uint32_t>(layout_blocks) << kBlockShift) + kPrefixBytes;
    const uint32_t directory_offset = ((table_blocks + 1) << kBlockShift) + kPrefixBytes;
    uint32_t slice = buffer;
    uint32_t bit = 1;
    uint32_t record_address = kDriveRecords;
    for (int32_t port = 0; port < kDriveCount; ++port, bit <<= 1, record_address += kDriveRecordBytes) {
        if ((port_mask & bit) == 0) continue;
        const DriveRecord drive(record_address);
        const int32_t header_offset = static_cast<int16_t>(multiply_s16(kDriveHeaderBytes, port));
        drive.set_enabled(1);
        drive.set_port(port);
        drive.set_header(kDriveHeaders + header_offset);
        drive.set_state_byte(10, 0);
        drive.set_state_byte(11, 0);
        drive.set_state_byte(12, 0);
        drive.set_buffer(slice);
        drive.set_root_block(slice + kPrefixBytes);
        drive.set_table(slice + kTableOffset);
        drive.set_directory(slice + directory_offset);
        drive.set_mounted(0);
        drive.set_state_byte(9, 0);
        drive.set_word_14(kWord14Value);
        drive.set_table_blocks(table_blocks);
        drive.set_directory_blocks(directory_blocks);
        drive.set_word_20(kWord20Value);
        call_game(kMemSet, drive.scratch_a(), 0, 16);
        call_game(kMemSet, drive.scratch_b(), 0, 256);
        call_game(kMemSet, drive.buffer(), kFillBuffer, kFillBytes);
        call_game(kMemSet, drive.root_block(), kFillSystem, kFillBytes);
        call_game(kMemSet, drive.table(), kFillTable, kFillBytes);
        call_game(kMemSet, drive.directory(), kFillDirectory, kFillBytes);
        slice += slice_bytes;
    }
    return 0;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C032EF8, vmu_init_work_buffers, game::save::vmu_init_work_buffers)
