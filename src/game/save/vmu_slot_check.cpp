// Readiness check of a memory-card port slot before its directory is used.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

// A claimed name-slot record: filled from a directory entry.
class NameSlot : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_byte_1(uint8_t v) const { store<uint8_t>(at(1), v); }
    void set_half_2(uint16_t v) const { store<uint16_t>(at(2), v); }
    void set_word_4(uint32_t v) const { store<uint32_t>(at(4), v); }
    void set_slot(uint32_t v) const { store<uint32_t>(at(40), v); }
    void set_word_52(uint32_t v) const { store<uint32_t>(at(52), v); }
    void set_size(uint32_t v) const { store<uint32_t>(at(56), v); }
    void set_size_copy(uint32_t v) const { store<uint32_t>(at(64), v); }
};

constexpr uint32_t kMountedFlags = 0x0C1B53A8;     // word per slot: nonzero while the card is mounted

constexpr uint32_t kPortIsReady = 0x0C03F238;      // (slot) -> nonzero when the port answers
constexpr uint32_t kPortCanStart = 0x0C03F278;     // (slot) -> nonzero when a request can start
constexpr uint32_t kPortReset = 0x0C0334D0;        // (slot)
constexpr uint32_t kSlotCheck = 0x0C022ABC;        // stub jumping to vmu_slot_check_ready(slot)
constexpr uint32_t kNoOp = 0x0C0363A2;             // (slot, argument) -> 0
constexpr uint32_t kReadEntry = 0x0C035DE4;        // (slot, argument, 44-byte buffer) -> negative on failure
constexpr uint32_t kRecordsReady = 0x0C1B496A;     // byte of each record (record + 2): slot is in use
constexpr uint32_t kRecordsOpen = 0x0C1B4970;      // byte of each record (record + 8): slot accepts requests
constexpr uint32_t kSlotCompact = 0x0C0363A6;      // (slot, name) -> negative on failure
constexpr uint32_t kClaimNameSlot = 0x0C03636C;    // (slot) -> handle of a free name slot, or 0
constexpr uint32_t kClearNameSlot = 0x0C03639A;    // (handle)
constexpr uint32_t kLastFindResult = 0x0C1B986C;   // word: result of the last directory search
constexpr int32_t kErrorNoNameSlot = -249;
constexpr int32_t kErrorCompactFailed = -191;
constexpr int32_t kErrorNoMarker = -245;
constexpr int32_t kErrorReadFailed = -251;
constexpr uint32_t kEntryBufferBytes = 44;
constexpr uint32_t kEntryResultOffset = 40;        // last word of the buffer, returned to the caller

constexpr int32_t kErrorNotAvailable = -255;
constexpr int32_t kErrorBadMarker = -253;

constexpr uint32_t kActiveOffset = 2;              // byte: slot is in use
constexpr uint32_t kAcceptsOffset = 8;             // byte: slot accepts requests
constexpr uint32_t kMarkerPointerOffset = 32;      // word: address of the 16 marker bytes
constexpr uint32_t kCleared1Offset = 11;           // bytes cleared when the marker is wrong
constexpr uint32_t kCleared2Offset = 12;
constexpr uint32_t kMarkerBytes = 16;
constexpr uint8_t kMarkerByte = 0x55;

}  // namespace

// Reads the next directory entry of `slot` into a local buffer after the readiness checks of
// vmu_slot_check_ready (repeated here on the record bytes) and returns the buffer's last word, or a negative
// error: -255 slot unavailable, -253 slot check failed, -245 argument check failed, -251 read failed.
int32_t vmu_slot_next_entry(uint32_t slot, uint32_t argument) {
    GuestFrame frame(8 + 4 + kEntryBufferBytes);  // saved register, return address, spilled argument, buffer
    store<uint32_t>(frame[0], argument);
    const int32_t offset = static_cast<int16_t>(multiply_s16(slot, kDriveRecordBytes));
    if (load<uint8_t>(kRecordsReady + offset) == 0) return kErrorNotAvailable;
    if (call_game<uint32_t>(kPortIsReady, slot) == 0) {
        call_game<uint32_t>(kPortReset, slot);
        return kErrorNotAvailable;
    }
    if (call_game<uint32_t>(kPortCanStart, slot) == 0) return kErrorNotAvailable;
    const int32_t again = static_cast<int16_t>(multiply_s16(slot, kDriveRecordBytes));
    if (load<uint8_t>(kRecordsOpen + again) == 0) return kErrorNotAvailable;

    if (static_cast<int32_t>(call_game<uint32_t>(kSlotCheck, slot)) < 0) return kErrorBadMarker;
    if (static_cast<int32_t>(call_game<uint32_t>(kNoOp, slot, load<uint32_t>(frame[0]))) < 0) return kErrorNoMarker;
    const int32_t read =
        static_cast<int32_t>(call_game<uint32_t>(kReadEntry, slot, load<uint32_t>(frame[0]), frame[4]));
    if (read < 0) return kErrorReadFailed;
    return load<int32_t>(frame[4 + kEntryResultOffset]);
}

