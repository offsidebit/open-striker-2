// Memory-card drive operations with retries: each runs a per-port worker (which yields to other tasks while the
// Maple bus works) until it succeeds or the retry budget is spent, then reports progress to the slot's hook.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "save/records.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kReadMediaInfo = 0x0C03ED2C;  // io_port_read_media_info(port, info_out)
constexpr uint32_t kReadBlocks = 0x0C03EF06;     // io_port_read_blocks(port, first, buffer)
constexpr uint32_t kWriteBlocks = 0x0C03F03A;    // io_port_write_blocks(port, first, buffer)
constexpr uint32_t kInvokeSlotHook = 0x0C032B7E; // vmu_invoke_slot_hook(slot, word B, steps done, steps total)

constexpr uint32_t kRetryBudget = 0x0C1B2528;    // word: retries after a failure (10 at start-up), -1 for no limit
constexpr int32_t kRetryForever = -1;
constexpr uint32_t kStopWhenRemoved = 0x0C12A630; // word (1 in the game): a removed card ends the operation at once

constexpr uint32_t kStepsDone = 48;              // word: progress reported to the hook
constexpr uint32_t kStepsTotal = 52;             // word: expected steps, one more for every retry
constexpr uint32_t kSlotRecords = 0x0C1B2550, kSlotRecordShift = 7;  // 128-byte slot records
constexpr uint32_t kSlotWordB = 8;

constexpr int32_t kOk = 0;
constexpr int32_t kErrorRemoved = -208;          // worker: the card went away
constexpr int32_t kErrorNoDrive = -255;
constexpr int32_t kErrorWriteFailed = -192;      // passed on by the write operation only
constexpr int32_t kErrorFailed = -65536;

constexpr uint32_t kSavedBytes = 32;             // seven saved registers and the return address

// Runs `worker(port, arguments...)` with the arguments held in stack words (re-read for every attempt), as the
// game's three drive operations do; returns the worker's last status, or kErrorNoDrive straight away (no hook
// call) when the card is removed and the game stops on that.
template <uint32_t ArgumentCount>
int32_t run_with_retries(uint32_t port, uint32_t worker, uint32_t first, uint32_t second, bool passWriteFailure) {
    static_assert(ArgumentCount == 1 || ArgumentCount == 2, "one or two worker arguments");
    GuestFrame frame(kSavedBytes + 4 * ArgumentCount + 4);  // the arguments, then the record offset
    store<uint32_t>(frame[0], first);
    if (ArgumentCount == 2) store<uint32_t>(frame[4], second);
    const uint32_t offsetWord = frame[4 * ArgumentCount];

    const uint32_t recordOffset = multiply_32(port, kDriveRecordBytes);
    uint32_t retriesLeft = load<uint32_t>(kRetryBudget);
    store<uint32_t>(offsetWord, recordOffset);
    const uint32_t record = kDriveRecords + recordOffset;

    int32_t status;
    for (;;) {
        if (ArgumentCount == 1) {
            status = call_game<int32_t>(worker, port, load<uint32_t>(frame[0]));
        } else {
            status = call_game<int32_t>(worker, port, load<uint32_t>(frame[0]), load<uint32_t>(frame[4]));
        }
        if (status == kOk) break;
        if (load<uint32_t>(kStopWhenRemoved) != 0 && status == kErrorRemoved) return kErrorNoDrive;
        store<uint32_t>(record + kStepsTotal, load<uint32_t>(record + kStepsTotal) + 1);
        if (retriesLeft-- != 0) continue;
        // Out of retries (the counter wraps, so a budget of -1 keeps going practically for ever).
        if (static_cast<int32_t>(load<uint32_t>(kRetryBudget)) != kRetryForever) break;
    }

    const uint32_t progress = kDriveRecords + load<uint32_t>(offsetWord);
    store<uint32_t>(frame[0], kSlotRecords + (port << kSlotRecordShift));
    const uint32_t done = load<uint32_t>(progress + kStepsDone);
    const uint32_t total = load<uint32_t>(progress + kStepsTotal);
    store<uint32_t>(progress + kStepsDone, done + 1);
    call_game<uint32_t>(kInvokeSlotHook, port, load<uint32_t>(load<uint32_t>(frame[0]) + kSlotWordB), done, total);

    if (status == kErrorNoDrive) return kErrorNoDrive;
    if (passWriteFailure && status == kErrorWriteFailed) return kErrorWriteFailed;
    return status == kOk ? kOk : kErrorFailed;
}

}  // namespace

// vmu_entry_get_media_info: reads the card's media information of `port` into `info`.
int32_t entry_get_media_info(uint32_t port, uint32_t info) {
    return run_with_retries<1>(port, kReadMediaInfo, info, 0, false);
}

// vmu_entry_read_blocks: reads blocks from the card of `port` (worker arguments `first`, `buffer`).
int32_t entry_read_blocks(uint32_t port, uint32_t first, uint32_t buffer) {
    return run_with_retries<2>(port, kReadBlocks, first, buffer, false);
}

// vmu_entry_write_blocks: writes blocks to the card of `port`; a write failure (-192) is passed on as such.
int32_t entry_write_blocks(uint32_t port, uint32_t first, uint32_t buffer) {
    return run_with_retries<2>(port, kWriteBlocks, first, buffer, true);
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C0324E8, vmu_entry_get_media_info, game::save::entry_get_media_info)
VS2_GAME_FUNCTION(0x0C0325B8, vmu_entry_read_blocks, game::save::entry_read_blocks)
VS2_GAME_FUNCTION(0x0C03268C, vmu_entry_write_blocks, game::save::entry_write_blocks)
