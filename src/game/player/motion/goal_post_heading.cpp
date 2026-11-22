// Whether a heading points between the posts of a team's goal, as seen from a player.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPlayerTeam = 14;                      // s8: index of the player's team in the context
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;      // floats
constexpr uint32_t kContextTeams = 76;                    // words: team records
constexpr uint32_t kTeamFirstPost = 64, kTeamSecondPost = 68;  // floats: post z in half goal widths (+1 / -1)
constexpr uint32_t kTeamGoalLine = 752;                   // float: x of the goal line
constexpr float kHalfGoalWidth = 0x1.d47aep+1f;           // game value 3.66 (0x406A3D70)

uint32_t post_heading(ContextPointer context, uint32_t player, uint32_t team, uint32_t post) {
    const float dz = load<float>(team + post) * kHalfGoalWidth - load<float>(player + kPlayerZ);
    const float dx = load<float>(team + kTeamGoalLine) - load<float>(player + kPlayerX);
    return static_cast<uint16_t>(context_angle(context, dx, dz));
}

}  // namespace

// player_heading_within_goal_posts @0C0F85BC: 1 when `heading` lies between the headings from the player to the
// second and the first post of its team's goal. Otherwise 0, with *out set (16 bits) to the second post's heading
// minus `margin` when below it, or to the first post's heading plus `margin` when above it.
uint32_t heading_within_goal_posts(uint32_t player, uint32_t heading, uint32_t out, uint32_t margin,
                                   ContextPointer context) {
    GuestFrame frame(32);   // three registers, fr15, pr; out, margin and heading at frame[0], [4] and [8]
    store<uint32_t>(frame[8], heading);
    store<uint32_t>(frame[0], out);
    store<uint32_t>(frame[4], margin);
    const uint32_t team = load<uint32_t>(context.address + kContextTeams + 4 * load<int8_t>(player + kPlayerTeam));
    const uint32_t firstPost = post_heading(context, player, team, kTeamFirstPost);
    const uint32_t secondPost = post_heading(context, player, team, kTeamSecondPost);
    const uint32_t wanted = static_cast<uint16_t>(load<uint32_t>(frame[8]));
    if (static_cast<int32_t>(wanted) < static_cast<int32_t>(secondPost)) {
        store<uint32_t>(load<uint32_t>(frame[0]), static_cast<uint16_t>(secondPost - load<uint32_t>(frame[4])));
        return 0;
    }
    if (static_cast<int32_t>(wanted) > static_cast<int32_t>(firstPost)) {
        store<uint32_t>(load<uint32_t>(frame[0]), static_cast<uint16_t>(load<uint32_t>(frame[4]) + firstPost));
        return 0;
    }
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F85BC, player_heading_within_goal_posts, game::player::heading_within_goal_posts)
