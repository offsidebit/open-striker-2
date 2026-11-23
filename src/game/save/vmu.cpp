// VMU (memory card) slot bookkeeping used by the save code.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

// A name slot of the allocation table: +0 used byte, +12 its index.
class NameSlotEntry : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t used() const { return load<uint8_t>(at(0)); }
    void set_used(uint8_t v) const { store<uint8_t>(at(0), v); }
    void set_index(uint32_t v) const { store<uint32_t>(at(12), v); }
};

constexpr uint32_t kActiveIndexWord = 0x0C1B2528;  // retries of a failed card operation (10 at start-up, -1: no limit)
constexpr uint32_t kSlotTable = 0x0C1B2550;  // 128-byte slot records
constexpr uint32_t kSlotShift = 7;
constexpr uint32_t kSlotFlagOffset = 4;
constexpr uint32_t kSlotOperationOffset = 8;

constexpr uint32_t kModeFlagMask = 1;
constexpr uint32_t kHandlersWhenSet[2] = {0x0C052628, 0x0C05263A};
constexpr uint32_t kHandlersWhenClear[2] = {0x0C052632, 0x0C052642};
constexpr uint32_t kHandlerAOffset = 12;
constexpr uint32_t kHandlerBOffset = 16;

// Name slots: 72-byte records, byte 0 = in use, word +12 = own index.
constexpr uint32_t kNameSlots = 0x0C1B9628;
constexpr uint32_t kNameSlotCountWord = 0x0C1B9868;
constexpr uint32_t kNameErrorWord = 0x0C1B986C;
constexpr uint32_t kNameSlotStride = 72;
constexpr int32_t kNameErrorValue = -249;  // stored when every name slot is taken

constexpr int32_t kCompareLength = 512;  // one VMU block

uint32_t slot_record(uint32_t index) { return kSlotTable + (index << kSlotShift); }

// Per-drive VMU records (328 bytes each). Each holds a table of 32-byte entries, stored in 512-byte blocks
// of 16 entries with one dirty byte per block.
constexpr uint32_t kDriveHeaderOffset = 28;  // word: address of the drive header
constexpr uint32_t kDriveEntriesOffset = 40;  // word: address of the entry table
constexpr uint32_t kDriveBlockDirtyOffset = 72;  // bytes: one dirty flag per block of entries
constexpr uint32_t kHeaderEntryCountOffset = 48;  // header word: number of entries
constexpr uint32_t kEntryShift = 5;  // 32-byte entries
constexpr int32_t kEntriesPerBlockShift = 4;  // 16 entries per block

// The record offset is a 16-bit product (muls.w) sign-extended, as in the original.
uint32_t drive_record(uint32_t drive) {
    const int16_t offset = static_cast<int16_t>(multiply_s16(drive, kDriveRecordBytes));
    return kDriveRecords + static_cast<uint32_t>(static_cast<int32_t>(offset));
}

}  // namespace

// vmu_set_active_index: sets the retry budget of the drive operations (see drive_retry.cpp); returns it.
uint32_t set_active_index(uint32_t index) {
    store<uint32_t>(kActiveIndexWord, index);
    return index;
}

uint32_t slot_flag(uint32_t index) { return load<uint32_t>(slot_record(index) + kSlotFlagOffset); }

void set_slot_operation(uint32_t index, uint32_t value) {
    store<uint32_t>(slot_record(index) + kSlotOperationOffset, value);
}

// Stores six parameters into words +20 .. +40 of slot `index` (the last three are stack arguments), then sets the
// slot's flag word to 1.
void set_slot_params(uint32_t index, uint32_t first, uint32_t second, uint32_t third) {
    constexpr uint32_t kParamsOffset = 20;
    const uint32_t record = slot_record(index);
    const uint32_t params[6] = {first, second, third, stack_argument(0), stack_argument(1), stack_argument(2)};
    for (uint32_t i = 0; i < 6; ++i) store<uint32_t>(record + kParamsOffset + 4 * i, params[i]);
    store<uint32_t>(record + kSlotFlagOffset, 1);
}

