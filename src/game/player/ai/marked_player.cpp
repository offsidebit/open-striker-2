// The AI record's marked-player word (+0x108). It holds a player number (the callers pass the numbers of event-list
// entries and team-mates), -2 for none; the player update copies it into the player record (+0x4CC), writing 25 there
// in place of -2. The routines here store a number or 25 in it in cycles of the match tick counter, staggered by 15
// ticks per player so that the players do not all switch on the same tick.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPlayerAi = 0xD00;        // player word: the player's AI record
constexpr uint32_t kPlayerStagger = 0x0D;    // s8: the player's offset into the cycle, in units of 15 ticks
constexpr int32_t kStaggerTicks = 15;
constexpr uint32_t kAiMarkedPlayer = 0x108;  // word: a player number, -2 for none
constexpr int32_t kMarkDefault = 25;

constexpr uint32_t kCtxMatchRecord = 0x34;   // in the context: the match record
constexpr uint32_t kMatchTicks = 0x2C;       // word in the match record: tick counter
constexpr uint32_t kWorldBallNow = 0x3898, kWorldBallBefore = 0x389C;  // world words: the ball's two samples
constexpr uint32_t kSampleValue = 0x14;      // float of a ball sample
constexpr uint32_t kWorldOwner = 0x38A8;     // world word: number of the player that holds the ball

// Position of this tick in the player's cycle of `period` ticks: (ticks + 15 * stagger) mod period.
int32_t cycle_position(uint32_t player, int32_t period, ContextPointer context) {
    const int32_t stagger = load<int8_t>(player + kPlayerStagger);
    const uint32_t ticks = load<uint32_t>(load<uint32_t>(context.address + kCtxMatchRecord) + kMatchTicks);
    return game_mod(static_cast<int32_t>(ticks + static_cast<uint32_t>(stagger * kStaggerTicks)), period);
}

// True when the cycle position is above period - window: the last window - 1 ticks of every cycle.
bool in_cycle_window(uint32_t player, int32_t period, int32_t window, ContextPointer context) {
    const int32_t windowStart = static_cast<int32_t>(static_cast<uint32_t>(period) - static_cast<uint32_t>(window));
    return cycle_position(player, period, context) > windowStart;
}

}  // namespace

// Nothing happens when `window` exceeds `period`. Otherwise the AI's marked player becomes `number` while that player
// holds the ball or the cycle is in its window, and 25 at other times. While the match state's first word is 0 and
// both ball samples have a zero +0x14 value, it is 25 regardless.
void player_ai_mark_player_on_cycle(uint32_t player, uint32_t number, int32_t period, int32_t window,
                                    ContextPointer context) {
    const MatchContext ctx(context);
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    if (period < window) return;
    if (load<uint32_t>(ctx.state()) == 0 &&
        load<float>(load<uint32_t>(ctx.world() + kWorldBallNow) + kSampleValue) == 0.0f &&
        load<float>(load<uint32_t>(ctx.world() + kWorldBallBefore) + kSampleValue) == 0.0f) {
        store<int32_t>(ai + kAiMarkedPlayer, kMarkDefault);
        return;
    }
    if (load<uint32_t>(ctx.world() + kWorldOwner) == number || in_cycle_window(player, period, window, context)) {
        store<uint32_t>(ai + kAiMarkedPlayer, number);
    } else {
        store<int32_t>(ai + kAiMarkedPlayer, kMarkDefault);
    }
}

// Writes 25 into the AI's marked player while the cycle is in its window (nothing when `window` exceeds `period`).
void player_ai_mark_default_on_cycle(uint32_t player, int32_t period, int32_t window, ContextPointer context) {
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    if (period < window) return;
    if (in_cycle_window(player, period, window, context)) store<int32_t>(ai + kAiMarkedPlayer, kMarkDefault);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E3828, player_ai_mark_player_on_cycle, game::player::player_ai_mark_player_on_cycle)
VS2_GAME_FUNCTION(0x0C0E3894, player_ai_mark_default_on_cycle, game::player::player_ai_mark_default_on_cycle)
