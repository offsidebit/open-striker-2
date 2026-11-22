// An AI step that either switches the player to state 6 or walks it to the ball.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTrySwitchState = 0x0C0E4A44;  // player_try_switch_state(ai, state) -> 1 when switched
constexpr uint32_t kTurnHeading = 0x0C0E3622;     // ai_turn_heading(player, mode) -> heading
constexpr uint32_t kMoveTo = 0x0C0C86E4;          // player_move_to(ai, mode, heading, flag; x, z)
constexpr uint32_t kMoveToRefined = 0x0C0C873C;   // player_move_to_refined(ai, mode, heading, flag; x, z; kind)

constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;

// AI record.
constexpr uint32_t kAiHeading = 132;              // s16
constexpr uint32_t kAiHoldPoint = 236;            // u8: 1 walks to the point at +892 instead
constexpr uint32_t kAiTimer = 264;                // word
constexpr uint32_t kAiPointX = 892, kAiPointZ = 896;
constexpr uint32_t kAiLastMode = 964;             // s8: returned when the state switch happens

// Match context.
constexpr uint32_t kContextWorld = 4, kContextTimer = 8, kContextBall = 20;
constexpr uint32_t kBallPosition = 88;            // in the ball record: x, z floats
constexpr uint32_t kTimerPhase = 4;               // word of the timer record
constexpr uint32_t kWorldBall = 14488;            // word: the ball object; s16 +6 is its heading
constexpr uint32_t kBallHeading = 6;

constexpr int32_t kTimerStart = 25;
constexpr int32_t kStateSix = 6, kTurnMode = 3;
constexpr int32_t kModeDirect = 0, kModeChase = 4, kMoveFlag = 1, kRefinedKind = 2;
constexpr uint32_t kPhaseSeven = 7;
constexpr uint32_t kQuarterTurn = 16383;
constexpr int32_t kDone = 6;

uint32_t heading_gap(uint32_t a, int32_t b) {
    const int32_t gap = static_cast<int16_t>(a - static_cast<uint32_t>(b));
    return static_cast<uint16_t>(gap < 0 ? -gap : gap);
}

// fr15 is callee-saved: the original changes it below and restores it on return.
class RestoreFr15 {
public:
    RestoreFr15() : value_(g_cpu.fr.f[15]) {}
    ~RestoreFr15() { g_cpu.fr.f[15] = value_; }
    RestoreFr15(const RestoreFr15&) = delete;
    RestoreFr15& operator=(const RestoreFr15&) = delete;
    float value() const { return value_; }

private:
    float value_;
};

}  // namespace

// ai_state6_or_chase_ball @0C0DED7C: restarts the AI timer; returns the AI's last mode byte when the switch to
// state 6 succeeds. Otherwise walks to the AI's hold point, or to the ball - refined when, in timer phase 7, a
// direction is within a quarter turn of both the ball's and the AI's heading - and returns 6.
//
// The direction is a slip of the original: it is taken from a float variable that is never set, so it uses
// whatever value its caller left in fr15 (minus the player's z, then minus the player's x as well). The rewrite
// reads that register on entry and leaves the same intermediate values in it while the callees run.
int32_t state6_or_chase_ball(uint32_t player, ContextPointer context) {
    const RestoreFr15 savedFr15;   // also the uninitialised variable's value
    GuestFrame frame(20);          // three registers, fr15 and pr
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    store<int32_t>(ai + kAiTimer, kTimerStart);
    if (call_game<int32_t>(kTrySwitchState, ai, kStateSix) == 1) return load<int8_t>(ai + kAiLastMode);
    const int32_t heading = call_game<int32_t>(kTurnHeading, player, kTurnMode);

    if (load<uint8_t>(ai + kAiHoldPoint) == 1) {
        call_game(kMoveTo, ai, kModeDirect, heading, kMoveFlag, load<float>(ai + kAiPointX),
                  load<float>(ai + kAiPointZ));
        return kDone;
    }

    const float dz = savedFr15.value() - load<float>(player + kPlayerZ);
    g_cpu.fr.f[15] = dz;
    const float dx = dz - load<float>(player + kPlayerX);
    g_cpu.fr.f[15] = dx;
    const uint32_t direction = static_cast<uint16_t>(context_angle(context, dx, dz));

    const uint32_t ball = load<uint32_t>(context.address + kContextBall) + kBallPosition;
    const float ballX = load<float>(ball), ballZ = load<float>(ball + 4);
    if (load<uint32_t>(load<uint32_t>(context.address + kContextTimer) + kTimerPhase) == kPhaseSeven) {
        const uint32_t ballObject = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldBall);
        if (heading_gap(direction, load<int16_t>(ballObject + kBallHeading)) < kQuarterTurn &&
            heading_gap(direction, load<int16_t>(ai + kAiHeading)) < kQuarterTurn) {
            PushedWords pushed{static_cast<uint32_t>(kRefinedKind)};
            call_game(kMoveToRefined, ai, kModeDirect, heading, kMoveFlag, ballX, ballZ);
            return kDone;
        }
    }
    call_game(kMoveTo, ai, kModeChase, heading, kMoveFlag, ballX, ballZ);
    return kDone;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DED7C, ai_state6_or_chase_ball, game::player::state6_or_chase_ball)
