// The player a team fields in each formation slot.
//
// Every team (the signed byte +2 of the team record) has a row of player indices per slot in the table at
// 0C13B3B8. A team can also field an alternative line-up: when the team record's line-up byte (+284) equals the
// team's entry in the three-byte team table at 0C17ADBE (its second byte), some of its player indices trade places.
// The original spells each team's trades out as a jump table over 38 teams with compare chains; here they are data.
// Team 37 trades only while its side's flag word (0C2C023C, indexed by the record's first byte) is zero.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSlotPlayerRows = 0x0C13B3B8;  // pointer per team: one signed player index per slot
constexpr uint32_t kTeamTable = 0x0C17ADBE;       // three bytes per team
constexpr uint32_t kTeamTableLineup = 1;          // u8: the line-up value that selects the alternative line-up
constexpr uint32_t kSideFlags = 0x0C2C023C;       // word per side

// Team record.
constexpr uint32_t kTeamSide = 0;      // s8: index into kSideFlags
constexpr uint32_t kTeamId = 2;        // s8
constexpr uint32_t kTeamLineup = 284;  // s8

constexpr int32_t kTeamCount = 38;
constexpr int32_t kSideFlagTeam = 37;  // the one team whose trades depend on its side's flag

struct IndexTrade {
    int8_t from, to;
};
struct LineupTrades {
    int8_t count;
    IndexTrade trades[5];
};

// Per team: the player indices of the regular line-up and the index each one is replaced by.
constexpr LineupTrades kAlternativeLineups[kTeamCount] = {
    {2, {{1, 6}, {6, 1}}},                                 // team 0
    {0, {}},                                               // team 1
    {0, {}},                                               // team 2
    {2, {{8, 9}, {9, 8}}},                                 // team 3
    {2, {{8, 9}, {9, 8}}},                                 // team 4
    {0, {}},                                               // team 5
    {5, {{2, 4}, {4, 6}, {6, 10}, {9, 2}, {10, 9}}},       // team 6
    {4, {{3, 9}, {8, 10}, {9, 8}, {10, 3}}},               // team 7
    {4, {{5, 7}, {7, 9}, {9, 10}, {10, 5}}},               // team 8
    {3, {{5, 8}, {8, 9}, {9, 5}}},                         // team 9
    {0, {}},                                               // team 10
    {3, {{6, 9}, {9, 10}, {10, 6}}},                       // team 11
    {0, {}},                                               // team 12
    {3, {{6, 9}, {9, 10}, {10, 6}}},                       // team 13
    {2, {{3, 9}, {9, 3}}},                                 // team 14
    {4, {{2, 4}, {4, 10}, {6, 2}, {10, 6}}},               // team 15
    {2, {{7, 9}, {9, 7}}},                                 // team 16
    {0, {}},                                               // team 17
    {0, {}},                                               // team 18
    {2, {{8, 9}, {9, 8}}},                                 // team 19
    {5, {{1, 5}, {2, 7}, {5, 2}, {7, 8}, {8, 1}}},         // team 20
    {0, {}},                                               // team 21
    {4, {{1, 7}, {3, 1}, {7, 9}, {9, 3}}},                 // team 22
    {3, {{5, 9}, {8, 5}, {9, 8}}},                         // team 23
    {5, {{2, 4}, {4, 2}, {6, 9}, {7, 6}, {9, 7}}},         // team 24
    {0, {}},                                               // team 25
    {0, {}},                                               // team 26
    {0, {}},                                               // team 27
    {0, {}},                                               // team 28
    {3, {{8, 9}, {9, 10}, {10, 8}}},                       // team 29
    {4, {{5, 8}, {7, 10}, {8, 5}, {10, 7}}},               // team 30
    {0, {}},                                               // team 31
    {2, {{9, 10}, {10, 9}}},                               // team 32
    {0, {}},                                               // team 33
    {0, {}},                                               // team 34
    {0, {}},                                               // team 35
    {5, {{6, 9}, {7, 8}, {8, 10}, {9, 6}, {10, 7}}},       // team 36
    {4, {{4, 10}, {8, 9}, {9, 8}, {10, 4}}},               // team 37 (only while its side flag is zero)
};

}  // namespace

// team_slot_player_index @0C0FE720: the player index (signed) team `team` fields in formation slot `slot`.
int32_t slot_player_index(uint32_t team, int8_t slot) {
    const int32_t teamId = load<int8_t>(team + kTeamId);
    const uint32_t row = load<uint32_t>(kSlotPlayerRows + 4 * teamId);
    const int32_t player = load<int8_t>(row + slot);
    if (load<int8_t>(team + kTeamLineup) != load<uint8_t>(kTeamTable + 3 * teamId + kTeamTableLineup)) return player;

    // The original reads the team id a second time for its jump table; ids outside 0..37 (unsigned) trade nothing.
    const uint32_t tradingTeam = static_cast<uint32_t>(load<int8_t>(team + kTeamId));
    if (tradingTeam >= static_cast<uint32_t>(kTeamCount)) return player;
    if (static_cast<int32_t>(tradingTeam) == kSideFlagTeam) {
        const int32_t side = load<int8_t>(team + kTeamSide);
        if (load<uint32_t>(kSideFlags + 4 * side) != 0) return player;
    }
    const LineupTrades& lineup = kAlternativeLineups[tradingTeam];
    for (int32_t i = 0; i < lineup.count; ++i) {
        if (player == lineup.trades[i].from) return lineup.trades[i].to;
    }
    return player;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0FE720, team_slot_player_index, game::player::slot_player_index)
