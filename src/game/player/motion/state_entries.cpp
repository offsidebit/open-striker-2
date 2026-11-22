// Entries into fixed player states (the state byte itself is written by player_set_state).
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPlayerSetState = 0x0C076ED4;   // player_set_state(player, state)
constexpr uint32_t kPlayerClearFlags = 0x0C076FE4;  // player_clear_flags(player)

}  // namespace

// Enters state 21 without any preparation.
void player_enter_state_21(uint32_t player) {
    constexpr uint32_t kState = 21;
    tail_call_game(kPlayerSetState, player, kState);
}

// Enters state 12. When the pair of slot records at the front of the match's slot table is in its mode 2 with the two
// slots' kinds (+14) different, and the slot of the player linked to the current state owner is not busy, the player is
// first cleared of its flags and its two speed limits are reset (+84/+88 to 4, +120/+124 to 6).
void player_enter_state_12(uint32_t player, ContextPointer context) {
    constexpr uint32_t kState = 12;
    constexpr uint32_t kCtxState = 8, kCtxSlots = 12, kStateOwner = 176, kCtxPlayers = 196;
    constexpr uint32_t kSlotsMode = 9, kSlotsFirst = 36, kSlotSize = 36, kSlotBusy = 24, kSlotKind = 14;
    constexpr uint32_t kFirstKind = 50, kSecondKind = 86;
    constexpr uint8_t kPairMode = 2;
    constexpr uint32_t kSpeedA = 84, kSpeedB = 88, kLimitA = 120, kLimitB = 124;
    constexpr uint32_t kFrameBytes = 8;  // the saved player register and the return address
    const float kSlow = float_from_bits(0x40800000);  // 4
    const float kFast = float_from_bits(0x40C00000);  // 6
    {
        const GuestFrame frame(kFrameBytes);
        const uint32_t slots = load<uint32_t>(context.address + kCtxSlots);
        if (load<uint8_t>(slots + kSlotsMode) == kPairMode &&
            load<int8_t>(slots + kFirstKind) != load<int8_t>(slots + kSecondKind)) {
            const uint32_t owner = load<uint32_t>(load<uint32_t>(context.address + kCtxState) + kStateOwner);
            const uint32_t linked = load<uint32_t>(context.address + kCtxPlayers + 4 * owner);
            const int32_t kind = load<int8_t>(linked + kSlotKind);
            const uint32_t slot = load<uint32_t>(context.address + kCtxSlots) + kSlotsFirst + kSlotSize * kind;
            if (load<int8_t>(slot + kSlotBusy) == 0) {
                call_game(kPlayerClearFlags, player);
                store<float>(player + kLimitB, kFast);
                store<float>(player + kLimitA, kFast);
                store<float>(player + kSpeedB, kSlow);
                store<float>(player + kSpeedA, kSlow);
            }
        }
    }
    tail_call_game(kPlayerSetState, player, kState);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B9F40, player_enter_state_21, game::player::player_enter_state_21)
VS2_GAME_FUNCTION(0x0C0B9ED0, player_enter_state_12, game::player::player_enter_state_12)
