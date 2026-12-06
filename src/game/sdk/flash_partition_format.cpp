// The flash-memory manager's partition reformat (see flash_manager.cpp for the manager's record and the partition
// layout), run by sys_cfg_sync_flash_block5 when the partition's header is bad: erases the partition, writes a new
// header block ("KATANA_FLASH____", the partition number and the format), empties the work buffer and reads the
// block table again. Every field is read again through the manager pointer where the library reads it.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kManagerPointer = 0x0C18AB58;
constexpr uint32_t kErase = 0x0C03F38C;        // engine_vector_b8_mode3(offset): flash BIOS call 3 (erase)
constexpr uint32_t kCopyBytes = 0x0C03F440;    // util_copy_bytes_thunk(source, destination, count)
constexpr uint32_t kFlashWrite = 0x0C03F378;   // bios_flash_write(offset, source, bytes) -> bytes written
constexpr uint32_t kFillErased = 0x0C03F454;   // util_fill_ff_bytes(destination, count)
constexpr uint32_t kScanTable = 0x0C03F544;    // io_block_scan_table(manager) -> 0 or an error
constexpr uint32_t kSignature = 0x0C12A8F4;    // "KATANA_FLASH____"

// The manager record's fields used here.
constexpr uint32_t kPartition = 0;       // s8: the partition number
constexpr uint32_t kFormat = 2;          // s16: the partition's format
constexpr uint32_t kFlashOffset = 4;     // u32: the partition's offset in the flash ROM
constexpr uint32_t kImageBytes = 8;      // u32: the size of the work buffer
constexpr uint32_t kWorkBuffer = 12;     // u32: the partition's image in memory
constexpr uint32_t kRecord = 52;         // 64 bytes: the block being written
// The header block.
constexpr uint32_t kSignatureBytes = 16, kHeaderPartition = 16, kHeaderFormat = 17, kHeaderBytes = 18;

uint32_t manager() { return load<uint32_t>(kManagerPointer); }

}  // namespace

// Reformats the partition with format `format` (0 or 1). Returns 0 or the block-table scan's error; -11 without a
// manager, -6 for another format, -3 when the erase fails, -2 when the header write fails. The BIOS erase call is
// made with the second and third argument registers as they came in (`passedB`, `passedC`).
int32_t flash_manager_format(uint32_t format, uint32_t passedB, uint32_t passedC) {
    constexpr int32_t kErrorNoManager = -11, kErrorFormat = -6, kErrorErase = -3, kErrorWrite = -2;
    GuestFrame frame(16);   // r14, r13, r12 and pr
    if (manager() == 0) return kErrorNoManager;
    if (format != 0 && format != 1) return kErrorFormat;
    if (call_game<uint32_t>(kErase, load<uint32_t>(manager() + kFlashOffset), passedB, passedC) != 0) return kErrorErase;
    const uint32_t record = manager() + kRecord;
    call_game(kCopyBytes, kSignature, record, kSignatureBytes);
    store<uint16_t>(manager() + kFormat, static_cast<uint16_t>(format));
    store<uint8_t>(record + kHeaderFormat, static_cast<uint8_t>(format));
    store<uint8_t>(record + kHeaderPartition, load<uint8_t>(manager() + kPartition));
    if (call_game<uint32_t>(kFlashWrite, load<uint32_t>(manager() + kFlashOffset), record, kHeaderBytes) !=
        kHeaderBytes)
        return kErrorWrite;
    call_game(kFillErased, load<uint32_t>(manager() + kWorkBuffer), load<uint32_t>(manager() + kImageBytes));
    return call_game<int32_t>(kScanTable, manager());
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C03F968, sys_cfg_flash_block_sync, game::sdk::flash_manager_format)
