// Scan of the block table of an opened storage slot: reads the table and then every valid block, copying the
// blocks that pass their CRC to their place in the work buffer.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

// Slot state record.
class SlotState : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t block_flags_address() const { return at(2); }   // halfword: nonzero means the slot cannot be scanned
    uint32_t device_base() const { return load<uint32_t>(at(4)); }
    uint32_t work_buffer() const { return load<uint32_t>(at(12)); }
    uint32_t scan_result_address() const { return at(16); }
    int32_t table_block() const { return load<int32_t>(at(20)); }   // block holding the block table
    uint32_t table_blocks() const { return load<uint32_t>(at(24)); }// blocks in the table
    uint32_t block_buffer() const { return at(52); }                // 64-byte buffer for one block
};

constexpr uint32_t kBlockBytes = 64;
constexpr uint32_t kBlockShift = 6;
constexpr uint32_t kBlockIdOffset = 0;        // halfword of a block: its own number, 0xFFFF when unused
constexpr uint32_t kBlockCrcOffset = 62;      // halfword at the end of a block
constexpr uint32_t kUnusedBlock = 0xFFFF;
constexpr int32_t kErrorBios = -1;
constexpr int32_t kErrorBusy = -6;

constexpr uint32_t kCrcLength = 62;

}  // namespace

// Reads the block table and then each block listed in it into the slot's block buffer; a block whose CRC
// matches and whose number is below the table block is copied into the work buffer at its own position.
// Returns 0, -1 when a read fails, or -6 when the slot's flag halfword is set.
int32_t scan_block_table(uint32_t slot_address) {
    GuestFrame frame(36);  // seven saved registers, the return address and one local
    const SlotState slot(slot_address);
    const uint32_t buffer = slot.work_buffer();
    const uint32_t device = slot.device_base();

    if (static_cast<int32_t>(call::bios_call_index1(device, buffer, kBlockBytes)) == kErrorBios) {
        return kErrorBios;
    }
    uint32_t table_offset = (static_cast<uint32_t>(slot.table_block()) + 1) << kBlockShift;
    const uint32_t table_bytes = slot.table_blocks() << kBlockShift;
    const uint32_t table = table_offset + buffer;
    store<uint32_t>(frame[0], table);
    if (static_cast<int32_t>(call::bios_call_index1(device + table_offset, table, table_bytes)) ==
        kErrorBios) {
        return kErrorBios;
    }
    int32_t count =
        static_cast<int32_t>(static_cast<uint32_t>(call::util_count_leading_zero_bits(load<uint32_t>(frame[0]), slot.table_blocks())));
    store<int32_t>(slot.scan_result_address(), count);

    uint32_t block_device = device + kBlockBytes;
    if (load<int16_t>(slot_address + 2) != 0) return kErrorBusy;
    if (count <= 0) return 0;
    const uint32_t block_buffer = slot.block_buffer();
    while (true) {
        if (static_cast<int32_t>(call::bios_call_index1(block_device, block_buffer, kBlockBytes)) ==
            kErrorBios) {
            return kErrorBios;
        }
        if (load<uint16_t>(block_buffer + kBlockIdOffset) == kUnusedBlock) return 0;
        const uint32_t crc = call::util_crc16_table(kCrcLength, block_buffer);
        if (static_cast<uint16_t>(crc) == load<uint16_t>(block_buffer + kBlockCrcOffset) &&
            static_cast<int32_t>(load<uint16_t>(block_buffer + kBlockIdOffset)) < slot.table_block()) {
            const uint32_t block_id = load<uint16_t>(block_buffer + kBlockIdOffset);
            const uint32_t destination = ((block_id + 1u) << kBlockShift) + buffer;
            call::util_copy_words_n(block_buffer, destination, kBlockBytes);
        }
        --count;
        block_device += kBlockBytes;
        if (count <= 0) return 0;
    }
}

