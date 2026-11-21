// Initialisation of the per-player action state records.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kNone = 0xFFFFFFFE;
constexpr uint32_t kSpeedFactor = 0x0C0F9166;  // player_speed_factor(player) -> float

}  // namespace

// Puts an action state record into its initial state: running flag (+4) set, targets (+16..+28) cleared to none,
// every counter and vector zero, speed factor (+108) 5.0 and the two global latch bytes cleared.
void player_init_action_state(uint32_t state) {
    constexpr uint32_t kLatchA = 0x0C29E16E, kLatchB = 0x0C29E16F;
    constexpr float kInitialSpeed = 5.0f;
    store<uint32_t>(state, 0);
    store<uint32_t>(state + 4, 1);
    store<uint32_t>(state + 8, 0);
    store<uint32_t>(state + 12, 0);
    store<uint32_t>(state + 28, kNone);
    store<uint32_t>(state + 24, kNone);
    store<uint32_t>(state + 20, kNone);
    store<uint32_t>(state + 16, kNone);
    store<uint8_t>(state + 88, 0);
    store<float>(state + 36, 0.0f);
    store<float>(state + 32, 0.0f);
    store<uint32_t>(state + 44, 0);
    store<uint32_t>(state + 40, 0);
    store<float>(state + 60, 0.0f);
    store<float>(state + 56, 0.0f);
    store<float>(state + 52, 0.0f);
    store<uint32_t>(state + 96, 0);
    store<float>(state + 72, 0.0f);
    store<float>(state + 68, 0.0f);
    store<float>(state + 64, 0.0f);
    store<uint32_t>(state + 76, 0);
    store<uint32_t>(state + 80, 0);
    store<uint32_t>(state + 84, 0);
    store<uint32_t>(state + 92, 0);
    store<uint32_t>(state + 100, 0);
    store<uint32_t>(state + 104, 0);
    store<float>(state + 108, kInitialSpeed);
    store<uint32_t>(state + 112, 0);
    store<uint32_t>(state + 116, 0);
    store<uint8_t>(state + 89, 0);
    store<uint32_t>(state + 48, 0);
    store<uint8_t>(kLatchA, 0);
    store<uint8_t>(kLatchB, 0);
}

// Resets an action state record for `player`: running flags set, counters and vectors cleared, the player's number
// (+12) and the AI record's +664 value copied in and a fresh speed factor rolled for it.
void player_reset_action_slot_state(uint32_t state, uint32_t player) {
    constexpr uint32_t kFrameBytes = 12;  // r13, r12 and pr
    constexpr uint32_t kPlayerNumber = 12, kAiValue = 664;
    const GuestFrame frame(kFrameBytes);
    const uint32_t ai = load<uint32_t>(player + Player::kTeamPointer);
    store<uint32_t>(state + 4, 1);
    store<uint32_t>(state, 1);
    store<uint32_t>(state + 116, 0);
    store<uint32_t>(state + 96, 0);
    store<uint32_t>(state + 92, 0);
    store<uint32_t>(state + 12, 0);
    store<uint32_t>(state + 8, 0);
    store<uint32_t>(state + 16, static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerNumber))));
    store<uint8_t>(state + 88, 0);
    store<uint32_t>(state + 44, 0);
    store<uint32_t>(state + 40, 0);
    store<float>(state + 72, 0.0f);
    store<float>(state + 68, 0.0f);
    store<float>(state + 64, 0.0f);
    store<float>(state + 60, 0.0f);
    store<float>(state + 56, 0.0f);
    store<float>(state + 52, 0.0f);
    store<float>(state + 36, 0.0f);
    store<float>(state + 32, 0.0f);
    store<uint32_t>(state + 100, 0);
    store<uint32_t>(state + 80, 0);
    store<uint32_t>(state + 76, 0);
    store<uint32_t>(state + 84, 0);
    store<uint8_t>(state + 89, 0);
    store<uint32_t>(state + 48, load<uint32_t>(ai + kAiValue));
    store<float>(state + 108, call_game<float>(kSpeedFactor, player));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F5714, player_init_action_state, game::player::player_init_action_state)
VS2_GAME_FUNCTION(0x0C0F5790, player_reset_action_slot_state, game::player::player_reset_action_slot_state)
