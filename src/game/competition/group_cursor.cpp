// The group-stage cursor of the group record (Group in records.h; layout in group_stage.cpp): while both teams of
// the next match carry the mark 'p', the match is simulated and the cursor advances - match 0..1, then group 0..7,
// then round. The cursor is not bounded by this code, so the cells and the result it selects are reached by address.
#include <cstddef>

#include "abi.h"
#include "competition/functions.h"
#include "competition/records.h"
#include "guest.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kMatchPairs = 0x0C192D14;     // s8 pairs {first, second} per (round, match)

constexpr uint8_t kMark = 'p';
constexpr int32_t kLastMatch = 1;
constexpr int32_t kLastGroup = 7;

}  // namespace

// Returns 1 when a team of the cursor's match is not marked (nothing done); otherwise simulates the match into the
// group's results, advances the cursor and returns 0.
int32_t advance_group_cursor(uint32_t record) {
    Group& groups = in_game_memory<Group>(record);
    const int32_t group = groups.group;
    const int32_t round = groups.matchday;
    const int32_t match = groups.matchCursor;
    const uint32_t entry = kMatchPairs + static_cast<uint32_t>(2 * (2 * round + match));
    const int32_t first = load<int8_t>(entry) + 4 * group;
    const int32_t second = 4 * group + load<int8_t>(entry + 1);
    const uint32_t firstCell = record + offsetof(Group, cells) + static_cast<uint32_t>(2 * first);
    const uint32_t secondCell = record + offsetof(Group, cells) + static_cast<uint32_t>(2 * second);
    if (load<int8_t>(firstCell) != kMark || load<int8_t>(secondCell) != kMark) return 1;

    const int32_t matchIndex = 2 * round + match;
    const uint32_t target =
        record + offsetof(Group, results) + static_cast<uint32_t>(18 * group + 3 * matchIndex);
    MatchResult secondResult = {};   // not kept
    call::group_simulate_match(static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(firstCell + 1))),
                    static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(secondCell + 1))), guest_ref<MatchResult>(target),
                    secondResult);

    groups.matchCursor = static_cast<int8_t>(groups.matchCursor + 1);
    if (groups.matchCursor > kLastMatch) {
        groups.matchCursor = 0;
        groups.group = static_cast<int8_t>(groups.group + 1);
        if (groups.group > kLastGroup) {
            groups.group = 0;
            groups.matchday = static_cast<int8_t>(groups.matchday + 1);
        }
    }
    return 0;
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C08AD80, group_advance_cursor, game::competition::advance_group_cursor)
