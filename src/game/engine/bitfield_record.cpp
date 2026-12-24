// Setting up a packed 16-bit action word from a per-side table: the action number (10 bits), a 5-bit parameter and
// a flag bit are copied field by field, a few actions take their word from a neighbouring table entry instead, and
// three turning actions step back by one when the facing is already within a third of a turn of the target.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/action_word.h"

namespace vs2::game::engine {
namespace {

using player::ActionWord;
using player::action_word_at;

// The table: per side 9 halfword entries, from +6.
constexpr uint32_t kTableFirstEntry = 6;
constexpr uint32_t kSideEntryBytes = 18;
constexpr uint32_t kSideEntries = 9;

// Actions that use a neighbouring entry: index + 1, or index - 1 when mirrored, wrapped into 1..8.
constexpr uint32_t kNeighbourActions[] = {17, 18, 25, 26};
constexpr uint32_t kNeighbourMask = 7;

// Turning actions and the action they step back to.
constexpr uint32_t kTurnA = 404, kTurnB = 408, kTurnC = 412;
constexpr uint32_t kStepBackA = 403, kStepBackB = 407, kStepBackC = 411;

// Facing angles: 0x10000 per turn.
constexpr int32_t kQuarterTurn = 16383;
constexpr int32_t kThirdTurn = 21845;
constexpr uint32_t kSourceHolder = 3328;        // word of the first argument: the record holding the target angle
constexpr uint32_t kTargetAngle = 680;          // word: the target angle
constexpr uint32_t kContextFacingHolder = 4;    // word of the context record
constexpr uint32_t kFacingRecord = 14488;       // word: the record whose halfword +6 is the facing angle
constexpr uint32_t kFacingAngle = 6;

}  // namespace

// util_bitfield_record_set: fills `action` from entry `index` (entry 0 when it is 9 or
// more) of side `side` (0 or nonzero) of `table`. For the actions 17, 18, 25 and 26 the
// word is then taken from the neighbouring entry instead (side as passed, not reduced to 0/1). Finally a turning
// action (404, 408 or 412) becomes the one before it when the angle between the facing (from the context) and the
// target angle (from `source`) shifted by a quarter turn - to one side or, for 412 and mirrored words, the other -
// is less than a third of a turn.
void set_action_word(uint32_t source, ActionWord& action, uint32_t table, uint32_t side, uint8_t index,
                     ContextPointer context) {
    const uint32_t sideByte = side & 0xFF;
    const uint32_t sideIndex = sideByte != 0 ? 1 : 0;

    uint32_t entry = table + kTableFirstEntry + sideIndex * kSideEntryBytes;
    if (static_cast<int32_t>(index) < static_cast<int32_t>(kSideEntries)) entry += index * 2;
    action = action_word_at(entry);

    const uint32_t number = action.index();
    for (const uint32_t neighbourAction : kNeighbourActions) {
        if (number != neighbourAction) continue;
        const uint32_t neighbour = (((action.side() != 0 ? index - 2 : index) & kNeighbourMask) + 1) & 0xFF;
        action = action_word_at(table + kTableFirstEntry + sideByte * kSideEntryBytes + neighbour * 2);
        break;
    }

    const uint32_t target = load<uint32_t>(load<uint32_t>(source + kSourceHolder) + kTargetAngle);
    const uint32_t turn = action.index();
    uint32_t stepBack;
    int32_t shift;
    if (turn == kTurnA) {
        stepBack = kStepBackA;
        shift = action.side() != 0 ? kQuarterTurn : -kQuarterTurn;
    } else if (turn == kTurnB) {
        stepBack = kStepBackB;
        shift = action.side() != 0 ? kQuarterTurn : -kQuarterTurn;
    } else if (turn == kTurnC) {
        stepBack = kStepBackC;
        shift = action.side() != 0 ? -kQuarterTurn : kQuarterTurn;
    } else {
        return;
    }
    const uint32_t facingRecord =
        load<uint32_t>(load<uint32_t>(context.address + kContextFacingHolder) + kFacingRecord);
    const uint32_t facing = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(facingRecord + kFacingAngle)));
    const int32_t difference = static_cast<int16_t>(facing - (target + static_cast<uint32_t>(shift)));
    const uint32_t distance = static_cast<uint32_t>(difference >= 0 ? difference : -difference) & 0xFFFF;
    if (static_cast<int32_t>(distance) >= kThirdTurn) return;
    action.set_index(stepBack);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C062BC0, util_bitfield_record_set, game::engine::set_action_word)
