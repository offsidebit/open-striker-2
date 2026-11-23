// The flash-memory manager of the Katana SDK (libshinobi fmMng*): queueing a block read, stepping the request, and
// appending a written block to the partition.
//
// The manager's state is a record reached through the pointer at 0C18AB58 (null before initialisation). A request
// is a code in +28 (0 none, 1 read, 2 write - the write is carried out step by step by 0C03F804); while it runs the
// status in +32 is 2, and it ends with 1 (done) or 3 (failed) and the step routine's result in +44. Every access goes
// through the pointer again, as the library does.
//
// A partition is a log of 64-byte records: its first block is the header, the records follow in the order they were
// written (a 16-bit block number, 60 bytes of data, the CRC-16 of the 62 bytes before it), and after the last record
// slot comes a bitmap with one bit per record slot, cleared once the slot is used - flash bits can be cleared but not
// set without erasing the partition. The work buffer mirrors the partition with every block at its own place (block
// n at (n + 1) * 64) and the bitmap after the last one.
#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kManagerPointer = 0x0C18AB58;

class FlashManager : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int16_t format() const { return load<int16_t>(at(2)); }                // from the header; only 0 is written to
    uint32_t flash_offset() const { return load<uint32_t>(at(4)); }       // the partition's offset in the flash ROM
    uint32_t work_buffer() const { return load<uint32_t>(at(12)); }       // the partition's image in memory
    int32_t records_used() const { return load<int32_t>(at(16)); }        // records written so far
    void set_records_used(int32_t v) const { store<int32_t>(at(16), v); }
    int32_t block_count() const { return load<int32_t>(at(20)); }         // record slots (block numbers 0..count-1)
    uint32_t bitmap_blocks() const { return load<uint32_t>(at(24)); }     // 64-byte blocks of the slot bitmap
    uint32_t request() const { return load<uint32_t>(at(28)); }
    void set_request(uint32_t v) const { store<uint32_t>(at(28), v); }
    uint32_t status() const { return load<uint32_t>(at(32)); }
    void set_status(uint32_t v) const { store<uint32_t>(at(32), v); }
    uint32_t block() const { return load<uint32_t>(at(40)); }             // block number of the request
    void set_block(int32_t v) const { store<int32_t>(at(40), v); }
    void set_result(uint32_t v) const { store<uint32_t>(at(44), v); }
    uint32_t buffer() const { return load<uint32_t>(at(48)); }            // the caller's 60 data bytes
    void set_buffer(uint32_t v) const { store<uint32_t>(at(48), v); }
    uint32_t record() const { return at(52); }                            // 64 bytes: the record being written
};

FlashManager manager() { return FlashManager(load<uint32_t>(kManagerPointer)); }

constexpr uint32_t kRequestNone = 0, kRequestRead = 1, kRequestWrite = 2;
constexpr uint32_t kStatusIdle = 0, kStatusDone = 1, kStatusBusy = 2, kStatusFailed = 3;

constexpr uint32_t kBlockShift = 6;               // 64-byte blocks
constexpr uint32_t kBlockBytes = 1u << kBlockShift;
constexpr uint32_t kRecordNumber = 0, kRecordData = 2, kRecordCrc = 62;   // offsets in a record
constexpr uint32_t kRecordDataBytes = 60;
constexpr int kBitsPerByte = 8;

// Offset of block `n` in the partition and in its image in the work buffer (block 0 is the header).
uint32_t block_offset(uint32_t n) { return (n + 1) << kBlockShift; }

}  // namespace

// fmMngRead: queues the read of flash block `block` into `buffer`; flash_manager_status_step carries it out.
// Returns 0, -11 before initialisation, -9 while another request is pending, -5 for a block out of range.
int32_t fm_mng_read(int32_t block, uint32_t buffer) {
    constexpr int32_t kErrorNotInitialised = -11, kErrorBusy = -9, kErrorBadBlock = -5;
    const FlashManager state = manager();
    if (!state) return kErrorNotInitialised;
    if (state.request() != kRequestNone) return kErrorBusy;
    if (block < 0 || block >= state.block_count()) return kErrorBadBlock;
    state.set_request(kRequestRead);
    manager().set_status(kStatusBusy);
    manager().set_block(block);
    manager().set_buffer(buffer);
    return 0;
}

// One step of the pending request. A read is finished at once by checking the CRC of the block read
// (io_block_check_crc16); a write runs its next step (0C03F804), which returns 1 while it is not finished. A
// finished request is cleared, its status set to done (result 0) or failed, and the result kept in +44; an unknown
// request code is cleared with status 0. Returns the status (0 before initialisation).
uint32_t flash_manager_status_step() {
    constexpr uint32_t kCheckReadBlock = 0x0C03F7AC;   // io_block_check_crc16(manager) -> 0 when the CRC matches
    constexpr uint32_t kStepWrite = 0x0C03F804;        // (manager) -> 1 while running, else 0 / error code
    constexpr uint32_t kStillRunning = 1;
    constexpr uint32_t kFrameBytes = 12;               // r13, r14 and pr
    GuestFrame frame(kFrameBytes);
    const FlashManager state = manager();
    if (!state) return kStatusIdle;
    const uint32_t request = state.request();
    if (request != kRequestNone) {
        uint32_t result = 0;
        bool report = true;   // the request ended: record its outcome
        if (request == kRequestRead) {
            result = call_game<uint32_t>(kCheckReadBlock, state.address());
            manager().set_request(kRequestNone);
        } else if (request == kRequestWrite) {
            result = call_game<uint32_t>(kStepWrite, state.address());
            report = result != kStillRunning;
            if (report) manager().set_request(kRequestNone);
        } else {
            state.set_request(kRequestNone);
            manager().set_status(kStatusIdle);
            report = false;
        }
        if (report) {
            manager().set_status(result == 0 ? kStatusDone : kStatusFailed);
            manager().set_result(result);
        }
    }
    return manager().status();
}

