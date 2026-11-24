// Moving a knockout competition on by one match. The slot record (slot_pairs.cpp) names the match being played by
// its index in the round (+0) and the round (+3); its pair tables hold the teams of each round as 2-byte cells
// {mark, team code}, two cells to a match. A finished match's winner takes the cell of its match in the next round's
// table - the cell of index `match` there, since two matches feed one entry - and a semi-final's loser goes on to the
// third-place match.
#include "abi.h"
#include "guest.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kReadPairs = 0x0C086AE4;  // competition_read_slot_pairs(record, first, second, fallbackSecond)

// The slot record.
constexpr uint32_t kMatch = 0, kRound = 3;
constexpr int32_t kFirstRound = 0, kQuarterFinals = 1, kSemiFinals = 2, kThirdPlace = 3, kFinal = 4;
constexpr uint32_t kQuarterFinalCells = 44, kSemiFinalCells = 60, kFinalCells = 68;
constexpr uint32_t kThirdPlaceCells = 74;  // the semi-finals' losers
constexpr uint32_t kChampion = 72, kThirdPlaceWinner = 78;
constexpr uint32_t kCellBytes = 2, kEntryBytes = 4, kTeamCode = 1;
constexpr int32_t kLastRoundBeforeFinal = 3;

// Two-byte pairs in the frame: the match's first pair at +4, its second at +6 (as competition_read_slot_pairs
// copies them); the result byte at +0.
constexpr uint32_t kFrameBytes = 20;  // r13, r12, the return address and 8 bytes
constexpr uint32_t kResult = 0, kPairs = 4;

int32_t s8(uint32_t address) { return load<int8_t>(address); }

// The cell of team `index` in a table of two-cell entries, computed as the original does: entry index / 2, cell
// index % 2 (C division, so a negative index addresses the cells before the table).
uint32_t next_round_cell(uint32_t record, uint32_t table, int32_t index) {
    return record + table + kEntryBytes * static_cast<uint32_t>(index / 2) +
           kCellBytes * static_cast<uint32_t>(index % 2);
}

// The pair `which` of the frame (0 = the match's first team, 1 = its second; -1 and -2 read the frame bytes before
// them, as the original would for such a result).
uint32_t frame_pair(const GuestFrame& frame, int32_t which) {
    return frame[kPairs] + kCellBytes * static_cast<uint32_t>(which);
}

void copy_cell(uint32_t destination, uint32_t source) {
    store<int8_t>(destination, load<int8_t>(source));
    store<int8_t>(destination + kTeamCode, load<int8_t>(source + kTeamCode));
}

}  // namespace

// competition_store_match_winner @0C086BE2(record, result, _, fallbackSecond): reads the teams of the record's match
// (competition_read_slot_pairs, which gets the caller's fourth argument) and copies the cell of the winner - the
// first team for result 0, the second for result 1 - to where the round sends it: the next round's table for the
// first round (+44), the quarter-finals (+60) and the semi-finals (+68, whose loser - the other team, (result + 1) %
// 2 - also goes to the third-place cells at +74), the third-place winner's cell (+78) for round 3 and the champion's
// (+72) for the final. Any other round writes the cell over the record's own first two bytes.
void store_match_winner(uint32_t record, uint32_t result, uint32_t /*unused*/, uint32_t fallbackSecond) {
    const GuestFrame frame(kFrameBytes);
    store<uint8_t>(frame[kResult], static_cast<uint8_t>(result));
    call_game(kReadPairs, record, frame_pair(frame, 0), frame_pair(frame, 1), fallbackSecond);

    uint32_t destination = record;  // what competition_read_slot_pairs leaves in r4 for a round without a table
    switch (s8(record + kRound)) {
        case kFirstRound: destination = next_round_cell(record, kQuarterFinalCells, s8(record + kMatch)); break;
        case kQuarterFinals: destination = next_round_cell(record, kSemiFinalCells, s8(record + kMatch)); break;
        case kSemiFinals: {
            const int32_t match = s8(record + kMatch);
            destination = next_round_cell(record, kFinalCells, match);
            const uint32_t loser = frame_pair(frame, (s8(frame[kResult]) + 1) % 2);
            store<int8_t>(record + kThirdPlaceCells + kCellBytes * static_cast<uint32_t>(match), load<int8_t>(loser));
            // The original reads the match index again for the team code.
            const uint32_t thirdPlaceCell =
                record + kThirdPlaceCells + kCellBytes * static_cast<uint32_t>(s8(record + kMatch));
            store<int8_t>(thirdPlaceCell + kTeamCode, load<int8_t>(loser + kTeamCode));
            break;
        }
        case kThirdPlace: destination = record + kThirdPlaceWinner; break;
        case kFinal: destination = record + kChampion; break;
        default: break;
    }
    copy_cell(destination, frame_pair(frame, s8(frame[kResult])));
}

// competition_advance_match @0C086CFA(record): the next match - the match index (+0) counts up, and after the
// round's last match (8 >> round matches: 1 << (3 - round), at least one) it goes back to 0 and the round (+3)
// counts up.
void advance_match(uint32_t record) {
    store<int8_t>(record + kMatch, static_cast<int8_t>(s8(record + kMatch) + 1));
    int32_t doublings = static_cast<int8_t>(kLastRoundBeforeFinal - s8(record + kRound));
    if (doublings < 0) doublings = 0;
    const int32_t matches = static_cast<int32_t>(1u << (doublings & 31));  // shad: the shift count's low 5 bits
    if (s8(record + kMatch) >= matches) {
        store<int8_t>(record + kMatch, 0);
        store<int8_t>(record + kRound, static_cast<int8_t>(s8(record + kRound) + 1));
    }
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C086BE2, competition_store_match_winner, game::competition::store_match_winner)
VS2_GAME_FUNCTION(0x0C086CFA, competition_advance_match, game::competition::advance_match)
