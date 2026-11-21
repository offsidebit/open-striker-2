// The zone codes around a player's current cell, collected into a team record.
//
// The team record holds a small grid of cells: rows of signed byte codes reached through row pointers (+476), and
// per-cell tables giving each cell's row and column (+515, +504). A code below 58 stands for one zone value (looked up
// in +387), a code 58..63 for a list of four codes (pointers at +452), and a code of 64 or more for "whatever the
// neighbouring cells hold". The result is up to eight groups of four zone values at +526 (-2 = empty). The meaning of
// the zones is not established; the names below only describe the data layout.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr int8_t kEmpty = -2;
constexpr uint32_t kGridTables = 0x0C13B1E0;  // pointers to byte tables mapping a position code to a cell code

// Team record fields.
constexpr uint32_t kGridSelector = 284;  // s8: index into kGridTables
constexpr uint32_t kZoneValues = 387;    // s8 per code - 47
constexpr uint32_t kCurrentCode = 448;   // word: the player's position code
constexpr uint32_t kCodeLists = 452;     // six pointers (codes 58..63) to four-byte code lists
constexpr uint32_t kRowPointers = 476;   // pointers to rows of codes, indexed by row
constexpr uint32_t kCellColumn = 504;    // s8 per cell
constexpr uint32_t kCellRow = 515;       // s8 per cell
constexpr uint32_t kGroups = 526;        // eight groups of four s8 zone values
constexpr uint32_t kGroupsEnd = 558;     // s8, set to kEmpty as well
constexpr uint32_t kGroupSize = 4;

constexpr int32_t kFirstCode = 47;       // codes are stored offset by this
constexpr int32_t kFirstListCode = 58;   // 58..63: lists
constexpr int32_t kFirstSpreadCode = 64; // 64 and up: the neighbours' codes

// The player-side record (+0xD00 of the player) and its position code.
constexpr uint32_t kPlayerRecord = 0xD00;
constexpr uint32_t kRecordPosition = 17;  // s8
constexpr int8_t kNoPosition = 23;

int8_t zone_value(uint32_t team, int32_t code) {
    return load<int8_t>(team + kZoneValues + static_cast<uint32_t>(code - kFirstCode));
}

void clear_group(uint32_t group) {
    for (uint32_t i = 0; i < kGroupSize; ++i) store<int8_t>(group + i, kEmpty);
}

}  // namespace

// Fills the team's eight zone groups for the cells around the player's current cell (the 3 x 3 block without the
// cell itself, in row-major order; each visited neighbour takes the next group). A neighbour whose code expands to
// "its own neighbours" collects up to four values from the 3 x 3 block around it, skipping codes of 58 and up and the
// player's own cell; once four are found, later ones overwrite the fourth. Without a position (record code 23 or a
// cleared/empty cell) all groups are cleared.
void team_collect_neighbour_zones(uint32_t team, uint32_t player) {
    const uint32_t record = load<uint32_t>(player + kPlayerRecord);
    store<int8_t>(team + kGroupsEnd, kEmpty);
    if (load<int8_t>(record + kRecordPosition) == kNoPosition) return;

    const int32_t selector = load<int8_t>(team + kGridSelector);
    const uint32_t grid = load<uint32_t>(kGridTables + 4 * static_cast<uint32_t>(selector));
    store<int32_t>(team + kCurrentCode, load<int8_t>(record + kRecordPosition));
    const uint32_t code = load<uint32_t>(team + kCurrentCode);
    if (code == 0 || load<int8_t>(grid + code) == kEmpty) {
        uint32_t group = team + kGroups;
        do {
            clear_group(group);
            group += kGroupSize;
        } while (group < team + kGroupsEnd);
        return;
    }

    const int32_t cell = load<int8_t>(grid + load<uint32_t>(team + kCurrentCode)) - kFirstCode;
    const int32_t column = load<int8_t>(team + kCellColumn + static_cast<uint32_t>(cell));
    const int32_t row = load<int8_t>(team + kCellRow + static_cast<uint32_t>(cell));
    const auto row_codes = [team](int32_t r) {
        return load<uint32_t>(team + kRowPointers + 4 * static_cast<uint32_t>(r));
    };

    int32_t groupIndex = 0;
    for (int32_t r = row - 1; r <= row + 1; ++r) {
        const uint32_t codes = row_codes(r);
        for (int32_t c = column - 1; c <= column + 1; ++c) {
            if (r == row && c == column) continue;
            const uint32_t group = team + kGroups + 4 * static_cast<uint32_t>(groupIndex);
            clear_group(group);
            const int32_t neighbour = load<int8_t>(codes + static_cast<uint32_t>(c));
            if (neighbour < kFirstListCode) {
                store<int8_t>(group, zone_value(team, neighbour));
            } else if (neighbour < kFirstSpreadCode) {
                // A list of four codes; empty entries and the player's own cell are skipped.
                const uint32_t listIndex = static_cast<uint32_t>(neighbour - kFirstListCode);
                uint32_t entry = load<uint32_t>(team + kCodeLists + 4 * listIndex);
                const uint32_t end = entry + 4;
                int32_t count = 0;
                do {
                    const int32_t listed = load<int8_t>(entry);
                    ++entry;
                    if (listed != kEmpty && listed - kFirstCode != cell) {
                        store<int8_t>(group + static_cast<uint32_t>(count), zone_value(team, listed));
                        ++count;
                    }
                } while (entry < end);
            } else {
                int32_t count = 0;
                for (int32_t r2 = r - 1; r2 <= r + 1; ++r2) {
                    const uint32_t codes2 = row_codes(r2);
                    for (int32_t c2 = c - 1; c2 <= c + 1; ++c2) {
                        if (r2 == r && c2 == c) continue;
                        const int32_t around = load<int8_t>(codes2 + static_cast<uint32_t>(c2));
                        if (around >= kFirstListCode || around - kFirstCode == cell) continue;
                        store<int8_t>(group + static_cast<uint32_t>(count), zone_value(team, around));
                        ++count;
                        if (count == static_cast<int32_t>(kGroupSize)) count = kGroupSize - 1;
                    }
                }
            }
            ++groupIndex;
        }
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0FED10, team_collect_neighbour_zones, game::player::team_collect_neighbour_zones)
