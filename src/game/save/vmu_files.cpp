// Memory-card file handling: reading back a saved file's payload and per-slot command requests.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

// --- reading a file's payload ---
constexpr uint32_t kCheckIdle = 0x0C023004;       // (slot) -> -1 while the slot is busy
constexpr uint32_t kBuildBlock = 0x0C02360C;      // (output block, descriptor) -> status
constexpr uint32_t kFileDescriptor = 0x0C349F48;
constexpr uint32_t kBuildStatus = 0x0C349F1B;     // byte: status of the last block build
constexpr uint32_t kCopyWords = 0x0C10CDD0;       // (destination, source, bytes)
constexpr uint32_t kLocalBytes = 100;           // the spilled destination word and the 96-byte block
constexpr uint32_t kBlockPayloadOffset = 88;      // word: address of the payload; +92 holds its size
constexpr int32_t kBusy = -1;

// --- slot commands ---
constexpr uint32_t kSlotRecords = 0x0C34E548;     // 76-byte records
constexpr uint32_t kSlotRecordBytes = 76;
constexpr uint32_t kGuardedCall = 0x0C022B7C;     // (slot, argument block) -> 0 on success, -1 while flagged
constexpr uint32_t kFillWords = 0x0C10CD8E;       // (destination, value, bytes)

constexpr uint32_t kRecordState = 0;              // halfword
constexpr uint32_t kRecordResult = 2;             // halfword
constexpr uint32_t kRecordArgument = 4;           // word
constexpr uint32_t kRecordCleared8 = 8;
constexpr uint32_t kRecordCleared12 = 12;
constexpr uint32_t kRecordFlag = 16;              // word, cleared on exit
constexpr uint32_t kRecordBlock = 20;             // 56-byte argument block
constexpr uint32_t kRecordBlockBytes = 56;

constexpr uint32_t kCommandStart = 1;
constexpr uint32_t kCommandClear = 2;

}  // namespace

// Builds the file block described at the fixed descriptor and copies its payload to `destination`.
// Returns 0 when the slot is busy, 1 after the copy. `slot` is only handed on to the idle check.
uint32_t read_file_payload(uint32_t slot, uint32_t destination) {
    GuestFrame frame(8 + kLocalBytes);  // saved register, return address and the locals
    store<uint32_t>(frame[0], destination);
    if (static_cast<int32_t>(call_game<uint32_t>(kCheckIdle, slot)) == kBusy) return 0;
    const uint32_t block = frame[4];
    const uint8_t status = call_game<uint32_t>(kBuildBlock, block, kFileDescriptor);
    store<uint8_t>(kBuildStatus, status);
    const uint32_t bytes = load<uint32_t>(block + kBlockPayloadOffset + 4);
    const uint32_t payload = load<uint32_t>(block + kBlockPayloadOffset);
    call_game<uint32_t>(kCopyWords, load<uint32_t>(frame[0]), payload, bytes);
    return 1;
}

// Slot command: 1 starts (with `argument` 0: marks the slot busy and, when the guarded call accepts, flags the
// result), 2 clears the whole record, any other command stores `argument` and issues the guarded call.
// The record's flag word is always cleared at the end. Returns 0.
uint32_t slot_command(uint32_t slot, uint32_t command, uint32_t argument) {
    GuestFrame frame(16);  // two saved registers, return address and MACL
    const SavedMacl savedMacl;  // the original saves MACL and leaves the record offset in it for its callees
    const uint32_t record = kSlotRecords + multiply_32(slot, kSlotRecordBytes);
    if (command == kCommandStart) {
        if (argument == 0) {
            store<uint16_t>(record + kRecordState, 1);
            const uint32_t result = call_game<uint32_t>(kGuardedCall, slot, record + kRecordBlock);
            if (result == 0) store<uint16_t>(record + kRecordResult, 1);
            store<uint32_t>(record + kRecordArgument, 0);
        }
    } else if (command == kCommandClear) {
        store<uint16_t>(record + kRecordState, 0);
        store<uint16_t>(record + kRecordResult, 0);
        store<uint32_t>(record + kRecordCleared8, 0);
        store<uint32_t>(record + kRecordCleared12, 0);
        store<uint32_t>(record + kRecordFlag, 0);
        call_game<void>(kFillWords, record + kRecordBlock, 0u, kRecordBlockBytes);
    } else {
        store<uint32_t>(record + kRecordArgument, argument);
        call_game<uint32_t>(kGuardedCall, slot, record + kRecordBlock);
    }
    store<uint32_t>(record + kRecordFlag, 0);
    return 0;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C122104, file_open_handle, game::save::read_file_payload)
VS2_GAME_FUNCTION(0x0C122356, vmu_slot_command, game::save::slot_command)
