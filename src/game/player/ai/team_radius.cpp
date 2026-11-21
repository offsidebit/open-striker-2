// Whether a team has a member close to a player.
#include "abi.h"
#include "guest.h"
#include "player/context.h"

namespace vs2::game::player {

// ai_team15_member_within_radius(player, radius): the team given by the player's byte +15 lists its members as
// the player-table indices first (+8) .. last (+44); returns 1 as soon as one of them (the player itself included)
// is within `radius` of the player on the ground (x +1136, z +1144; squared distances, the dot product over four
// components with two zeros as fipr computes it), else 0.
int32_t team_member_within_radius(ContextPointer context, uint32_t player, float radius) {
    constexpr uint32_t kTeamByte = 15, kTeamFirst = 8, kTeamLast = 44;
    constexpr uint32_t kX = 1136, kZ = 1144;
    const float squaredRadius = radius * radius;
    const int32_t teamIndex = load<int8_t>(player + kTeamByte);
    const uint32_t team = context_word(context, kCtxTeams + 4 * static_cast<uint32_t>(teamIndex));
    for (int32_t i = load<int32_t>(team + kTeamFirst); !(i > load<int32_t>(team + kTeamLast)); ++i) {
        const uint32_t other = context_word(context, kCtxPlayers + 4 * static_cast<uint32_t>(i));
        const float dx = load<float>(player + kX) - load<float>(other + kX);
        const float dz = load<float>(player + kZ) - load<float>(other + kZ);
        const float squared = dx * dx + dz * dz + 0.0f * 0.0f + 0.0f * 0.0f;
        if (!(squared > squaredRadius)) return 1;
    }
    return 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07E58C, ai_team15_member_within_radius, game::player::team_member_within_radius)
