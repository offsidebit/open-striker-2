// Search of a memory card's directory for the game's own save files. Each candidate is a 16-byte record: it is
// read through the guarded card calls, its first ten bytes are compared with the game's file signature, and the
// ones that match are looked up and collected.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kSlotFlag = 0x0C032C38;            // vmu_get_slot_flag(slot): nonzero while the slot is unusable
constexpr uint32_t kReadRecord = 0x0C03481C;          // (slot, record address) -> negative on failure
constexpr uint32_t kReadNextRecord = 0x0C03491E;      // (slot, record address) -> negative on failure
constexpr uint32_t kLookupRecord = 0x0C022FD2;        // (slot, record address, &result) -> negative on failure
constexpr uint32_t kReadFirstRecord = 0x0C022BD8;     // guarded_record_call into 0C03481C
constexpr uint32_t kReadFollowingRecord = 0x0C022C06;  // guarded_record_call into 0C03491E
constexpr uint32_t kHasSignature = 0x0C121F96;        // (record) -> 1 when the record starts with the signature
constexpr uint32_t kSignature = 0x0C17FDF0;           // "VS2_DATA_R" and its terminator
constexpr uint32_t kSignatureStored = 11;             // bytes copied to the local comparison buffer
constexpr uint32_t kSignatureCompared = 10;           // bytes compared
constexpr int32_t kErrorSlotBusy = -1;
constexpr int32_t kErrorReadFailed = -251;            // the one read error that ends the scan quietly
constexpr uint32_t kRecordBytes = 16;
constexpr int32_t kMaxMatches = 10;
constexpr uint32_t kResultValueOffset = 4;            // s16 of the lookup result: the value kept for each match

// Calls `target(slot, record)` unless the slot's flag word is nonzero, in which case it answers -1.
uint32_t guarded_record_call(uint32_t target, uint32_t slot, uint32_t record) {
    {
        GuestFrame frame(12);
        store<uint32_t>(frame[0], slot);
        store<uint32_t>(frame[4], record);
        if (call_game<uint32_t>(kSlotFlag, load<uint32_t>(frame[0])) != 0) return static_cast<uint32_t>(kErrorSlotBusy);
        slot = load<uint32_t>(frame[0]);
        record = load<uint32_t>(frame[4]);
    }
    return tail_call_game<uint32_t>(target, slot, record);
}

}  // namespace

// vmu_checked_read_record: (slot, record) -> -1 when the slot's flag word is nonzero, else the result of 0C03481C.
uint32_t vmu_checked_read_record(uint32_t slot, uint32_t record) {
    return guarded_record_call(kReadRecord, slot, record);
}

// vmu_checked_read_next_record: the same guard in front of 0C03491E.
uint32_t vmu_checked_read_next_record(uint32_t slot, uint32_t record) {
    return guarded_record_call(kReadNextRecord, slot, record);
}

// 1 when the first ten bytes of `record` equal the game's file signature, else 0. The signature is first copied
// to a local buffer, as the original does, and compared byte by byte from there.
uint32_t record_has_signature(uint32_t record) {
    GuestFrame frame(16);
    copy_bytes(frame[0], kSignature, kSignatureStored);
    for (uint32_t i = 0; i < kSignatureCompared; ++i) {
        if (load<int8_t>(record + i) != load<int8_t>(frame[0] + i)) return 0;
    }
    return 1;
}

// Collects the game's save files among the 16-byte records at `base`, read through card slot `slot`: the first
// record is examined, then the following ones until ten have been taken. For each record that carries the
// signature, the lookup (0C022FD2) fills a local result whose halfword at +4 is appended, as a byte, at `*out`
// (the pointer advances) and the byte at `count` is incremented; `count` starts at 0. Returns 0 when the scan ran
// to an end (ten records, or the read failed with -251) and 1 on any other failure.
int32_t save_entry_scan(uint32_t slot, uint32_t base, uint32_t count, uint32_t out) {
    GuestFrame frame(52);
    store<uint32_t>(frame[0], out);
    store<uint8_t>(count, 0);

    // Appends the value the lookup found for `record`; false when the lookup failed.
    const auto collect = [&](uint32_t record) {
        if (call_game<int32_t>(kLookupRecord, slot, record, frame[4]) < 0) return false;
        const uint32_t cursor = load<uint32_t>(frame[0]) + 1;
        store<uint32_t>(frame[0], cursor);
        store<uint8_t>(cursor - 1, static_cast<uint8_t>(load<int16_t>(frame[4] + kResultValueOffset)));
        store<uint8_t>(count, static_cast<uint8_t>(load<int8_t>(count) + 1));
        return true;
    };
    const auto record_at = [&](int32_t index) { return base + static_cast<uint32_t>(index) * kRecordBytes; };

    int32_t status = call_game<int32_t>(kReadFirstRecord, slot, base);
    if (status < 0) return status == kErrorReadFailed ? 0 : 1;
    if (call_game<uint32_t>(kHasSignature, base) != 0 && !collect(base)) return 1;
    for (;;) {
        status = call_game<int32_t>(kReadFollowingRecord, slot, record_at(load<int8_t>(count)));
        if (status < 0) return status == kErrorReadFailed ? 0 : 1;
        const uint32_t record = record_at(load<int8_t>(count));
        if (call_game<uint32_t>(kHasSignature, record) != 0 && !collect(record_at(load<int8_t>(count)))) return 1;
        if (load<int8_t>(count) >= kMaxMatches) return 0;
    }
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C022BD8, vmu_checked_read_record, game::save::vmu_checked_read_record)
VS2_GAME_FUNCTION(0x0C022C06, vmu_checked_read_next_record, game::save::vmu_checked_read_next_record)
VS2_GAME_FUNCTION(0x0C121F96, save_record_has_signature, game::save::record_has_signature)
VS2_GAME_FUNCTION(0x0C121FCE, save_entry_scan, game::save::save_entry_scan)
