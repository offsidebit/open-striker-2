// A player asking a team-mate for the ball (player_request_ball_step): the partner is the side's nearest neighbour
// to a point ahead of the player, the requests of both teams are tagged, and three more players of the side are told
// to hold (action 30).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {

// player_request_ball_step (side, player, the player's team record; on the match context): picks the partner -
// player_collect_team_neighbours(2) of the side around the point 10 units behind the player along the side's
// direction (team +72) and 1.2 units across it; the side's own pick (team +244) when that is the active player
// (match state +176) - requests the player's team action table 0C139160 (6) and the partner team's 0C1391C0 (26, 6),
// sets the player's pending action 600 towards angle 16384 (side 0: 49152), collects the four nearest neighbours,
// gives the side's players 1..3 (team +240 list) action request 30, sets the partner's team request 21845 (side 0:
// 54613) at 2 units across, flags both teams (+480 bit 1) and stores each team's side byte in the other's +500.
void request_ball_from_partner(uint32_t side, uint32_t player, uint32_t playerTeam, ContextPointer context) {
    constexpr uint32_t kCollectNeighbours = 0x0C0E1816;   // (count, side, flag; x, z) -> player index
    constexpr uint32_t kRequestWithBit = 0x0C0B5A7E;      // player_request_action_with_bit(team, table, a, b)
    constexpr uint32_t kSetActionRequest = 0x0C0B5A5A;    // ball_set_action_request(team, a, b, c)
    constexpr uint32_t kSetPendingAction = 0x0C0B96DC;    // player_set_pending_action(angle, code; x, z)
    constexpr uint32_t kSetTeamRequest = 0x0C0B9710;      // player_set_team_request(player, code, a; x, z)
    constexpr uint32_t kStateActive = 176, kSidePick = 244, kSidePlayers = 240, kSideDirection = 72;
    constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144, kPlayerTeam = 3328, kPlayerSide = 12;
    constexpr uint32_t kTeamFlags = 480, kTeamOtherSide = 500, kTeamBit = 2;
    constexpr uint32_t kPlayerTable = 0x0C139160, kPartnerTable = 0x0C1391C0;
    constexpr uint32_t kHoldAction = 30, kHoldParameter = 3;
    const float kBehind = float_from_bits(0x41200000);   // 10.0
    const float kAcross = float_from_bits(0x3F999999);   // 1.2
    const MatchContext ctx(context);
    const GuestFrame frame(40);   // r8..r13, fr15, pr and two local words
    store<uint32_t>(frame[0], playerTeam);
    const uint32_t sideIndex = side & 0xFF;
    const uint32_t sideTeam = ctx.team(static_cast<int32_t>(sideIndex));

    float direction = load<float>(sideTeam + kSideDirection);
    float x = load<float>(player + kPlayerX) - direction * kBehind;
    float z = kAcross * direction + load<float>(player + kPlayerZ);
    uint32_t partnerIndex = call_game<uint32_t>(kCollectNeighbours, 2u, side, 1u, x, z);
    if (partnerIndex == load<uint32_t>(ctx.state() + kStateActive))
        partnerIndex = load<uint32_t>(ctx.team(static_cast<int32_t>(sideIndex)) + kSidePick);
    const uint32_t partner = ctx.player(static_cast<int32_t>(partnerIndex));
    const uint32_t partnerTeam = load<uint32_t>(partner + kPlayerTeam);
    call_game(kRequestWithBit, load<uint32_t>(frame[0]), kPlayerTable, 0u, 6u);

    store<uint32_t>(frame[4], sideIndex);
    const uint32_t angle = sideIndex != 0 ? 16384u : 49152u;
    call_game(kSetPendingAction, angle, 600u,
              load<float>(player + kPlayerX) - load<float>(sideTeam + kSideDirection) * kBehind,
              load<float>(player + kPlayerZ));
    const uint32_t ownTeam = load<uint32_t>(frame[0]);
    store<uint32_t>(ownTeam + kTeamFlags, load<uint32_t>(ownTeam + kTeamFlags) | kTeamBit);

    call_game(kCollectNeighbours, 4u, side, 1u, load<float>(player + kPlayerX), load<float>(player + kPlayerZ));
    for (uint32_t slot = 4;;) {
        const uint32_t listed = load<uint32_t>(ctx.team(static_cast<int32_t>(sideIndex)) + kSidePlayers + slot);
        const uint32_t team = load<uint32_t>(ctx.player(static_cast<int32_t>(listed)) + kPlayerTeam);
        call_game(kSetActionRequest, team, 0u, kHoldAction, kHoldParameter);
        slot += 4;
        if (slot >= 16) break;
        loop_back_edge(0x0C0B68D8);
    }

    call_game(kRequestWithBit, partnerTeam, kPartnerTable, 26u, 6u);
    direction = load<float>(sideTeam + kSideDirection);
    x = load<float>(player + kPlayerX) - direction * kBehind;
    z = 2.0f * direction + load<float>(player + kPlayerZ);
    const uint32_t code = load<uint32_t>(frame[4]) != 0 ? 21845u : 54613u;
    call_game(kSetTeamRequest, partner, code, 0u, x, z);
    store<uint32_t>(partnerTeam + kTeamFlags, load<uint32_t>(partnerTeam + kTeamFlags) | kTeamBit);
    store<uint32_t>(partnerTeam + kTeamOtherSide,
                    static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSide))));
    store<uint32_t>(load<uint32_t>(frame[0]) + kTeamOtherSide,
                    static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(partner + kPlayerSide))));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B6814, player_request_ball_step, game::player::request_ball_from_partner)