// Opens flash partition `partition` (1..4) for the flash manager, with `buffer` as its work buffer: the manager state
// (0C1C01F0, published through 0C18AB58) gets the partition, its offset and size from the BIOS, the number of
// 64-byte blocks holding the block bitmap (+24: size / 32768 rounded up) and the last data block (+20), and its
// request words cleared. The partition's first block must carry the "KATANA_FLASH" header (12 bytes) with the
// partition number at byte 16 and a format of 0 or 1 at byte 17 (kept at +2). Then the work buffer is filled with
// 0xFF and the block table scanned. Returns 0 or the scan's error; -7 for a bad partition number, -1 when the
// header cannot be read, -8 for a bad header.
int32_t flash_manager_open(int32_t partition, uint32_t buffer) {
    constexpr uint32_t kStatePointer = 0x0C18AB58, kState = 0x0C1C01F0;
    constexpr uint32_t kFlashInfo = 0x0C03F350;       // bios_call_index0(partition, &{offset, size})
    constexpr uint32_t kHeaderSignature = 0x0C12A8F4; // "KATANA_FLASH____"
    constexpr uint32_t kSignatureBytes = 12;
    constexpr uint32_t kPartition = 0, kFormat = 2, kOffset = 4, kSize = 8, kBuffer = 12, kLastBlock = 20;
    constexpr uint32_t kBitmapBlocks = 24, kRequest = 28, kResult = 32, kCode = 44, kHeaderBlock = 52;
    constexpr uint32_t kHeaderPartition = 16, kHeaderFormat = 17;
    constexpr uint32_t kBitmapBytesMinusOne = 32767;   // one 64-byte bitmap block covers 32768 bytes
    constexpr int32_t kBitmapShift = 15;
    constexpr int32_t kBadPartition = -7, kReadFailed = -1, kBadHeader = -8;
    constexpr int32_t kFirstPartition = 1, kPartitionLimit = 5;
    GuestFrame frame(24);   // r13, r14, pr, the buffer and the BIOS's {offset, size}
    if (partition < kFirstPartition || partition >= kPartitionLimit) return kBadPartition;
    const auto state = [] { return load<uint32_t>(kStatePointer); };   // re-read for every access, as the original
    store<uint32_t>(kStatePointer, kState);
    const uint32_t info = frame[4];
    call_game(kFlashInfo, partition, info);
    store<int16_t>(state() + kPartition, static_cast<int16_t>(partition));
    store<uint32_t>(state() + kOffset, load<uint32_t>(info));
    store<uint32_t>(state() + kSize, load<uint32_t>(info + 4));
    const uint32_t size = load<uint32_t>(state() + kSize);
    store<int32_t>(state() + kBitmapBlocks, static_cast<int32_t>(size + kBitmapBytesMinusOne) >> kBitmapShift);
    const int32_t blocks = load<int32_t>(state() + kSize) >> kBlockShift;
    store<int32_t>(state() + kLastBlock, blocks - load<int32_t>(state() + kBitmapBlocks) - 1);
    store<uint32_t>(state() + kBuffer, buffer);
    store<uint32_t>(state() + kRequest, 0);
    store<uint32_t>(state() + kResult, 0);
    store<uint32_t>(state() + kCode, 0);
    const uint32_t headerBlock = state() + kHeaderBlock;
    if (static_cast<int32_t>(call::bios_call_index1(load<uint32_t>(state() + kOffset), headerBlock,
                                                 kBlockBytes)) == kReadFailed) {
        return kReadFailed;
    }
    const uint32_t header = state() + kHeaderBlock;
    if (static_cast<uint32_t>(call::util_compare_bytes_thunk(header, kHeaderSignature,
                                                             kSignatureBytes)) == 0) return kBadHeader;
    if (load<int8_t>(header + kHeaderPartition) != load<int16_t>(state() + kPartition)) return kBadHeader;
    store<int16_t>(state() + kFormat, load<int8_t>(header + kHeaderFormat));
    const int16_t format = load<int16_t>(state() + kFormat);
    if (format != 0 && format != 1) return kBadHeader;
    call::util_fill_ff_bytes(load<uint32_t>(state() + kBuffer), load<uint32_t>(state() + kSize));
    return call::io_block_scan_table(state());
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C03F544, io_block_scan_table, game::engine::scan_block_table)
VS2_GAME_FUNCTION(0x0C03F864, flash_manager_open, game::engine::flash_manager_open)