// Fills the slot bitmap of `blocks` 64-byte blocks at `bitmap` for `used` written records: one bit per slot, most
// significant bit first, 0 for the first `used` slots and 1 for the rest. Returns 0.
int32_t flash_bitmap_build(int32_t used, uint32_t bitmap, uint32_t blocks) {
    constexpr uint8_t kAllFree = 0xFF, kAllUsed = 0x00;
    for (int32_t bytes = static_cast<int32_t>(blocks << kBlockShift); bytes > 0; --bytes) {
        if (used >= kBitsPerByte) {
            store<uint8_t>(bitmap++, kAllUsed);
            used -= kBitsPerByte;
        } else if (used > 0) {
            store<uint8_t>(bitmap++, static_cast<uint8_t>(kAllFree >> used));   // the byte with the last used slot
            used = 0;
        } else {
            store<uint8_t>(bitmap++, kAllFree);
        }
    }
    return 0;
}

// The write request's first step: builds the record of block +40 from the caller's 60 bytes (+48) at +52, copies it
// to the block's place in the work buffer, and appends it to the partition - first the bitmap with the new record's
// slot marked used, then the record itself in that slot. Returns 0; -6 for a partition of another format, -10 when
// every record slot is used (the write step 0C03F804 then erases the partition and writes it again), -2 when a
// flash write fails. Every field is read again where the library reads it.
int32_t flash_manager_append_block(uint32_t managerAddress) {
    constexpr uint32_t kCopyBytes = 0x0C03F440;     // util_copy_bytes_thunk(source, destination, count)
    constexpr uint32_t kCrc16 = 0x0C043B08;         // util_crc16_table(length, data) -> CRC-16
    constexpr uint32_t kCopyWords = 0x0C03F420;     // util_copy_words_n(source, destination, bytes)
    constexpr uint32_t kBitmapBuild = 0x0C03F4A0;   // flash_bitmap_build(used, bitmap, blocks)
    constexpr uint32_t kFlashWrite = 0x0C03F378;    // bios_flash_write(offset, source, bytes) -> bytes written
    constexpr int32_t kErrorFormat = -6, kErrorFull = -10, kErrorWrite = -2;
    constexpr uint32_t kCrcBytes = kRecordCrc;      // the CRC covers the number and the data
    constexpr uint32_t kOffsetSlot = 0;             // frame word: the block offset just computed
    GuestFrame frame(20);                           // r14, r13, r12, pr and one local word
    const FlashManager manager(managerAddress);
    if (manager.format() != 0) return kErrorFormat;

    const uint32_t record = manager.record();
    store<uint16_t>(record + kRecordNumber, static_cast<uint16_t>(manager.block()));
    call_game(kCopyBytes, manager.buffer(), record + kRecordData, kRecordDataBytes);
    const uint32_t crc = call_game<uint32_t>(kCrc16, kCrcBytes, record);
    store<uint16_t>(record + kRecordCrc, static_cast<uint16_t>(crc));
    const uint32_t imageOffset = block_offset(manager.block());
    store<uint32_t>(frame[kOffsetSlot], imageOffset);
    call_game(kCopyWords, record, manager.work_buffer() + imageOffset, kBlockBytes);

    const int32_t used = manager.records_used();
    if (used >= manager.block_count()) return kErrorFull;

    // The bitmap follows the last record slot, in the image and in the flash.
    const uint32_t bitmapOffset = block_offset(static_cast<uint32_t>(manager.block_count()));
    const uint32_t bitmap = manager.work_buffer() + bitmapOffset;
    const int32_t usedAfter = manager.records_used() + 1;
    call_game(kBitmapBuild, usedAfter, bitmap, manager.bitmap_blocks());
    const uint32_t bitmapBytes = manager.bitmap_blocks() << kBlockShift;
    const uint32_t source = manager.work_buffer() + bitmapOffset;
    const uint32_t target = manager.flash_offset() + bitmapOffset;
    const uint32_t written = call_game<uint32_t>(kFlashWrite, target, source, bitmapBytes);
    if (written != manager.bitmap_blocks() << kBlockShift) return kErrorWrite;

    const uint32_t slotOffset = block_offset(static_cast<uint32_t>(manager.records_used()));
    store<uint32_t>(frame[kOffsetSlot], slotOffset);
    manager.set_records_used(manager.records_used() + 1);
    const uint32_t destination = manager.flash_offset() + load<uint32_t>(frame[kOffsetSlot]);
    if (call_game<uint32_t>(kFlashWrite, destination, record, kBlockBytes) != kBlockBytes) return kErrorWrite;
    return 0;
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C03F9F4, fmMngRead, game::sdk::fm_mng_read)
VS2_GAME_FUNCTION(0x0C03FA70, flash_manager_status_step, game::sdk::flash_manager_status_step)
VS2_GAME_FUNCTION(0x0C03F4A0, flash_bitmap_build, game::sdk::flash_bitmap_build)
VS2_GAME_FUNCTION(0x0C03F6E4, flash_manager_append_block, game::sdk::flash_manager_append_block)
