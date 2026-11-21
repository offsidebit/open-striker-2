// Option code of a player's pass/option request towards a partner: -2 when the player's side does not own the slot
// or the match record has other options pending, otherwise a code chosen from the request kind and how far the partner
// is. The context (r14) is the match context: +4 the stadium/state record, +8 the option record, +76 team records
// and +196 player objects.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextState = 4;          // word: record with the AI byte table at +15496
constexpr uint32_t kContextOptions = 8;        // word: record whose words +60 and +76 must hold -2
constexpr uint32_t kContextTeams = 76;         // team record per side
constexpr uint32_t kContextPlayers = 196;      // player object per player index

constexpr uint32_t kOptionsPending = 60, kOptionsSecond = 76;   // words: -2 when no other option is pending
constexpr uint32_t kStateObjectTable = 15496;  // word in the state record: pointer to an object record
constexpr uint32_t kObjectCode = 17;           // u8 of that object
constexpr uint8_t kObjectCodeKeeper = 39;

constexpr uint32_t kPlayerNumber = 12;         // s8
constexpr uint32_t kPlayerSide = 14;           // s8: index into the team table
constexpr uint32_t kPlayerPartnerSide = 15;    // s8: index of the partner's team record
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;   // floats
constexpr uint32_t kPlayerMotion = 3328;       // word: motion record
constexpr uint32_t kMotionAiFlag = 217;        // s8

constexpr uint32_t kTeamOwnerSlot = 776;       // word: the player number that owns the team's slot
constexpr int32_t kNone = -2;

constexpr float kNearSquared = 25.0f;          // squared distance to the partner counted as near
constexpr float kWideX = 37.5f, kNarrowZ = 0x1.419998p+4f;   // |x| and |z| limits for the edge case (kind 3)

// Squared distance between the player and the partner, summed as the original's dot product.
float distance_squared(uint32_t player, uint32_t partner) {
    g_cpu.fr.f[4] = load<float>(player + kPlayerX) - load<float>(partner + kPlayerX);
    g_cpu.fr.f[5] = load<float>(player + kPlayerZ) - load<float>(partner + kPlayerZ);
    g_cpu.fr.f[6] = 0.0f;
    g_cpu.fr.f[7] = 0.0f;
    op_fipr(&g_cpu, 1, 1);
    return g_cpu.fr.f[7];
}

// A signed byte used as a table index, sign-extended the way the original does before scaling it.
uint32_t signed_index(int8_t value) { return static_cast<uint32_t>(static_cast<int32_t>(value)); }

}  // namespace

int32_t option_code_by_distance_or_edge(uint32_t /*unused*/, uint32_t player, uint32_t kind, uint32_t mode,
                                        ContextPointer context) {
    const uint32_t team = load<uint32_t>(context.address + kContextTeams +
                                         4 * signed_index(load<int8_t>(player + kPlayerSide)));
    if (load<uint32_t>(team + kTeamOwnerSlot) != signed_index(load<int8_t>(player + kPlayerNumber))) {
        return kNone;
    }
    const uint32_t options = load<uint32_t>(context.address + kContextOptions);
    if (load<int32_t>(options + kOptionsPending) != kNone) return kNone;
    if (load<int32_t>(options + kOptionsSecond) != kNone) return kNone;

    mode &= 0xFF;
    kind &= 0xFF;
    if (mode != 1) {
        // Only the edge case: a kind-3 request in mode 2 is 7 when the player stands wide and shallow, else 5.
        if (mode != 2 || kind != 3) return kNone;
        const float x = load<float>(player + kPlayerX);
        if (!(std::fabs(x) > kWideX)) return 5;
        const float z = load<float>(player + kPlayerZ);
        if (!(kNarrowZ > std::fabs(z))) return 5;
        return 7;
    }

    const uint32_t partnerTeam = load<uint32_t>(context.address + kContextTeams +
                                                4 * signed_index(load<int8_t>(player + kPlayerPartnerSide)));
    const uint32_t partnerIndex = load<uint32_t>(partnerTeam + kTeamOwnerSlot);
    const uint32_t partner = load<uint32_t>(context.address + kContextPlayers + 4 * partnerIndex);
    switch (kind) {
    case 1:
        return distance_squared(player, partner) > kNearSquared ? kNone : 4;
    case 2:
        return distance_squared(player, partner) > kNearSquared ? kNone : 3;
    case 3: {
        if (distance_squared(player, partner) > kNearSquared) return kNone;
        const uint32_t motion = load<uint32_t>(player + kPlayerMotion);
        if (load<int8_t>(motion + kMotionAiFlag) == 0) return 8;
        const uint32_t object = load<uint32_t>(load<uint32_t>(context.address + kContextState) + kStateObjectTable);
        return load<uint8_t>(object + kObjectCode) == kObjectCodeKeeper ? 8 : 10;
    }
    default:
        return kNone;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05BB08, ai_option_code_by_distance_or_edge, game::player::option_code_by_distance_or_edge)
