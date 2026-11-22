// Moving queued display lists and data blocks to the tile accelerator through the channel-2 DMA queue
// (ta_dma_send_block), and the graphics library's reset of its frame-slot bookkeeping.
//
// ta_dma_send_block answers 256 while the queue bank it needs is still busy; the callers below simply ask again.
// Those retry loops wait for the DMA-end interrupt to retire a transfer, so each keeps the original's back-edge
// safe point (loop_back_edge) and its calls in the same order and number.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kSendBlock = 0x0C0546A0;   // ta_dma_send_block(destination, source, length, burst, [&entry])
constexpr int32_t kQueueBusy = 256;
constexpr uint32_t kTaFifo = 0x10000000;

// Sends one block; the queue entry's address is written to the word at `entryOut` (the fifth argument, pushed for
// the call as the original does).
int32_t send_block(uint32_t destination, uint32_t source, uint32_t length, uint32_t burst, uint32_t entryOut) {
    PushedWords pushed({entryOut});
    return call_game<int32_t>(kSendBlock, destination, source, length, burst);
}

}  // namespace

// ta_flush_pending_lists_except: for the frame slot being filled (0C23A9B8), sends every one of the five display
// lists that has a queued block - except list `skippedList` - to the TA FIFO in 16-word bursts. The block's length
// (table 0C23AA2C) is sent with its 32-byte list header added; with the shared header enabled (0C23AA90 == 1), the
// two modifier-volume lists (1 and 3) are preceded by the shared header block (0C23AA94, length 0C23AA98), its list
// type field (bits 24-27) set to the list's number. Each send is repeated while the queue is busy.
void ta_flush_pending_lists_except(uint32_t skippedList) {
    constexpr uint32_t kFillingSlot = 0x0C23A9B8;
    constexpr uint32_t kListSources = 0x0C23A9DC, kListLengths = 0x0C23AA2C, kListTableBytes = 16;
    constexpr uint32_t kListCount = 5, kModifierListA = 1, kModifierListB = 3;
    constexpr uint32_t kListHeaderBytes = 32;
    constexpr uint32_t kSharedHeaderEnabled = 0x0C23AA90, kSharedHeader = 0x0C23AA94;
    constexpr uint32_t kSharedHeaderLength = 0x0C23AA98;
    constexpr uint32_t kListTypeKeep = 0xF0FFFFFF, kListTypeShift = 24;
    constexpr uint32_t kBurstWords = 16;
    constexpr uint32_t kFrameBytes = 40;   // seven saved registers, pr, the queue-entry word and the argument
    GuestFrame frame(kFrameBytes);
    const uint32_t entryOut = frame[0];
    const uint32_t slotIndex = 4 * load<uint32_t>(kFillingSlot);
    for (uint32_t list = 0;;) {
        const uint32_t lengthWord = kListLengths + slotIndex + list * kListTableBytes;
        const uint32_t sourceWord = kListSources + slotIndex + list * kListTableBytes;
        if (load<uint32_t>(lengthWord) != 0 && skippedList != list) {
            if (load<uint32_t>(kSharedHeaderEnabled) == 1 && (list == kModifierListA || list == kModifierListB)) {
                const uint32_t header = load<uint32_t>(kSharedHeader);
                const uint32_t headerWord = load<uint32_t>(load<uint32_t>(kSharedHeader));
                store<uint32_t>(header, (headerWord & kListTypeKeep) | list << kListTypeShift);
                for (;;) {
                    const uint32_t length = load<uint32_t>(kSharedHeaderLength);
                    const uint32_t source = load<uint32_t>(kSharedHeader);
                    if (send_block(kTaFifo, source, length, kBurstWords, entryOut) != kQueueBusy) break;
                    loop_back_edge(0x0C04BB44);
                }
            }
            for (;;) {
                const uint32_t length = load<uint32_t>(lengthWord) + kListHeaderBytes;
                const uint32_t source = load<uint32_t>(sourceWord);
                if (send_block(kTaFifo, source, length, kBurstWords, entryOut) != kQueueBusy) break;
                loop_back_edge(0x0C04BB5C);
            }
        }
        if (++list >= kListCount) break;
        loop_back_edge(0x0C04BB0E);
    }
}

