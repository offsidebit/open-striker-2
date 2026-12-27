// The match pairs of a league: every team of a competition record against every other once, in the order a
// greedy pass over the team pairs gives. The pairs go to record + 4580 (two team bytes per match, the side order
// by the teams' bytes at record + 6064: the lower one first); the head-to-head table (hud/head_to_head_results.cpp)
// later finds each match's teams there.
#include <cstddef>
#include <cstdint>

#include <array>

#include "abi.h"
#include "competition/records.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::competition {
namespace {

// Both are reached by address: the team count read from memory bounds the indexes.
constexpr uint32_t kMatchPairs = offsetof(Session, pairings);   // 2 bytes per match
constexpr uint32_t kTeamOrder = offsetof(Session, entrants);    // each team's mark byte; 2 bytes apart

constexpr int32_t kMaxTeams = 39;

}  // namespace

// hud_draw_box_clamped (competition_build_league_pairs): clears the matrix diagonal (every other cell 1) and sets
// every step flag; then for each step s of a pass of n * n steps still flagged, with team a = s mod n, finds the
// first later step t still flagged whose team b = t mod n has not met a, and records the match a-b: both cells and
// both steps' flags cleared, the pair stored and counted.
void build_league_pairs(uint32_t record) {
    const int32_t n = in_game_memory<Session>(record).teamCount;
    const int32_t passLength = n * n;
    std::array<bool, kMaxTeams * kMaxTeams> stepFree;
    stepFree.fill(true);
    bool toPlay[kMaxTeams][kMaxTeams];
    for (int32_t i = 0; i < kMaxTeams; ++i) {
        for (int32_t j = 0; j < kMaxTeams; ++j) toPlay[i][j] = i != j;
    }

    const auto order = [record](int32_t team) {
        return load<int8_t>(record + kTeamOrder + 2 * static_cast<uint32_t>(team));
    };
    uint32_t pair = record + kMatchPairs;
    for (int32_t s = 0; s < passLength; ++s) {
        if (!stepFree[static_cast<size_t>(s)]) continue;
        const int32_t a = s % n;
        for (int32_t t = s + 1; t < passLength; ++t) {
            const int32_t b = t % n;
            if (!stepFree[static_cast<size_t>(t)] || !toPlay[a][b]) continue;
            toPlay[a][b] = toPlay[b][a] = false;
            stepFree[static_cast<size_t>(s)] = stepFree[static_cast<size_t>(t)] = false;
            const bool firstLeads = order(a) < order(b);
            store<uint8_t>(pair, static_cast<uint8_t>(firstLeads ? a : b));
            store<uint8_t>(pair + 1, static_cast<uint8_t>(firstLeads ? b : a));
            pair += 2;
            break;
        }
    }
    g_cpu.t = 1;   // the pass's last cmp/ge
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C081C50, hud_draw_box_clamped, game::competition::build_league_pairs)
