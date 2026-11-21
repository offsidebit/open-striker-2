// Scan of the block table of an opened storage slot: reads the table and then every valid block, copying the
// blocks that pass their CRC to their place in the work buffer.
#include <cstdint>

#include "abi.h"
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

constexpr uint32_t kFlashRead = 0x0C03F364;       // (offset, destination, bytes) -> -1 on failure
constexpr uint32_t kCountEntries = 0x0C03F468;    // (table bytes, entries) -> number of used entries
constexpr uint32_t kCrcBlock = 0x0C043B08;        // (length, data) -> CRC-16
constexpr uint32_t kCopyWords = 0x0C03F420;       // (source, destination, bytes)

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

    if (static_cast<int32_t>(call_game<uint32_t>(kFlashRead, device, buffer, kBlockBytes)) == kErrorBios) {
        return kErrorBios;
    }
    uint32_t table_offset = (static_cast<uint32_t>(slot.table_block()) + 1) << kBlockShift;
    const uint32_t table_bytes = slot.table_blocks() << kBlockShift;
    const uint32_t table = table_offset + buffer;
    store<uint32_t>(frame[0], table);
    if (static_cast<int32_t>(call_game<uint32_t>(kFlashRead, device + table_offset, table, table_bytes)) ==
        kErrorBios) {
        return kErrorBios;
    }
    int32_t count =
        static_cast<int32_t>(call_game<uint32_t>(kCountEntries, load<uint32_t>(frame[0]), slot.table_blocks()));
    store<int32_t>(slot.scan_result_address(), count);

    uint32_t block_device = device + kBlockBytes;
    if (load<int16_t>(slot_address + 2) != 0) return kErrorBusy;
    if (count <= 0) return 0;
    const uint32_t block_buffer = slot.block_buffer();
    while (true) {
        if (static_cast<int32_t>(call_game<uint32_t>(kFlashRead, block_device, block_buffer, kBlockBytes)) ==
            kErrorBios) {
            return kErrorBios;
        }
        if (load<uint16_t>(block_buffer + kBlockIdOffset) == kUnusedBlock) return 0;
        const uint32_t crc = call_game<uint32_t>(kCrcBlock, kCrcLength, block_buffer);
        if (static_cast<uint16_t>(crc) == load<uint16_t>(block_buffer + kBlockCrcOffset) &&
            static_cast<int32_t>(load<uint16_t>(block_buffer + kBlockIdOffset)) < slot.table_block()) {
            const uint32_t block_id = load<uint16_t>(block_buffer + kBlockIdOffset);
            const uint32_t destination = ((block_id + 1u) << kBlockShift) + buffer;
            call_game<void>(kCopyWords, block_buffer, destination, kBlockBytes);
        }
        --count;
        block_device += kBlockBytes;
        if (count <= 0) return 0;
    }
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C03F544, io_block_scan_table, game::engine::scan_block_table)
