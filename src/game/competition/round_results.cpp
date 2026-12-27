// Moving a knockout competition on by one match. The slot record (slot_pairs.cpp) names the match being played by
// its index in the round (+0) and the round (+3); its pair tables hold the teams of each round as 2-byte cells
// {mark, team code}, two cells to a match. A finished match's winner takes the cell of its match in the next round's
// table - the cell of index `match` there, since two matches feed one entry - and a semi-final's loser goes on to the
// third-place match.
#include <cstddef>

#include "abi.h"
#include "competition/functions.h"
#include "competition/records.h"
#include "guest.h"

namespace vs2::game::competition {
namespace {

// The rounds, and the slot record's tables of cells: a match index out of range takes a cell past a table, so cells
// are addressed.
constexpr int32_t kFirstRound = 0, kQuarterFinals = 1, kSemiFinals = 2, kThirdPlace = 3, kFinal = 4;
constexpr uint32_t kQuarterFinalCells = offsetof(Knockout, quarterFinals);
constexpr uint32_t kSemiFinalCells = offsetof(Knockout, semiFinals), kFinalCells = offsetof(Knockout, final);
constexpr uint32_t kThirdPlaceCells = offsetof(Knockout, thirdPlaceMatch);  // the semi-finals' losers
constexpr uint32_t kCellBytes = 2, kEntryBytes = 4, kTeamCode = offsetof(TeamCell, team);
constexpr int32_t kLastRoundBeforeFinal = 3;

// The cell of team `index` in a table of two-cell entries, computed as the original does: entry index / 2, cell
// index % 2 (C division, so a negative index addresses the cells before the table).
uint32_t next_round_cell(uint32_t record, uint32_t table, int32_t index) {
    return record + table + kEntryBytes * static_cast<uint32_t>(index / 2) +
           kCellBytes * static_cast<uint32_t>(index % 2);
}

void store_cell(uint32_t destination, TeamCell cell) {
    store<int8_t>(destination, cell.mark);
    store<int8_t>(destination + kTeamCode, cell.team);
}

}  // namespace

// competition_store_match_winner @0C086BE2(record, result): reads the teams of the record's match
// (competition_read_slot_pairs) and copies the cell of the winner - the
// first team for result 0, the second for result 1 - to where the round sends it: the next round's table for the
// first round (+44), the quarter-finals (+60) and the semi-finals (+68, whose loser - the other team, (result + 1) %
// 2 - also goes to the third-place cells at +74), the third-place winner's cell (+78) for round 3 and the champion's
// (+72) for the final. Any other round writes the cell over the record's own first two bytes.
void store_match_winner(uint32_t record, uint32_t result) {
    TeamCell first, second;
    call::competition_read_slot_pairs(record, first, second);
    const bool firstWon = static_cast<uint8_t>(result) == 0;
    const TeamCell winner = firstWon ? first : second, loser = firstWon ? second : first;

    const Knockout& bracket = in_game_memory<Knockout>(record);
    uint32_t destination = record;
    switch (bracket.roundPlayed) {
        case kFirstRound: destination = next_round_cell(record, kQuarterFinalCells, bracket.matchPlayed); break;
        case kQuarterFinals: destination = next_round_cell(record, kSemiFinalCells, bracket.matchPlayed); break;
        case kSemiFinals: {
            const int32_t match = bracket.matchPlayed;
            destination = next_round_cell(record, kFinalCells, match);
            store_cell(record + kThirdPlaceCells + kCellBytes * static_cast<uint32_t>(match), loser);
            break;
        }
        case kThirdPlace: destination = record + offsetof(Knockout, thirdPlace); break;
        case kFinal: destination = record + offsetof(Knockout, champion); break;
        default: break;
    }
    store_cell(destination, winner);
}

// competition_advance_match @0C086CFA(record): the next match - the match index (+0) counts up, and after the
// round's last match (8 >> round matches: 1 << (3 - round), at least one) it goes back to 0 and the round (+3)
// counts up.
void advance_match(uint32_t record) {
    Knockout& bracket = in_game_memory<Knockout>(record);
    bracket.matchPlayed = static_cast<int8_t>(bracket.matchPlayed + 1);
    int32_t doublings = static_cast<int8_t>(kLastRoundBeforeFinal - bracket.roundPlayed);
    if (doublings < 0) doublings = 0;
    const int32_t matches = static_cast<int32_t>(1u << (doublings & 31));  // shad: the shift count's low 5 bits
    if (bracket.matchPlayed >= matches) {
        bracket.matchPlayed = 0;
        bracket.roundPlayed = static_cast<int8_t>(bracket.roundPlayed + 1);
    }
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C086BE2, competition_store_match_winner, game::competition::store_match_winner)
VS2_GAME_FUNCTION(0x0C086CFA, competition_advance_match, game::competition::advance_match)
