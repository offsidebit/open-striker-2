// A turn value for a player in a special state, chosen from where two players stand relative to the ball: when both
// are farther than 15 from it the angle from the first one to the ball (turned by half a turn) decides; otherwise
// player_turn_limit_near_corner computes it from the player's own floats. The two players come from the match state's team indices.
// The context (r14) is the match context; its first word is the angle routine (math_atan2_fixed: dx, dz -> angle).
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kApplyTurnLimit = 0x0C079298;   // player_turn_limit_near_corner(player, 0, value, limit) -> turn value

// Fields of the match context and the records it points to.
constexpr uint32_t kContextWorld = 4;       // word: world record
constexpr uint32_t kContextState = 8;       // word: match state record
constexpr uint32_t kContextTeams = 76;      // words: team records
constexpr uint32_t kContextPlayers = 196;   // words: the player records

constexpr uint32_t kStateCode = 4;          // word in the match state record: 10 selects the team's word +4
constexpr uint32_t kStateTeamA = 88;        // word: team index of the first player
constexpr uint32_t kStateTeamB = 104;       // word: team index of the second player
constexpr uint32_t kTeamPlayer = 4;         // word in a team record: a player index (used in state 10)
constexpr uint32_t kTeamCurrent = 776;      // word in a team record: index of the team's current player
constexpr uint32_t kWorldBall = 14488;      // word in the world record: the ball record
constexpr uint32_t kBallX = 8, kBallZ = 16; // floats in the ball record

// Fields of a player record.
constexpr uint32_t kPlayerTurnTimer = 160;  // word
constexpr uint32_t kPlayerTurnMode = 164;   // byte
constexpr uint32_t kPlayerTurnValue = 36;   // float passed to sub_0c079298
constexpr uint32_t kPlayerTurnLimit = 44;   // float passed to sub_0c079298
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;

float distance_to_ball(uint32_t player, uint32_t ball) {
    constexpr float kCoincident = 0x1.ad7f28p-24f;   // game value 9.99999994e-08
    const float dx = load<float>(player + kPlayerX) - load<float>(ball + kBallX);
    const float dz = load<float>(player + kPlayerZ) - load<float>(ball + kBallZ);
    const float squared = dx * dx + dz * dz;          // fmac: dx * dx added to dz * dz
    return kCoincident > squared ? 0.0f : std::sqrt(squared);
}

}  // namespace

// player_turn_request_from_ball @0C07905A: the first player is the current player of team state +88 (in state code 10: the player
// at that team's word +4), the second the current player of team state +104. When both are more than 15 from the
// ball the player's turn mode becomes 10 with timer 120 and the result is 0, or 2730 with mode 11 when the angle to
// the ball turned by half a turn exceeds 2730 either way; a ball at negative x negates the result and adds 2 to the
// mode. Otherwise the mode becomes 14 with timer 240 and the result is sub_0c079298(player, 0, +36, +44).
int32_t turn_request_from_ball(uint32_t player, ContextPointer context) {
    constexpr uint32_t kStateCodeAlternate = 10;
    constexpr float kFarFromBall = 15.0f;
    constexpr uint32_t kHalfTurn = 0xFFFF8000;   // added to the angle, then taken as a signed 16-bit value
    constexpr int32_t kMaxTurn = 2730;
    constexpr uint8_t kModeAim = 10, kModeAimClamped = 11, kModeOwn = 14, kModeMirrored = 2;
    constexpr uint32_t kAimTime = 120, kOwnTime = 240;

    // Three saved registers, the return address and four locals: the world record (+0, +4, +8) and the ball (+12).
    GuestFrame frame(32);
    const uint32_t state = load<uint32_t>(context.address + kContextState);
    const auto team_at = [&](uint32_t index) { return load<uint32_t>(context.address + kContextTeams + 4 * index); };
    const auto player_at = [&](uint32_t index) {
        return load<uint32_t>(context.address + kContextPlayers + 4 * index);
    };
    // The state record is re-read for each lookup, as the original does.
    const auto state_word = [&](uint32_t offset) {
        return load<uint32_t>(load<uint32_t>(context.address + kContextState) + offset);
    };
    const uint32_t first_field = load<uint32_t>(state + kStateCode) == kStateCodeAlternate ? kTeamPlayer : kTeamCurrent;
    const uint32_t first_index = load<uint32_t>(team_at(state_word(kStateTeamA)) + first_field);
    const uint32_t first = player_at(first_index);
    const uint32_t second = player_at(load<uint32_t>(team_at(state_word(kStateTeamB)) + kTeamCurrent));

    const uint32_t world_a = load<uint32_t>(context.address + kContextWorld);
    store<uint32_t>(frame[8], world_a);
    const float first_distance = distance_to_ball(first, load<uint32_t>(world_a + kWorldBall));
    const uint32_t world_b = load<uint32_t>(context.address + kContextWorld);
    store<uint32_t>(frame[4], world_b);
    const float second_distance = distance_to_ball(second, load<uint32_t>(world_b + kWorldBall));

    if (!(first_distance > kFarFromBall) || !(second_distance > kFarFromBall)) {
        store<uint8_t>(player + kPlayerTurnMode, kModeOwn);
        store<uint32_t>(player + kPlayerTurnTimer, kOwnTime);
        return call_game<int32_t>(kApplyTurnLimit, player, 0u, load<float>(player + kPlayerTurnValue),
                                  load<float>(player + kPlayerTurnLimit));
    }

    const uint32_t world = load<uint32_t>(context.address + kContextWorld);
    store<uint32_t>(frame[0], world);
    const uint32_t ball = load<uint32_t>(world + kWorldBall);
    store<uint32_t>(frame[12], ball);
    const float dz = load<float>(ball + kBallZ) - load<float>(first + kPlayerZ);
    const float dx = load<float>(ball + kBallX) - load<float>(first + kPlayerX);
    const uint32_t angle_routine = load<uint32_t>(context.address);
    const int32_t angle = static_cast<int16_t>(call_game<int32_t>(angle_routine, dx, dz));
    const int32_t turned = static_cast<int16_t>(static_cast<uint32_t>(angle) + kHalfTurn);
    store<uint8_t>(player + kPlayerTurnMode, kModeAim);
    store<uint32_t>(player + kPlayerTurnTimer, kAimTime);
    const int32_t magnitude = static_cast<int32_t>(static_cast<uint32_t>(turned >= 0 ? turned : -turned) & 0xFFFF);
    int32_t result = 0;
    if (magnitude > kMaxTurn) {
        store<uint8_t>(player + kPlayerTurnMode, kModeAimClamped);
        result = kMaxTurn;
    }
    const uint32_t ball_now = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldBall);
    if (0.0f > load<float>(ball_now + kBallX)) {
        result = -result;
        store<int8_t>(player + kPlayerTurnMode,
                      static_cast<int8_t>(load<int8_t>(player + kPlayerTurnMode) + kModeMirrored));
    }
    return result;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07905A, player_turn_request_from_ball, game::player::turn_request_from_ball)
