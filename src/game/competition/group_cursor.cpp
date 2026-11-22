// The group-stage cursor of the competition record (layout in group_stage.cpp): while both teams of the next match
// carry the mark 'p', the match is simulated and the cursor advances - match 0..1, then group 0..7, then round.
#include "abi.h"
#include "guest.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kMatchPairs = 0x0C192D14;     // s8 pairs {first, second} per (round, match)
constexpr uint32_t kSimulateMatch = 0x0C085368;   // group_simulate_match(first, second, results, scratch)

constexpr uint32_t kCursorGroup = 0;   // s8: group whose match is next
constexpr uint32_t kCursorRound = 1;   // s8
constexpr uint32_t kCursorMatch = 2;   // s8: match within the round
constexpr uint32_t kCells = 15;        // 2-byte cells {mark, team code}, four per group
constexpr uint32_t kResults = 111;     // 18 bytes per group: a 3-byte result for each of its six matches
constexpr uint8_t kMark = 'p';
constexpr int32_t kLastMatch = 1;
constexpr int32_t kLastGroup = 7;

}  // namespace

// Returns 1 when a team of the cursor's match is not marked (nothing done); otherwise simulates the match into the
// group's results, advances the cursor and returns 0.
int32_t advance_group_cursor(uint32_t record) {
    GuestFrame frame(24);  // three saved registers, the return address and two local words
    const int32_t group = load<int8_t>(record + kCursorGroup);
    const int32_t round = load<int8_t>(record + kCursorRound);
    const int32_t match = load<int8_t>(record + kCursorMatch);
    const uint32_t entry = kMatchPairs + static_cast<uint32_t>(2 * (2 * round + match));
    const int32_t first = load<int8_t>(entry) + 4 * group;
    const int32_t second = 4 * group + load<int8_t>(entry + 1);
    const uint32_t firstCell = record + kCells + static_cast<uint32_t>(2 * first);
    const uint32_t secondCell = record + kCells + static_cast<uint32_t>(2 * second);
    if (load<int8_t>(firstCell) != kMark || load<int8_t>(secondCell) != kMark) return 1;

    const int32_t matchIndex = 2 * round + match;
    const uint32_t target = record + kResults + static_cast<uint32_t>(18 * group + 3 * matchIndex);
    store<uint32_t>(frame[0], record + kCells);
    call_game<void>(kSimulateMatch, static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(firstCell + 1))),
                    static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(secondCell + 1))), target, frame[4]);

    store<int8_t>(record + kCursorMatch, static_cast<int8_t>(load<int8_t>(record + kCursorMatch) + 1));
    if (load<int8_t>(record + kCursorMatch) > kLastMatch) {
        store<int8_t>(record + kCursorMatch, 0);
        store<int8_t>(record + kCursorGroup, static_cast<int8_t>(load<int8_t>(record + kCursorGroup) + 1));
        if (load<int8_t>(record + kCursorGroup) > kLastGroup) {
            store<int8_t>(record + kCursorGroup, 0);
            store<int8_t>(record + kCursorRound, static_cast<int8_t>(load<int8_t>(record + kCursorRound) + 1));
        }
    }
    return 0;
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C08AD80, group_advance_cursor, game::competition::advance_group_cursor)