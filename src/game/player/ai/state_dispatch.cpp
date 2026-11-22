// The state machine of a player object: player_step_frame runs the handler of the object's current state every frame.
#include "abi.h"
#include "guest.h"
#include "player/context.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPlayerState = 0xB0;  // byte: index into kStateHandlers

// The match clock record (context +0x34): a 16-bit mode at +16 and a 16-bit sub-state at +8.
constexpr uint32_t kClockSubState = 8, kClockMode = 16;
constexpr int16_t kModeSkipAll = 18;     // no state handler runs
constexpr int16_t kModeRestricted = 21;  // handlers run only in the two sub-states below
constexpr int16_t kSubStateRunA = 5, kSubStateRunB = 7;

// One handler per state, each taking the player object (and the match context in r14). The original reaches them
// through a table of `bra`/`jmp` tail jumps; state 20 has no handler. Most handlers have no known name yet; several
// end in player_follow_state_step (0C0789CC) or player_update_movement (0C079F2C).
constexpr uint32_t kNoHandler = 0;
constexpr uint32_t kStateHandlers[] = {
    0x0C077D8C,  //  0
    0x0C077F7A,  //  1: runs player_update_movement
    0x0C07848C,  //  2
    0x0C0785C8,  //  3
    0x0C078022,  //  4: ends in player_follow_state_step
    0x0C0780B2,  //  5: ends in player_follow_state_step
    0x0C0780E6,  //  6: ends in player_follow_state_step
    0x0C078238,  //  7
    0x0C078330,  //  8
    0x0C078514,  //  9
    0x0C0B9F46,  // 10
    0x0C0D20A0,  // 11
    0x0C0BA4BC,  // 12
    0x0C07871A,  // 13
    0x0C0783CA,  // 14
    0x0C0D75D4,  // 15
    0x0C0B9F82,  // 16
    0x0C077334,  // 17
    0x0C0777FA,  // 18: runs player_update_movement
    0x0C077646,  // 19
    kNoHandler,  // 20
    0x0C0BA638,  // 21
    0x0C0778CE,  // 22
};
constexpr uint32_t kStateCount = sizeof kStateHandlers / sizeof kStateHandlers[0];

}  // namespace

// player_dispatch_state(player): no handler runs while the match clock is in mode 18, nor in mode 21 outside its
// sub-states 5 and 7; otherwise the handler of the object's state byte runs as a tail call. Out-of-range states and
// state 20 do nothing.
void dispatch_player_state(uint32_t player, ContextPointer context) {
    // The clock pointer and the sub-state are re-read for each test, as the original does.
    if (load<int16_t>(context_word(context, kCtxClock) + kClockMode) == kModeSkipAll) return;
    const uint32_t clock = context_word(context, kCtxClock);
    if (load<int16_t>(clock + kClockMode) == kModeRestricted) {
        if (load<int16_t>(clock + kClockSubState) != kSubStateRunA &&
            load<int16_t>(clock + kClockSubState) != kSubStateRunB) {
            return;
        }
    }
    const uint32_t state = load<uint8_t>(player + kPlayerState);
    if (state >= kStateCount) return;
    const uint32_t handler = kStateHandlers[state];
    if (handler == kNoHandler) return;
    tail_call_game<void>(handler, player);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C077154, player_dispatch_state, game::player::dispatch_player_state)