// Opens the named file of `slot`: after the readiness checks it claims a name slot, searches the directory
// for `name` and fills the slot from the directory entry. `*handle` receives the name slot (0 on failure).
// Returns 0 or a negative error: -255 unavailable, -253 slot check failed, -249 argument check failed or no
// name slot, -191 compaction failed, -251 name not found.
int32_t vmu_slot_open_entry(uint32_t slot, uint32_t name, uint32_t handle) {
    GuestFrame frame(20 + 48);  // four saved registers, the return address and 48 bytes of locals
    store<uint32_t>(frame[0], handle);
    store<uint32_t>(handle, 0);
    const int32_t offset = static_cast<int16_t>(multiply_s16(slot, kDriveRecordBytes));
    if (load<uint8_t>(kRecordsReady + offset) == 0) return kErrorNotAvailable;
    if (call_game<uint32_t>(kPortIsReady, slot) == 0) {
        call_game<uint32_t>(kPortReset, slot);
        return kErrorNotAvailable;
    }
    if (call_game<uint32_t>(kPortCanStart, slot) == 0) return kErrorNotAvailable;
    const int32_t again = static_cast<int16_t>(multiply_s16(slot, kDriveRecordBytes));
    if (load<uint8_t>(kRecordsOpen + again) == 0) return kErrorNotAvailable;

    if (static_cast<int32_t>(call_game<uint32_t>(kSlotCheck, slot)) < 0) return kErrorBadMarker;
    if (static_cast<int32_t>(call_game<uint32_t>(kNoOp, slot, name)) < 0) return kErrorNoNameSlot;
    if (static_cast<int32_t>(call_game<uint32_t>(kSlotCompact, slot, name)) < 0) return kErrorCompactFailed;
    const uint32_t claimed = call_game<uint32_t>(kClaimNameSlot, slot);
    if (claimed == 0) return kErrorNoNameSlot;

    const int32_t found = static_cast<int32_t>(call_game<uint32_t>(kReadEntry, slot, name, frame[4]));
    store<int32_t>(kLastFindResult, found);
    if (found < 0) {
        call_game<uint32_t>(kClearNameSlot, claimed);
        return kErrorReadFailed;
    }
    // Directory entry fields (offsets within the 44-byte buffer at frame[4]).
    const NameSlot record(claimed);
    record.set_word_4(0);
    record.set_word_52(load<uint32_t>(frame[44]));
    const uint32_t size = load<uint32_t>(frame[16]);
    record.set_size(size);
    record.set_size_copy(size);
    record.set_slot(slot);
    record.set_half_2(load<uint16_t>(frame[12]));
    record.set_byte_1(load<uint8_t>(frame[14]));
    store<uint32_t>(load<uint32_t>(frame[0]), claimed);
    return 0;
}

// Returns 0 when the slot's port is active, ready and not yet mounted, and its marker block holds only the
// marker byte; -255 when the slot or port is unavailable (resetting the port if it is not ready); -253 when
// the card is already mounted or the marker block is wrong (which also clears two record bytes).
int32_t vmu_slot_check_ready(uint32_t slot) {
    GuestFrame frame(16);  // two saved registers, the return address and the spilled record offset
    const int32_t offset = static_cast<int16_t>(multiply_s16(slot, kDriveRecordBytes));
    store<int32_t>(frame[0], offset);
    const uint32_t record = kDriveRecords + offset;
    if (load<uint8_t>(record + kActiveOffset) == 0) return kErrorNotAvailable;
    if (call_game<uint32_t>(kPortIsReady, slot) == 0) {
        call_game<uint32_t>(kPortReset, slot);
        return kErrorNotAvailable;
    }
    if (call_game<uint32_t>(kPortCanStart, slot) == 0) return kErrorNotAvailable;
    if (load<uint8_t>(kDriveRecords + load<uint32_t>(frame[0]) + kAcceptsOffset) == 0) return kErrorNotAvailable;

    const uint32_t markers = load<uint32_t>(record + kMarkerPointerOffset);
    for (uint32_t i = 0; i < kMarkerBytes; ++i) {
        if (load<uint8_t>(markers + i) != kMarkerByte) {
            store<uint8_t>(record + kCleared1Offset, 0);
            store<uint8_t>(record + kCleared2Offset, 0);
            return kErrorBadMarker;
        }
    }
    return load<uint32_t>(kMountedFlags + slot * 4) == 0 ? 0 : kErrorBadMarker;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C03551A, vmu_slot_check_ready, game::save::vmu_slot_check_ready)
VS2_GAME_FUNCTION(0x0C0353B8, vmu_slot_next_entry, game::save::vmu_slot_next_entry)
VS2_GAME_FUNCTION(0x0C033CFC, vmu_slot_open_entry, game::save::vmu_slot_open_entry)
