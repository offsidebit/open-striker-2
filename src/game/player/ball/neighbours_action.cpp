// Handing a team's focus player a fixed ball action after collecting the team's neighbours of the ball.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "gfx/vector_unit.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kCollectNeighbours = 0x0C0E1816;  // player_collect_team_neighbours(kind, side, flag; x, z)
constexpr uint32_t kSetActionRequest = 0x0C0B5A5A;   // ball_set_action_request(ai, descriptor, code, extra)

constexpr uint32_t kContextWorld = 4, kContextTeams = 76, kContextPlayers = 196;
constexpr uint32_t kWorldBall = 14488;               // word: the ball record
constexpr uint32_t kBallX = 8, kBallZ = 16;
constexpr uint32_t kTeamFocusPlayer = 256;           // word: slot of the team's focus player
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kLastFocusPlayer = 0x0C2E6764;    // word: the slot used last

constexpr int32_t kNeighbourKind = 5, kNeighbourFlag = 1;
constexpr uint32_t kActionDescriptor = 0x0C139760;
constexpr int32_t kActionCode = 25, kActionExtra = 0;
constexpr uint32_t kRecordDescriptor = 0x0C139700;
constexpr int32_t kRecordCode = 0, kRecordExtra = 6;
constexpr int32_t kNoFocusPlayer = -2;

}  // namespace

// ball_request_neighbours_action @0C0B9752: collects the neighbours of the ball for `side`, then (a tail call in
// the original) requests action 25 for the AI of the side's focus player. Its float loads are single moves; its
// one caller, team_dispatch_focus_decision, runs with FPSCR.SZ = 0 (FPU-mode audit) and switches no mode.
void request_neighbours_action(int8_t side, ContextPointer context) {
    gfx::vector_unit::require_single_moves("ball_request_neighbours_action");
    uint32_t ai = 0;
    {
        GuestFrame frame(16);   // pr, the side byte at frame[0], the world and ball records at frame[4] / frame[8]
        store<int8_t>(frame[0], side);
        const uint32_t world = load<uint32_t>(context.address + kContextWorld);
        store<uint32_t>(frame[4], world);
        const uint32_t ball = load<uint32_t>(world + kWorldBall);
        store<uint32_t>(frame[8], ball);
        call_game(kCollectNeighbours, kNeighbourKind, static_cast<int32_t>(load<int8_t>(frame[0])), kNeighbourFlag,
                  load<float>(ball + kBallX), load<float>(ball + kBallZ));

        const uint32_t team = load<uint32_t>(context.address + kContextTeams + 4 * load<uint8_t>(frame[0]));
        const uint32_t slot = load<uint32_t>(team + kTeamFocusPlayer);
        store<uint32_t>(kLastFocusPlayer, slot);
        const uint32_t player = load<uint32_t>(context.address + kContextPlayers + 4 * slot);
        ai = load<uint32_t>(player + kPlayerAi);
    }
    tail_call_game(kSetActionRequest, ai, kActionDescriptor, kActionCode, kActionExtra);
}

// ball_set_action_request_record @0C0B9726: requests action descriptor 0C139700 (code 0, extra 6) for the AI of the
// player whose slot was used last (0C2E6764), a tail call; nothing when that slot is -2. Its caller
// player_request_action_pair_step reaches it by a tail jump with the match context in r14.
void set_action_request_record(ContextPointer context) {
    const int32_t slot = load<int32_t>(kLastFocusPlayer);
    if (slot == kNoFocusPlayer) return;
    const uint32_t player = load<uint32_t>(context.address + kContextPlayers + 4 * static_cast<uint32_t>(slot));
    tail_call_game(kSetActionRequest, load<uint32_t>(player + kPlayerAi), kRecordDescriptor, kRecordCode,
                   kRecordExtra);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B9726, ball_set_action_request_record, game::player::set_action_request_record)
VS2_GAME_FUNCTION(0x0C0B9752, ball_request_neighbours_action, game::player::request_neighbours_action)
