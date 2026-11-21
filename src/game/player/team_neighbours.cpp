// The players of a team nearest to a point: keeps a list of the `count` closest players (by squared distance,
// closest first) among the team's players from `first + skip` up to and including its last player, ignoring those whose
// motion record has byte +15 equal to 1, and stores their player numbers in the team record's list at +240.
// The context (r14) is the match context: +76 holds the team records, +196 the player objects.
#include <array>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextTeams = 76;        // one team record pointer per side
constexpr uint32_t kContextPlayers = 196;     // one player object pointer per player index

constexpr uint32_t kTeamFirstPlayer = 4;      // word: index of the team's first player
constexpr uint32_t kTeamLastPlayer = 44;      // word: index of the team's last player (inclusive)
constexpr uint32_t kTeamNeighbours = 240;     // words: the resulting list of player numbers

constexpr uint32_t kPlayerNumber = 12;        // s8
constexpr uint32_t kPlayerMotion = 3328;      // word: motion record
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;   // floats
constexpr uint32_t kMotionExcluded = 15;      // s8: 1 = left out of the search

constexpr float kFarAway = 1000000.0f;        // distance every list slot starts with
// The original's local lists hold 12 entries; the insertion shifts into the slot after the last one.
constexpr size_t kListSlots = 128 + 1;

// A signed byte used as a table index, sign-extended the way the original does before scaling it.
uint32_t signed_index(int8_t value) { return static_cast<uint32_t>(static_cast<int32_t>(value)); }

}  // namespace

uint32_t collect_team_neighbours(int8_t count, int8_t side, int8_t skip, float x, float z, ContextPointer context) {
    const uint32_t team = load<uint32_t>(context.address + kContextTeams + 4 * signed_index(side));
    std::array<uint32_t, kListSlots> numbers{};
    std::array<float, kListSlots> distances{};

    // Every slot starts unfilled: the team's last-player index as the number, a huge distance.
    for (int32_t slot = 0; slot < count; ++slot) {
        numbers[slot] = load<uint32_t>(team + kTeamLastPlayer);
        distances[slot] = kFarAway;
    }

    const int32_t lastPlayer = static_cast<int32_t>(load<uint32_t>(team + kTeamLastPlayer));
    int32_t player = static_cast<int32_t>(load<uint32_t>(team + kTeamFirstPlayer)) + skip;
    for (; player <= lastPlayer; ++player) {
        const uint32_t object = load<uint32_t>(context.address + kContextPlayers + 4 * static_cast<uint32_t>(player));
        if (load<int8_t>(load<uint32_t>(object + kPlayerMotion) + kMotionExcluded) == 1) continue;

        // Squared distance, summed as the original's dot product.
        g_cpu.fr.f[4] = x - load<float>(object + kPlayerX);
        g_cpu.fr.f[5] = z - load<float>(object + kPlayerZ);
        g_cpu.fr.f[6] = 0.0f;
        g_cpu.fr.f[7] = 0.0f;
        op_fipr(&g_cpu, 1, 1);
        const float squared = g_cpu.fr.f[7];

        for (int32_t slot = 0; slot < count; ++slot) {
            if (!(distances[slot] > squared)) continue;
            // Insert before this slot, shifting the rest one place down (one slot past the end is written too).
            for (int32_t n = count; n > slot; --n) {
                numbers[n] = numbers[n - 1];
                distances[n] = distances[n - 1];
            }
            numbers[slot] = signed_index(load<int8_t>(object + kPlayerNumber));
            distances[slot] = squared;
            break;
        }
    }

    for (int32_t slot = 0; slot < count; ++slot) store<uint32_t>(team + kTeamNeighbours + 4 * slot, numbers[slot]);
    return load<uint32_t>(team + kTeamNeighbours);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E1816, player_collect_team_neighbours, game::player::collect_team_neighbours)
