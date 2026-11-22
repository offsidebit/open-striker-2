// The player's speed tables: four arrays of 11 floats, indexed by the action index, that player_set_speed and
// player_step_axis scale by the team's +0x34 - B0 (+0x118) and A0 (+0x144) for mode 0, B1 (+0x170) and A1 (+0x19C)
// otherwise. They are filled from rows of signed-byte tables in the game data.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kHoldZ =
    0x0C0E5108;  // player_count_offset(player body) -> float: second coordinate of its hold point

constexpr uint32_t kSpeedB0 = 0x118, kSpeedA0 = 0x144, kSpeedB1 = 0x170, kSpeedA1 = 0x19C;
constexpr int32_t kSpeedEntries = 11;

// Rows 0..23 come from four tables of 24 rows, rows 24 and up from four tables of 23 rows; every row is 11 bytes.
constexpr uint32_t kLowerTables = 0x0C13B450, kLowerTableBytes = 24 * kSpeedEntries;
constexpr uint32_t kUpperTables = 0x0C13B870, kUpperTableBytes = 23 * kSpeedEntries;
constexpr int32_t kUpperFirstRow = 24;

constexpr uint32_t kTeamScale = 0x34;  // float of the team record

}  // namespace

// player_load_speed_tables @0C0C93E4: fills speed tables of `player` from row `row` (a byte): `which` (a byte) 0
// fills B0 and B1, 1 fills A0 and A1, 2 all four; any other value fills none.
//
// Row 23 is special: B0 and B1 take row 8, and A0 and A1 hold one value throughout, the team's scale times the hold
// point's second coordinate (computed for every `which`). Of the four source tables of a row, the first two go to B0
// and B1 and the third and fourth to A0 and A1 - except that a row below 24 filling only the A tables swaps them (A0
// from the fourth, A1 from the third).
void player_load_speed_tables(uint32_t player, uint32_t whichArgument, uint32_t rowArgument, ContextPointer context) {
    constexpr uint32_t kSavedBytes = 36;  // six registers, fr12, pr and macl
    constexpr int8_t kFillB = 0, kFillA = 1, kFillAll = 2;
    constexpr int8_t kRowTeamScaled = 23, kRowOfTeamScaled = 8;

    const SavedMacl savedMacl;  // the original keeps its multiplications' and its callee's MACL from its caller
    const GuestFrame frame(kSavedBytes);
    const int8_t which = static_cast<int8_t>(whichArgument);
    const int8_t row = static_cast<int8_t>(rowArgument);

    const auto entry = [&](uint32_t table, int32_t index) { return player + table + 4 * static_cast<uint32_t>(index); };
    const auto source = [](uint32_t rowBase, int32_t index) {
        return static_cast<float>(load<int8_t>(rowBase + static_cast<uint32_t>(index)));
    };

    const bool known = which == kFillB || which == kFillA || which == kFillAll;
    if (row == kRowTeamScaled) {
        const uint32_t team = MatchContext(context).team(load<int8_t>(player + kPlayerTeamIndex));
        const float scale = load<float>(team + kTeamScale);
        const float speed = scale * call_game<float>(kHoldZ, load<uint32_t>(player));
        if (!known) return;
        const uint32_t rowB = kLowerTables + kRowOfTeamScaled * kSpeedEntries;
        for (int32_t i = 0; i < kSpeedEntries; ++i) {
            if (which == kFillB) {
                const float value = source(rowB, i);
                store<float>(entry(kSpeedB0, i), value);
                store<float>(entry(kSpeedB1, i), value);
            } else if (which == kFillA) {
                store<float>(entry(kSpeedA0, i), speed);
                store<float>(entry(kSpeedA1, i), speed);
            } else {
                const float value = source(rowB, i);
                store<float>(entry(kSpeedB0, i), value);
                store<float>(entry(kSpeedB1, i), value);
                store<float>(entry(kSpeedA1, i), speed);
                store<float>(entry(kSpeedA0, i), speed);
            }
        }
        return;
    }

    if (!known) return;
    const bool lower = row < kUpperFirstRow;
    const int32_t index = lower ? row : static_cast<int8_t>(row - kUpperFirstRow);
    const uint32_t tables = lower ? kLowerTables : kUpperTables;
    const uint32_t tableBytes = lower ? kLowerTableBytes : kUpperTableBytes;
    const uint32_t rowOffset = static_cast<uint32_t>(kSpeedEntries * index);
    const auto row_of = [&](uint32_t table) { return tables + table * tableBytes + rowOffset; };
    const uint32_t row0 = row_of(0), row1 = row_of(1), row2 = row_of(2), row3 = row_of(3);

    for (int32_t i = 0; i < kSpeedEntries; ++i) {
        if (which == kFillB) {
            store<float>(entry(kSpeedB0, i), source(row0, i));
            store<float>(entry(kSpeedB1, i), source(row1, i));
        } else if (which == kFillA) {
            if (lower) {
                store<float>(entry(kSpeedA0, i), source(row3, i));
                store<float>(entry(kSpeedA1, i), source(row2, i));
            } else {
                store<float>(entry(kSpeedA0, i), source(row2, i));
                store<float>(entry(kSpeedA1, i), source(row3, i));
            }
        } else {
            store<float>(entry(kSpeedB0, i), source(row0, i));
            store<float>(entry(kSpeedB1, i), source(row1, i));
            if (lower) {
                store<float>(entry(kSpeedA1, i), source(row3, i));
                store<float>(entry(kSpeedA0, i), source(row2, i));
            } else {
                store<float>(entry(kSpeedA0, i), source(row2, i));
                store<float>(entry(kSpeedA1, i), source(row3, i));
            }
        }
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0C93E4, player_load_speed_tables, game::player::player_load_speed_tables)
