// Deleting a file from a memory card: free its blocks in the allocation table and clear its
// directory entry.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/functions.h"
#include "save/functions.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kReadTableValue = 0x0C03627C;   // vmu_call_mode_handler(drive, block) -> next block

// Fields of the parsed directory entry vmu_find_entry_by_name fills in.
constexpr uint32_t kParsedFirstBlock = 12;  // word
constexpr uint32_t kParsedSize = 40;        // word: size in blocks

constexpr int32_t kErrorFileNotFound = -251;

}  // namespace

// Checks the block chain of file `name` on `drive` before it is trusted: the first block must lie on the card, and
// following the allocation table from it, every link but the last must be a block on the card other than the
// block itself and the end/free/bad markers (0xFFFA, 0xFFFC, 0xFFFF), and the last link must be the end marker
// 0xFFFA. Returns 0, -251 when there is no such file, or -191 for a broken chain.
int32_t vmu_check_chain_links(uint32_t drive, uint32_t name) {
    constexpr uint32_t kFrameBytes = 64;   // four saved registers, pr and the parsed entry
    constexpr uint16_t kEndOfChain = 0xFFFA, kBadBlock = 0xFFFC, kFreeLink = 0xFFFF;
    constexpr int32_t kErrorBrokenChain = -191;
    const int32_t driveOffset = static_cast<int16_t>(multiply_s16(kDriveRecordBytes, drive));
    const DriveRecord record(kDriveRecords + static_cast<uint32_t>(driveOffset));
    GuestFrame frame(kFrameBytes);
    const uint32_t parsed = frame[0];
    const int32_t index = call::vmu_find_entry_by_name(drive, name, parsed);
    if (index < 0) return kErrorFileNotFound;
    call::vmu_slot_addr(drive, index);
    const auto card_blocks = [record] { return static_cast<int32_t>(DriveHeader(record.header()).block_count()); };

    uint32_t block = load<uint32_t>(parsed + kParsedFirstBlock);
    if (static_cast<int32_t>(block) >= card_blocks()) return kErrorBrokenChain;
    for (int32_t link = 0; link < load<int32_t>(parsed + kParsedSize); ++link) {
        const uint32_t next = call_game<uint32_t>(kReadTableValue, drive, block) & 0xFFFF;
        if (link == load<int32_t>(parsed + kParsedSize) - 1) {
            if (next != kEndOfChain) return kErrorBrokenChain;
        } else if (next == block || next == kEndOfChain || next == kBadBlock || next == kFreeLink ||
                   static_cast<int32_t>(next) >= card_blocks()) {
            return kErrorBrokenChain;
        }
        block = next;
    }
    return 0;
}

// Deletes the file `name` from `drive`. The blocks are only freed when the file's block chain
// is intact; the directory entry is cleared either way. Returns 0, or -251 when there is no such file.
int32_t vmu_delete_file(uint32_t drive, uint32_t name) {
    GuestFrame frame(80);  // six saved registers, pr and 13 locals
    const uint32_t parsed = frame[8];
    const int32_t index = call::vmu_find_entry_by_name(drive, name, parsed);
    if (index < 0) return kErrorFileNotFound;
    const uint32_t entry = call::vmu_slot_addr(drive, index);

    if (call::vmu_check_chain_links(drive, name) == 0) {
        uint32_t block = load<uint32_t>(parsed + kParsedFirstBlock);
        for (int32_t i = 0; i < load<int32_t>(parsed + kParsedSize); ++i) {
            const uint32_t next = call_game<uint32_t>(kReadTableValue, drive, block) & 0xFFFF;
            call::vmu_write_table_value(drive, block, kFreeBlock);
            block = next;
        }
    }
    call::mem_set_bytes(entry, 0, kEntryStride);
    call::vmu_slot_mark_dirty(drive, index);
    return 0;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C034CA6, vmu_delete_file, game::save::vmu_delete_file)
VS2_GAME_FUNCTION(0x0C0363A6, vmu_check_chain_links, game::save::vmu_check_chain_links)