// ta_dma_copy_block: copies `bytes` from `source` to tile-accelerator memory at `destination` (an offset into the
// 11000000 / A4000000 area). When both addresses are 32-byte aligned and interrupts are not masked, the source is
// purged from the operand cache (kmiPurgeMemory), the whole 32-byte blocks go through the DMA queue in 24-word
// bursts (repeated while the queue is busy; the queue entry's key is kept at 0C23AA88, 0 when there was nothing to
// send) and the tail through the store queues (sq_copy_words to A4000000 + offset); with 0C23AA8C == 1 it then
// waits for the transfer (ta_dma_wait_key_idle). Otherwise everything is copied through the store queues. Returns 1.
int32_t ta_dma_copy_block(uint32_t destination, uint32_t source, uint32_t bytes) {
    constexpr uint32_t kPurgeMemory = 0x0C058ACE;    // kmiPurgeMemory(address, bytes)
    constexpr uint32_t kCopyWords = 0x0C058A3E;      // sq_copy_words(destination, source, bytes)
    constexpr uint32_t kWaitKeyIdle = 0x0C054A80;    // ta_dma_wait_key_idle(key)
    constexpr uint32_t kDmaArea = 0x11000000, kStoreQueueArea = 0xA4000000;
    constexpr uint32_t kBlockMask = 31, kBurstWords = 24;
    constexpr uint32_t kLastKey = 0x0C23AA88, kWaitForCopies = 0x0C23AA8C;
    constexpr uint32_t kFrameBytes = 36;   // seven saved registers, pr and the queue-entry word
    GuestFrame frame(kFrameBytes);
    const uint32_t entryOut = frame[0];
    const uint32_t level = interrupt_mask();
    if ((destination & kBlockMask) != 0 || (source & kBlockMask) != 0 || level != 0) {
        call_game(kCopyWords, kStoreQueueArea + destination, source, bytes);
        return 1;
    }
    call_game(kPurgeMemory, source, bytes);
    const uint32_t wholeBytes = bytes & ~kBlockMask;
    if (wholeBytes != 0) {
        while (send_block(kDmaArea + destination, source, wholeBytes, kBurstWords, entryOut) == kQueueBusy) {
            loop_back_edge(0x0C058BA8);
        }
        store<uint32_t>(kLastKey, load<uint32_t>(load<uint32_t>(entryOut)));
    } else {
        store<uint32_t>(kLastKey, 0);
    }
    const uint32_t tailBytes = bytes & kBlockMask;
    if (tailBytes != 0) {
        call_game(kCopyWords, kStoreQueueArea + destination + wholeBytes, source + wholeBytes, tailBytes);
    }
    if (load<uint32_t>(kWaitForCopies) == 1) call_game(kWaitKeyIdle, load<uint32_t>(kLastKey));
    return 1;
}

// ta_reset_state: resets the frame-slot bookkeeping - slot 0 free (0) and slots 1-3 unused (-1); filling, render and
// current slot 0 - then lets a running render and, in double-buffer mode, a list being filled finish: while the
// flag is set, the idle hook (0C23A8C4, argument 0C23A8C8) runs, for at most 11 V-blanks of the counter 0C23A9CC
// (restarted for the list wait). Both flags are cleared at the end.
void ta_reset_state() {
    constexpr uint32_t kSlotStates = 0x0C23A9A8, kSlotCount = 4, kSlotFree = 0;
    constexpr int32_t kSlotUnused = -1;
    constexpr uint32_t kFillingSlot = 0x0C23A9B8, kRenderSlot = 0x0C23A9BC, kCurrentSlot = 0x0C23A9C0;
    constexpr uint32_t kVblankCount = 0x0C23A9CC, kWaitVblanks = 10;
    constexpr uint32_t kRenderBusy = 0x0C23A864, kListEndPending = 0x0C23A868, kSingleBuffer = 0x0C23A9A0;
    constexpr uint32_t kIdleHook = 0x0C23A8C4, kIdleHookArgument = 0x0C23A8C8;
    constexpr uint32_t kFrameBytes = 12;   // r13, r14 and pr
    GuestFrame frame(kFrameBytes);
    store<uint32_t>(kSlotStates, kSlotFree);
    for (uint32_t slot = 1; slot < kSlotCount; ++slot) store<int32_t>(kSlotStates + 4 * slot, kSlotUnused);
    store<uint32_t>(kFillingSlot, 0);
    store<uint32_t>(kRenderSlot, 0);
    store<uint32_t>(kCurrentSlot, 0);
    store<uint32_t>(kVblankCount, 0);
    // Runs the idle hook while `flag` is set, giving up once the V-blank counter passes the limit.
    const auto wait_while = [&](uint32_t flag, uint32_t loopHead) {
        if (load<uint32_t>(flag) == 0) return;
        for (;;) {
            const uint32_t hook = load<uint32_t>(kIdleHook);
            call_game(hook, load<uint32_t>(kIdleHookArgument));
            if (load<uint32_t>(kVblankCount) > kWaitVblanks) return;
            if (load<uint32_t>(flag) == 0) return;
            loop_back_edge(loopHead);
        }
    };
    wait_while(kRenderBusy, 0x0C051542);
    if (load<uint32_t>(kSingleBuffer) == 0) {
        store<uint32_t>(kVblankCount, 0);
        wait_while(kListEndPending, 0x0C05156E);
    }
    store<uint32_t>(kListEndPending, 0);
    store<uint32_t>(kRenderBusy, 0);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C04BAE0, ta_flush_pending_lists_except, game::gfx::ta_flush_pending_lists_except)
VS2_GAME_FUNCTION(0x0C058B60, ta_dma_copy_block, game::gfx::ta_dma_copy_block)
VS2_GAME_FUNCTION(0x0C05150E, ta_reset_state, game::gfx::ta_reset_state)