// Initialises slot `index` unless its flag word is already set (then returns -1): word B becomes 12, the six
// parameters are `index`, `name`, `third`, `fourth` and the two stack arguments, the name is copied in and the
// slot header is copied from the first stack argument. Returns 0.
int32_t init_slot(uint32_t index, uint32_t name, uint32_t third, uint32_t fourth) {
    constexpr uint32_t kGetSlotFlag = 0x0C032C38, kSetSlotWordB = 0x0C032C48, kSetSlotParams = 0x0C032C58;
    constexpr uint32_t kSetSlotName = 0x0C032CAC, kCopySlotHeader = 0x0C032D38;
    constexpr uint32_t kWordB = 12;
    constexpr int32_t kAlreadySet = -1;
    const uint32_t header = stack_argument(0), last = stack_argument(1);
    GuestFrame frame(20);  // two saved registers, pr and the copies of `third` and `fourth`
    if (call_game<uint32_t>(kGetSlotFlag, index) != 0) return kAlreadySet;
    call_game(kSetSlotWordB, index, kWordB);
    {
        PushedWords stackArguments{last, header, fourth};
        call_game(kSetSlotParams, index, index, name, third);
    }
    call_game(kSetSlotName, index, name, name);
    call_game(kCopySlotHeader, index, header);
    return 0;
}

// Selects the pair of callbacks (read/write halfword at offset) in the mode
// block: one pair for mode 1, another otherwise.
void set_mode_handlers(uint32_t mode) {
    const uint32_t flag = mode & kModeFlagMask;
    store<uint32_t>(load<uint32_t>(kModeBlockPointer), flag);
    const uint32_t* handlers = flag == 1 ? kHandlersWhenSet : kHandlersWhenClear;
    store<uint32_t>(load<uint32_t>(kModeBlockPointer) + kHandlerAOffset, handlers[0]);
    store<uint32_t>(load<uint32_t>(kModeBlockPointer) + kHandlerBOffset, handlers[1]);
}

// Claims the first unused name slot (marks it used, records its index) and
// returns it; when all are taken stores an error code and returns 0.
uint32_t claim_name_slot() {
    uint32_t slot = kNameSlots;
    for (int32_t i = 0; i < load<int32_t>(kNameSlotCountWord); ++i, slot += kNameSlotStride) {
        const NameSlotEntry entry(slot);
        if (entry.used() != 0) continue;
        entry.set_used(1);
        entry.set_index(static_cast<uint32_t>(i));
        return slot;
    }
    store<uint32_t>(kNameErrorWord, static_cast<uint32_t>(kNameErrorValue));
    return 0;
}

// Index of the first entry of a drive's entry table whose first byte is zero (an unused entry), or -1.
// The entry count is re-read through the header pointer on every step, as the original does.
int32_t find_free_entry(uint32_t drive) {
    const uint32_t record = drive_record(drive);
    uint32_t entry = load<uint32_t>(record + kDriveEntriesOffset);
    for (int32_t index = 0;
         index < load<int32_t>(load<uint32_t>(record + kDriveHeaderOffset) + kHeaderEntryCountOffset);
         ++index, entry += 1u << kEntryShift) {
        if (load<uint8_t>(entry) == 0) return index;
    }
    return -1;
}

// Address of entry `index` of a drive's entry table.
uint32_t entry_address(uint32_t drive, uint32_t index) {
    const uint32_t record = drive_record(drive);
    return (index << kEntryShift) + load<uint32_t>(record + kDriveEntriesOffset);
}

// Flags the 512-byte block holding entry `index` as needing to be written back.
void mark_entry_dirty(uint32_t drive, int32_t index) {
    const uint32_t record = drive_record(drive);
    store<uint8_t>(record + kDriveBlockDirtyOffset + static_cast<uint32_t>(index >> kEntriesPerBlockShift), 1);
}

// Requests operation B (0x0C0325B8) for a drive with the drive header's word +8 and the record's word +32
// (a tail jump in the original); returns its result.
uint32_t drive_request_b(uint32_t drive) {
    constexpr uint32_t kRequestB = 0x0C0325B8;
    constexpr uint32_t kDriveWord32 = 32;
    const uint32_t record = drive_record(drive);
    const uint32_t header_word = load<uint32_t>(load<uint32_t>(record + kDriveHeaderOffset) + 8);
    return tail_call_game<uint32_t>(kRequestB, drive, header_word, load<uint32_t>(record + kDriveWord32));
}

