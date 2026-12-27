// Whether any knockout cell from a given position on is decided: the scan over a competition record's cell tables
// (2-byte cells; the mark byte -2 means empty and 112 a placeholder team).
#include <cstddef>
#include <cstdint>

#include "abi.h"
#include "competition/records.h"
#include "guest.h"

namespace vs2::game::competition {

// competition_slot_record_scan(record, cell, round): from match `cell` (cell 2 * `cell`) of round `round` (signed
// bytes) to the
// end of the bracket - round 0 has 16 cells at +12, round 1 8 at +44, round 2 4 at +60, round 3 the 2 third-place
// cells at +74 and round 4 2 at +68 - returns 1 when a cell's mark byte is neither -2 nor 112, else 0. With the
// third-place winner's cell (+78) still empty, the third-place match's cells at +74 and +76 are checked as well.
// A round above 4 scans nothing; no round is negative.
int32_t scan_open_cells(uint32_t record, uint32_t cell, uint32_t round) {
    constexpr int32_t kLastRound = 4;
    constexpr int8_t kEmpty = -2, kPlaceholder = 112;
    constexpr uint32_t kTables[] = {offsetof(Knockout, firstRound), offsetof(Knockout, quarterFinals),
                                    offsetof(Knockout, semiFinals), offsetof(Knockout, thirdPlaceMatch),
                                    offsetof(Knockout, final)};
    constexpr int32_t kCellCounts[] = {16, 8, 4, 2, 2};
    int32_t decided = 0;
    const auto check = [&](int8_t mark) {
        if (mark != kEmpty && mark != kPlaceholder) decided = 1;
    };
    cell += cell;
    if (static_cast<int8_t>(round) <= kLastRound) {
        for (;;) {
            const int32_t r = static_cast<int8_t>(round);
            // The original splits the index into a 4-byte pair and a 2-byte half: (i / 2) * 4 + (i % 2) * 2.
            const int32_t i = static_cast<int8_t>(cell);
            check(load<int8_t>(record + kTables[r] + static_cast<uint32_t>(i / 2) * 4 +
                               static_cast<uint32_t>(i % 2) * 2));
            cell += 1;
            if (static_cast<int8_t>(cell) >= kCellCounts[r]) {
                round += 1;
                cell = 0;
            }
            if (static_cast<int8_t>(round) > kLastRound) break;
        }
    }
    const Knockout& bracket = in_game_memory<Knockout>(record);
    if (bracket.thirdPlace.mark == kEmpty) {
        check(bracket.thirdPlaceMatch[0].mark);
        check(bracket.thirdPlaceMatch[1].mark);
    }
    return decided;
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C087FEE, competition_slot_record_scan, game::competition::scan_open_cells)
