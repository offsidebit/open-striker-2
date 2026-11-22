// A periodic adjustment of one side's rating word in the match record, from the two sides' slot records, a code
// table and two helper scores. Run by the player code (0C0FDC7A) for a side whose slot word +20 is zero; its result
// is stored by the caller.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSlotRatio16 = 0x0C0AD268;   // match_slot_ratio_16(slot): float
constexpr uint32_t kSlotRatio17 = 0x0C0AD2AE;   // match_slot_ratio_17(slot): float
constexpr uint32_t kScoreA = 0x0C0AD088;        // sub_0c0ad088(): int, from the match record
constexpr uint32_t kScoreB = 0x0C0AD160;        // sub_0c0ad160(): int, from the match record

constexpr uint32_t kContextMatchRecord = 0x0C;  // context word: the match record
constexpr uint32_t kContextTeams = 0x4C;        // context: inline array of team record pointers
constexpr uint32_t kTeamWord120 = 120;          // team: word; 0 here, or 1 for the other team, means no update

// Match record fields.
constexpr uint32_t kRatings = 16;               // s32 per side (only the low byte is read back)
constexpr uint32_t kAdjustEnabled = 11;         // s8: non-zero enables the score-based adjustment
constexpr uint32_t kSlots = 36, kSlotSize = 36; // per-side slot records
constexpr uint32_t kSlotCode = 8;               // s8: row of the code table
constexpr uint32_t kSlotByte15 = 15;            // u8

// Rows of three signed bytes per slot code: two indices into the level table, then a result.
constexpr uint32_t kCodeTable = 0x0C17ADBE;
constexpr uint32_t kCodeResult = 2;
constexpr uint32_t kLevelTable = 0x0C17AD74;    // one byte per index

constexpr int32_t kRatingLow = -5, kRatingHigh = 30;
constexpr int32_t kStepLimit = 3;

// Signed halving that rounds toward zero, as the original computes it with addc and shar.
int32_t halve(int32_t value) { return (value + (value < 0 ? 1 : 0)) >> 1; }

}  // namespace

// player_update_side_rating @0C0ACE88: nothing (result 0) unless the side's team word +120 is non-zero and the other team's is
// not 1. Otherwise a step is formed: with the match record's +11 set it is 2 * ratio17 - ratio16 (both truncated)
// plus a bonus from the slots' bytes +15 (2 for a halved difference of 0, 1 for 1, -1 for 2, -2 above), averaged
// with the mean of the two scores; without it the step is 0. A step beyond +-3 is pulled back by 3 and decides the
// result (1 or 0 from the two level-table bytes of the side's code); within it the result is the code table's third
// byte. The side's rating moves by three times the step (on 8 bits), but not further out of -5..30 than it already
// is. Returns the result byte.
int32_t update_side_rating(uint32_t side, ContextPointer context) {
    // Six saved registers, pr and 36 bytes of locals.
    const GuestFrame frame(64);
    const uint32_t sideSlot = 4 * (side & 0xFF);
    const uint32_t teams = context.address + kContextTeams;
    if (load<uint32_t>(load<uint32_t>(teams + sideSlot) + kTeamWord120) == 0) return 0;
    const uint32_t otherSlot = 4 * (((side & 0xFF) + 1) & 1);
    if (load<uint32_t>(load<uint32_t>(teams + otherSlot) + kTeamWord120) == 1) return 0;

    const uint32_t matchRecord = load<uint32_t>(context.address + kContextMatchRecord);
    const uint32_t ownSlot = matchRecord + kSlots + kSlotSize * (side & 0xFF);
    const uint32_t code = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(ownSlot + kSlotCode)));
    const uint32_t codeRow = kCodeTable + 3 * (code & 0xFF);
    const uint8_t firstLevelIndex = static_cast<uint8_t>(load<int8_t>(codeRow));
    const uint8_t secondLevelIndex = static_cast<uint8_t>(load<int8_t>(codeRow + 1));
    const uint32_t otherRecord = matchRecord + kSlots + kSlotSize * (1 - (side & 0xFF));
    const uint8_t otherByte15 = load<uint8_t>(otherRecord + kSlotByte15);
    const uint8_t ownByte15 = load<uint8_t>(ownSlot + kSlotByte15);
    const uint32_t otherSide = 1 - side;

    uint8_t ratioTerm = static_cast<uint8_t>(op_ftrc(call_game<float>(kSlotRatio16, otherSide)));
    const uint32_t ratio17 = op_ftrc(
        call_game<float>(kSlotRatio17, static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(otherSide)))));

    const uint32_t ratingAddress = load<uint32_t>(context.address + kContextMatchRecord) + kRatings + sideSlot;
    const int32_t rating = static_cast<int8_t>(load<uint32_t>(ratingAddress));
    const int32_t low = rating >= kRatingLow ? kRatingLow : rating;
    const int32_t high = rating > kRatingHigh ? rating : kRatingHigh;

    const uint8_t firstLevel = load<uint8_t>(kLevelTable + firstLevelIndex);
    const uint8_t secondLevel = static_cast<uint8_t>(load<int8_t>(kLevelTable + secondLevelIndex));
    const bool firstAhead = static_cast<int32_t>(firstLevel) > static_cast<int32_t>(secondLevel);
    const int32_t aheadResult = firstAhead ? 1 : 0;
    const int32_t behindResult = firstAhead ? 0 : 1;

    uint32_t step = 0;
    if (load<int8_t>(load<uint32_t>(context.address + kContextMatchRecord) + kAdjustEnabled) != 0) {
        ratioTerm = static_cast<uint8_t>(2 * ratio17 - ratioTerm);
        const uint8_t halved = static_cast<uint8_t>(halve(2 * otherByte15 - ownByte15 + 1));
        int32_t bonus = 0;
        if (halved == 0) {
            bonus = 2;
        } else if (halved == 1) {
            bonus = 1;
        } else if (halved == 2) {
            bonus = -1;
        } else if (halved >= 3) {
            bonus = -2;
        }
        // The partial sum and the first score stay pushed across the score calls, as the original keeps them.
        const uint32_t partial = static_cast<uint32_t>(static_cast<int8_t>(ratioTerm) + bonus);
        const PushedWords keepPartial{partial};
        const uint32_t scoreA = call_game<uint32_t>(kScoreA);
        const PushedWords keepScore{scoreA};
        const uint32_t scoreB = call_game<uint32_t>(kScoreB);
        step = partial + static_cast<uint32_t>(halve(static_cast<int32_t>(scoreB + scoreA)));
    }

    int32_t result;
    if (!(static_cast<int8_t>(step) > -kStepLimit)) {
        step += kStepLimit;
        result = aheadResult;
    } else if (static_cast<int8_t>(step) >= kStepLimit) {
        step -= kStepLimit;
        result = behindResult;
    } else {
        result = load<int8_t>(kCodeTable + 3 * (code & 0xFF) + kCodeResult);
    }

    const int32_t moved = static_cast<int8_t>(3 * step) + rating;
    int32_t updated;
    if (low > high) {
        if (high > moved) {
            updated = high;
        } else if (low >= moved) {
            updated = moved;
        } else {
            updated = low;
        }
    } else if (low > moved) {
        updated = low;
    } else if (!(high >= moved)) {
        updated = high;
    } else {
        updated = moved;
    }
    store<int32_t>(load<uint32_t>(context.address + kContextMatchRecord) + kRatings + sideSlot, updated);
    return result & 0xFF;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0ACE88, player_update_side_rating, game::player::update_side_rating)