// Copies 8 header bytes from `source` into slot `index` at +108 (a tail jump into memcpy; the slot address
// is spilled to a stack word first, as in the original).
uint32_t copy_slot_header(uint32_t index, uint32_t source) {
    constexpr uint32_t kMemcpy = 0x0C03CDA8;
    constexpr uint32_t kHeaderOffset = 108;
    constexpr uint32_t kHeaderBytes = 8;
    const uint32_t slot = slot_record(index);
    {
        GuestFrame local(4);
        store<uint32_t>(local[0], slot);
    }
    return tail_call_game<uint32_t>(kMemcpy, slot + kHeaderOffset, source, kHeaderBytes);
}

// Clears a 72-byte slot table (a tail jump into memset).
uint32_t clear_slot_table(uint32_t table) {
    constexpr uint32_t kMemSetBytes = 0x0C03CE68;
    constexpr uint32_t kTableBytes = 72;
    return tail_call_game<uint32_t>(kMemSetBytes, table, 0u, kTableBytes);
}

int stub_returns_zero() { return 0; }

// Compares one 512-byte block; returns -1 if any byte differs, else 0.
int block_compare(uint32_t a, uint32_t b) {
    int result = 0;
    for (int32_t i = 0; i < kCompareLength; ++i) {
        if (load<int8_t>(a + i) != load<int8_t>(b + i)) result = -1;
    }
    return result;
}

// Clears the eight card slot records (608 bytes) and registers handler 15 for them (priority 255, data
// 0x0C34E7A8, function 0x0C122344) through 0x0C022788, as a tail jump.
uint32_t card_slots_init() {
    constexpr uint32_t kFillWords = 0x0C10CD8E;
    constexpr uint32_t kCardSlots = 0x0C34E548;
    constexpr uint32_t kCardSlotsBytes = 608;
    constexpr uint32_t kRegisterHandler = 0x0C022788;
    constexpr uint32_t kHandlerId = 15, kHandlerPriority = 255;
    constexpr uint32_t kHandlerData = 0x0C34E7A8, kHandlerFunction = 0x0C122344;
    {
        GuestFrame frame(4);
        call_game<void>(kFillWords, kCardSlots, 0u, kCardSlotsBytes);
    }
    // A tail jump: the handler registration records its caller's return address.
    return tail_call_game<uint32_t>(kRegisterHandler, kHandlerId, kHandlerPriority, kHandlerData, kHandlerFunction);
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C0324E0, vmu_set_retry_budget, game::save::set_active_index)
VS2_GAME_FUNCTION(0x0C032C38, vmu_get_slot_flag, game::save::slot_flag)
VS2_GAME_FUNCTION(0x0C032C48, vmu_set_slot_operation, game::save::set_slot_operation)
VS2_GAME_FUNCTION(0x0C032C58, vmu_set_slot_params, game::save::set_slot_params)
VS2_GAME_FUNCTION(0x0C023180, vmu_init_slot, game::save::init_slot)
VS2_GAME_FUNCTION(0x0C032D98, vmu_set_mode_handlers, game::save::set_mode_handlers)
VS2_GAME_FUNCTION(0x0C03636C, vmu_claim_name_slot, game::save::claim_name_slot)
VS2_GAME_FUNCTION(0x0C0363A2, vmu_noop_zero, game::save::stub_returns_zero)
VS2_GAME_FUNCTION(0x0C03F218, vmsfs_memcmp, game::save::block_compare)
VS2_GAME_FUNCTION(0x0C035E98, vmu_find_free_entry, game::save::find_free_entry)
VS2_GAME_FUNCTION(0x0C036324, vmu_slot_addr, game::save::entry_address)
VS2_GAME_FUNCTION(0x0C03633E, vmu_slot_mark_dirty, game::save::mark_entry_dirty)
VS2_GAME_FUNCTION(0x0C035EC8, vmu_drive_request_block_read, game::save::drive_request_b)
VS2_GAME_FUNCTION(0x0C032D38, vmu_copy_slot_header, game::save::copy_slot_header)
VS2_GAME_FUNCTION(0x0C03639A, vmu_clear_slot_table, game::save::clear_slot_table)
VS2_GAME_FUNCTION(0x0C121F58, vmu_card_slots_init, game::save::card_slots_init)
