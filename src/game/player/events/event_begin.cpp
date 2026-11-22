// Start of an AI event: picks the event player's facing and resets the event state.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {

// Starts the event of an AI record: the record's player (+0) gets its facing word (+44) either from the queue record
// (when the queue's byte +8 names the record's slot (+12) and that slot is the one linked to the event owner (+4)) or
// from the direction towards the queue's point (+28/+32). In the first case the record's byte +23 becomes 2 (when the
// slot's word +120 is 1) or 1 and the facing is the queue's halfword +60. The event state is then reset, the
// record's animation block (+628) is updated and the player's event cleanup runs; a record without the flag byte
// +17 finally hands over to the routine at 0x0C09CAE4 with the slot's second record (+84 table).
void ai_event_begin(uint32_t record, ContextPointer context) {
    constexpr uint32_t kResetState = 0x0C0E5D48;       // ai_event_reset_state(record)
    constexpr uint32_t kUpdateBlock = 0x0C0695D4;      // (block, player)
    constexpr uint32_t kEventCleanup = 0x0C0E5ED8;     // player_event_cleanup(record)
    constexpr uint32_t kHandOver = 0x0C09CAE4;         // (second slot record)
    constexpr uint32_t kCtxQueue = 24, kCtxSlotRecords = 76, kCtxSecondRecords = 84;
    constexpr uint32_t kRecordPlayer = 0, kRecordOwner = 4, kRecordSlot = 12, kRecordFlag = 17, kRecordMode = 23;
    constexpr uint32_t kRecordBlock = 628;
    constexpr uint32_t kQueueSlot = 8, kQueuePointX = 28, kQueuePointZ = 32, kQueueFacing = 60;
    constexpr uint32_t kSlotOwner = 792, kSlotKind = 120;
    constexpr uint32_t kPlayerFacing = 44, kPlayerX = 1136, kPlayerZ = 1144;
    constexpr uint8_t kModeOnce = 2, kModeDefault = 1;
    constexpr uint32_t kFrameBytes = 16;  // two saved registers, the return address and one local word
    uint32_t handOver = 0;
    bool handOverNeeded = false;
    {
        const GuestFrame frame(kFrameBytes);
        const int32_t slotIndex = load<int8_t>(record + kRecordSlot);
        const uint32_t queueSlot = load<uint8_t>(load<uint32_t>(context.address + kCtxQueue) + kQueueSlot);
        const uint32_t player = load<uint32_t>(record + kRecordPlayer);
        const uint32_t slot = load<uint32_t>(context.address + kCtxSlotRecords + 4 * static_cast<uint32_t>(slotIndex));
        if (queueSlot == static_cast<uint32_t>(slotIndex) &&
            load<uint32_t>(slot + kSlotOwner) == load<uint32_t>(record + kRecordOwner)) {
            store<uint8_t>(record + kRecordMode, load<uint32_t>(slot + kSlotKind) == 1 ? kModeOnce : kModeDefault);
            const uint32_t queue = load<uint32_t>(context.address + kCtxQueue);
            store<uint32_t>(player + kPlayerFacing, load<uint16_t>(queue + kQueueFacing));
        } else {
            const uint32_t queue = load<uint32_t>(context.address + kCtxQueue);
            store<uint32_t>(frame[0], queue);
            const float dz = load<float>(queue + kQueuePointZ) - load<float>(player + kPlayerZ);
            const float dx = load<float>(queue + kQueuePointX) - load<float>(player + kPlayerX);
            const uint16_t angle = static_cast<uint16_t>(static_cast<int16_t>(context_angle(context, dx, dz)));
            store<uint32_t>(player + kPlayerFacing, angle);
        }
        call_game(kResetState, record);
        call_game(kUpdateBlock, record + kRecordBlock, player);
        call_game(kEventCleanup, record);
        if (load<int8_t>(record + kRecordFlag) == 0) {
            const int32_t again = load<int8_t>(record + kRecordSlot);
            handOver = load<uint32_t>(context.address + kCtxSecondRecords + 4 * static_cast<uint32_t>(again));
            handOverNeeded = true;
        }
    }
    if (handOverNeeded) tail_call_game(kHandOver, handOver);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E5B16, ai_event_begin, game::player::ai_event_begin)
