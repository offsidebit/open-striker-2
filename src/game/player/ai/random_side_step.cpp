// An idle player's occasional side step.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRandomUnit = 0x0C10AA1C;   // rand_float_abs() -> [0, 1)
constexpr uint32_t kTurnHeading = 0x0C0E3622;  // ai_turn_heading(player, mode) -> heading
constexpr uint32_t kMoveTo = 0x0C0C86E4;       // player_move_to(ai, mode, heading, flag; x, z)

constexpr uint32_t kPlayerAi = 3328;           // word: the player's AI record
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;

constexpr float kChancesPerStep = 60.0f;       // a step on about one frame in 60
constexpr float kStepSpread = 4.0f;            // the step is up to 2 to either side along x
constexpr int32_t kTurnMode = 0;
constexpr int32_t kMoveMode = 2, kMoveFlag = 1;
constexpr uint32_t kDone = 7;                  // returned to the state dispatcher

}  // namespace

// ai_random_side_step @0C0DF55C: with a chance of one in 60, sends the player to a point up to 2 units to the side
// of where it stands. Always returns 7.
uint32_t random_side_step(uint32_t player) {
    GuestFrame frame(16);   // r13, fr15, pr and the AI record kept at frame[0]
    store<uint32_t>(frame[0], load<uint32_t>(player + kPlayerAi));
    if (1.0f > call_game<float>(kRandomUnit) * kChancesPerStep) {
        const float offset = -(call_game<float>(kRandomUnit) * kStepSpread) + 2.0f;
        const int32_t heading = call_game<int32_t>(kTurnHeading, player, kTurnMode);
        call_game(kMoveTo, load<uint32_t>(frame[0]), kMoveMode, heading, kMoveFlag,
                  load<float>(player + kPlayerX) + offset, load<float>(player + kPlayerZ));
    }
    return kDone;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DF55C, ai_random_side_step, game::player::random_side_step)
