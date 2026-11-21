// Turn-rate selection: picks the turn rate for the player's current state and hands it to the shared turning step.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kStateOffset = 0xB0;           // byte: movement state (1, 2 and 3 have turn rates)
constexpr uint32_t kContextRecord = 24;           // in the context: address of a record
constexpr uint32_t kContextRecordSide = 8;        // byte in that record: 1 selects the positive fixed rate
constexpr int32_t kFixedTurnRate = 64;            // state 1: rate magnitude, sign from the side byte
constexpr uint32_t kTurnRateState2 = 0x0C0791DC;  // (player) -> rate, from the heading delta at +0x280
constexpr uint32_t kTurnRateState3 = 0x0C07905A;  // (player) -> rate, from the team record
constexpr uint32_t kTurnStepFunction = 0x0C079448;  // (player, rate): applies the rate; returns a value in r0

}  // namespace

// Chooses the turn rate from the state byte (state 2 and 3 ask their own functions; state 1 uses +/-64 by the
// context record's side byte; anything else 0) and tail-calls the turning step with it.
int32_t apply_turn_rate(uint32_t player, ContextPointer context) {
    int32_t rate = 0;
    {
        GuestFrame frame(8);  // saved register and return address
        switch (load<uint8_t>(player + kStateOffset)) {
            case 2:
                rate = call_game<int32_t>(kTurnRateState2, player);
                break;
            case 3:
                rate = call_game<int32_t>(kTurnRateState3, player);
                break;
            case 1: {
                const uint32_t record = load<uint32_t>(context.address + kContextRecord);
                rate = load<uint8_t>(record + kContextRecordSide) == 1 ? kFixedTurnRate : -kFixedTurnRate;
                break;
            }
            default:
                break;
        }
    }
    return tail_call_game<int32_t>(kTurnStepFunction, player, rate);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C078E6C, player_apply_turn_rate, game::player::apply_turn_rate)
