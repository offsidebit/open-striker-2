// The draw of a knockout bracket: the teams' cells (two bytes each, a mark and a team code) are shuffled and laid
// out in the slot record's pair tables (see slot_pairs.cpp): +12 the first round (eight entries of two cells),
// +44 the quarter-finals (four entries), +60 the semi-finals (two entries). The record's round bytes +3 and +4 say
// where the bracket starts.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kRandSeed = 0x0C0275C0;   // rand_seed(seed)
constexpr uint32_t kRandNext = 0x0C027580;   // rand_next() -> 15-bit value

constexpr uint32_t kMatchState = 52, kStateSeed = 44;   // context word, then the seed word of the match state
constexpr uint32_t kCellBytes = 2;
constexpr uint32_t kEntryBytes = 4;          // two cells
constexpr uint32_t kFirstRound = 12, kQuarterFinals = 44, kSemiFinals = 60;
constexpr uint32_t kStartRound = 3, kShownRound = 4;
constexpr int8_t kStartQuarterFinals = 1, kStartSemiFinals = 2;
constexpr int32_t kFourTeams = 4, kEightTeams = 8, kAllCells = 16;
constexpr uint32_t kFrameBytes = 28;         // r8..r13 and the return address

uint32_t cell(uint32_t cells, int32_t index) { return cells + kCellBytes * static_cast<uint32_t>(index); }

// Cell `slot` (0 or 1) of entry `entry` of the pair table at `table`.
uint32_t slot_of(uint32_t record, uint32_t table, int32_t entry, int32_t slot) {
    return record + table + kEntryBytes * static_cast<uint32_t>(entry) + kCellBytes * static_cast<uint32_t>(slot);
}

void copy_cell(uint32_t destination, uint32_t source) {
    store<int8_t>(destination, load<int8_t>(source));
    store<int8_t>(destination + 1, load<int8_t>(source + 1));
}

}  // namespace

// bracket_draw @0C0868B6(record, cells, count): seeds the random generator from the match state and swaps each of
// the first `count` cells with a random one of them, then fills the bracket:
//   * four teams: the first round gets, for each group g, the cells 4k + g in its entries 2g and 2g + 1; the
//     quarter-finals pair cell g with cell g + 4; the semi-finals hold cells 0..3; the bracket starts at the
//     semi-finals;
//   * eight teams: the first round pairs cell g with cell g + 8 (g = 0..7); the quarter-finals hold cells 0..7; the
//     bracket starts at the quarter-finals;
//   * any other count: the first round holds the 16 cells in order and the round bytes stay as they are.
void draw_bracket(uint32_t record, uint32_t cells, int32_t count, ContextPointer context) {
    const GuestFrame frame(kFrameBytes);
    call_game(kRandSeed, load<uint32_t>(load<uint32_t>(context.address + kMatchState) + kStateSeed));
    for (int32_t index = 0; index < count; ++index) {
        const int32_t offset = game_mod(static_cast<int32_t>(call_game<uint32_t>(kRandNext)), count);
        const int32_t other = game_mod(index + offset, count);
        // The swap reads and writes in the original's order (it also leaves a cell swapped with itself unchanged).
        const uint32_t a = cell(cells, index), b = cell(cells, other);
        const int8_t aSecond = load<int8_t>(a + 1);
        const int8_t aFirst = load<int8_t>(a);
        store<int8_t>(a, load<int8_t>(b));
        store<int8_t>(a + 1, load<int8_t>(b + 1));
        store<int8_t>(b, aFirst);
        store<int8_t>(b + 1, aSecond);
    }

    int8_t startRound;
    if (count == kFourTeams) {
        for (int32_t group = 0; group < kFourTeams; ++group) {
            for (int32_t k = 0; k < 4; ++k) {
                copy_cell(slot_of(record, kFirstRound, 2 * group + k / 2, k % 2), cell(cells, 4 * k + group));
            }
            for (int32_t k = 0; k < 2; ++k) {
                copy_cell(slot_of(record, kQuarterFinals, group, k), cell(cells, group + 4 * k));
            }
            copy_cell(slot_of(record, kSemiFinals, group / 2, group % 2), cell(cells, group));
        }
        startRound = kStartSemiFinals;
    } else if (count == kEightTeams) {
        for (int32_t team = 0; team < kEightTeams; ++team) {
            for (int32_t k = 0; k < 2; ++k) {
                copy_cell(slot_of(record, kFirstRound, team, k), cell(cells, team + kEightTeams * k));
            }
            copy_cell(slot_of(record, kQuarterFinals, team / 2, team % 2), cell(cells, team));
        }
        startRound = kStartQuarterFinals;
    } else {
        for (int32_t index = 0; index < kAllCells; ++index) {
            copy_cell(slot_of(record, kFirstRound, index / 2, index % 2), cell(cells, index));
        }
        return;
    }
    store<int8_t>(record + kStartRound, startRound);
    store<int8_t>(record + kShownRound, load<int8_t>(record + kStartRound));
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C0868B6, bracket_draw, game::competition::draw_bracket)