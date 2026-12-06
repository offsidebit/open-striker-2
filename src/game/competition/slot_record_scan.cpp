// Whether any knockout cell from a given position on is decided: the scan over a competition record's cell tables
// (2-byte cells; the mark byte -2 means empty and 112 a placeholder team).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::competition {

// competition_slot_record_scan(record, cell, round, cursor): from match `cell` (cell 2 * `cell`) of round `round` (signed bytes) to the
// end of the bracket - round 0 has 16 cells at +12, round 1 8 at +44, round 2 4 at +60, round 3 the 2 third-place
// cells at +74 and round 4 2 at +68 - returns 1 when a cell's mark byte is neither -2 nor 112, else 0. With the
// third-place winner's cell (+78) still empty, the third-place match's cells at +74 and +76 are checked as well.
//
// A round outside 0..4 (a negative one;
// a round above 4 scans nothing) reads the byte at `cursor` - or at the last cell read - and keeps the cell count of
// the round before, which for the first round is the caller's r13, as the original's register was.
int32_t scan_open_cells(uint32_t record, uint32_t cell, uint32_t round, uint32_t cursor) {
    constexpr int32_t kLastRound = 4;
    constexpr int8_t kEmpty = -2, kPlaceholder = 112;
    constexpr uint32_t kTables[] = {12, 44, 60, 74, 68};
    constexpr int32_t kCellCounts[] = {16, 8, 4, 2, 2};
    constexpr uint32_t kThirdPlaceWinner = 78, kThirdPlaceFirst = 74, kThirdPlaceSecond = 76;
    int32_t decided = 0;
    const auto check = [&](int8_t mark) {
        if (mark != kEmpty && mark != kPlaceholder) decided = 1;
    };
    int32_t cellCount = static_cast<int32_t>(g_cpu.r[13]);
    cell += cell;
    if (static_cast<int8_t>(round) <= kLastRound) {
        for (;;) {
            const int32_t r = static_cast<int8_t>(round);
            if (r >= 0 && r <= kLastRound) {
                // The original splits the index into a 4-byte pair and a 2-byte half: (i / 2) * 4 + (i % 2) * 2.
                const int32_t i = static_cast<int8_t>(cell);
                cursor = record + kTables[r] + static_cast<uint32_t>(i / 2) * 4 + static_cast<uint32_t>(i % 2) * 2;
            }
            check(load<int8_t>(cursor));
            cell += 1;
            if (r >= 0 && r <= kLastRound) cellCount = kCellCounts[r];
            if (static_cast<int8_t>(cell) >= cellCount) {
                round += 1;
                cell = 0;
            }
            if (static_cast<int8_t>(round) > kLastRound) break;
            loop_back_edge(0x0C088012);
        }
    }
    if (load<int8_t>(record + kThirdPlaceWinner) == kEmpty) {
        check(load<int8_t>(record + kThirdPlaceFirst));
        check(load<int8_t>(record + kThirdPlaceSecond));
    }
    return decided;
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C087FEE, competition_slot_record_scan, game::competition::scan_open_cells)
