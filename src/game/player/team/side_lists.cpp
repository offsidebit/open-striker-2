// Per-side player lists of an event record.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {

// Rebuilds the two sides' player lists of an event record. For each side the eleven team slots are visited in the
// order of one row of an 11-entry permutation table (the row is picked by the byte +8 of the side's slot descriptor in
// the context's slot table); a slot whose player's team record has the byte +15 clear is appended to the record's list
// (+97 + 11 * side), until the list holds the number of entries the match mode allows (a per-mode word). The marker
// 12345 in that word lifts the cap to all eleven slots while the limit used below stays 5. The list lengths go to
// +119 + side. Then each side's counters are cleared (+121 byte, +140 word), its limit stored at +126 and its first
// `limit` bytes at +128 + 5 * side zeroed.
void ai_build_side_lists(uint32_t record, ContextPointer context) {
    constexpr uint32_t kMatchModeSetting = 0x0C1130EE;  // () -> index into the per-mode word table
    constexpr uint32_t kModeWords = 0x0C16DC48, kSlotOrders = 0x0C16E4C4;
    constexpr uint32_t kCtxSlotRecords = 76, kCtxSlots = 12, kCtxPlayers = 196;
    constexpr uint32_t kSlotsFirst = 36, kSlotSize = 36, kSlotOrderRow = 8;
    constexpr uint32_t kPlayerTeamRecord = 3328, kTeamExcluded = 15;
    constexpr uint32_t kRecordLists = 97, kRecordCounts = 119, kRecordFlag = 124, kRecordCleared = 121;
    constexpr uint32_t kRecordLimit = 126, kRecordZeroed = 128, kRecordWord = 140;
    constexpr uint32_t kSides = 2, kSideSlots = 11, kZeroedPerSide = 5, kRowSize = 11;
    constexpr uint32_t kUnlimitedMarker = 12345;
    constexpr uint32_t kFrameBytes = 44;  // eight saved words and 12 bytes of locals
    constexpr uint32_t kSlotRecordSlot = 0, kListBaseSlot = 4, kSlotOffsetSlot = 8;
    const SavedMacl savedMacl;  // the original keeps the multiply register across its call
    const GuestFrame frame(kFrameBytes);
    const uint32_t modeIndex = static_cast<uint8_t>(call_game<uint32_t>(kMatchModeSetting));
    const uint32_t modeWord = load<uint32_t>(kModeWords + 4 * modeIndex);
    store<uint8_t>(record + kRecordFlag, 0);
    const bool unlimited = modeWord == kUnlimitedMarker;
    const int32_t limit = unlimited ? 5 : static_cast<int32_t>(modeWord);
    const uint32_t stopAt = unlimited ? kSideSlots : modeWord;

    for (uint32_t side = 0; side < kSides; ++side) {
        store<uint32_t>(frame[kSlotRecordSlot], load<uint32_t>(context.address + kCtxSlotRecords + 4 * side));
        store<uint32_t>(frame[kSlotOffsetSlot], kSlotSize * side);
        store<uint32_t>(frame[kListBaseSlot], kSideSlots * side);
        uint32_t kept = 0;
        uint32_t position = 0;
        do {
            const uint32_t slots = load<uint32_t>(context.address + kCtxSlots);
            const uint32_t descriptor = slots + kSlotsFirst + load<uint32_t>(frame[kSlotOffsetSlot]);
            const int16_t row = load<int8_t>(descriptor + kSlotOrderRow);
            const uint32_t order = kSlotOrders + static_cast<uint32_t>(row * static_cast<int16_t>(kRowSize));
            const uint32_t entry = load<uint8_t>(order + position);
            const uint32_t player = load<uint32_t>(load<uint32_t>(frame[kSlotRecordSlot]) + 4 + 4 * entry);
            const uint32_t team = load<uint32_t>(load<uint32_t>(context.address + kCtxPlayers + 4 * player) +
                                                 kPlayerTeamRecord);
            if (load<int8_t>(team + kTeamExcluded) == 0) {
                store<uint8_t>(record + kRecordLists + load<uint32_t>(frame[kListBaseSlot]) + kept, player);
                ++kept;
                if (kept == stopAt) break;
            }
            ++position;
        } while (static_cast<int32_t>(position) < static_cast<int32_t>(kSideSlots));
        store<uint8_t>(record + kRecordCounts + side, kept);
    }

    for (uint32_t side = 0; side < kSides; ++side) {
        store<uint8_t>(record + kRecordCleared + side, 0);
        store<uint32_t>(record + kRecordWord + 4 * side, 0);
        store<uint8_t>(record + kRecordLimit + side, static_cast<uint8_t>(limit));
        if (limit > 0) {
            for (int32_t index = 0; index < limit; ++index) {
                store<uint8_t>(record + kRecordZeroed + kZeroedPerSide * side + index, 0);
            }
        }
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F48BC, ai_build_side_lists, game::player::ai_build_side_lists)
