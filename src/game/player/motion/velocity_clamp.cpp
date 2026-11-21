// Per-step velocity update: clamps the displacement towards the target to a state-dependent length and applies it.
#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kStateOffset = 176;              // byte: movement state
constexpr uint32_t kTargetKnownOffset = 95;         // byte: below 2 means the previous position must be reset
constexpr uint32_t kPrevious = 0;                   // x, y, z floats: position before the step
constexpr uint32_t kTarget = 48;                    // x, y, z floats: requested position
constexpr uint32_t kClamped = 72;                   // x, y, z floats: the clamped displacement (+0x48, +0x4C, +0x50)
constexpr uint32_t kClampTable = 0x0C12C1D0;        // parameter table handed to the clamp
constexpr uint32_t kClampFunction = 0x0C07A590;     // vec_clamp_length3(player, table, &x, &y, fr4 = limit, dx, dy, dz);
                                                    // its fifth integer argument (&z) is passed on the stack
constexpr float kTinyLimit = 0x1.0c6f7ap-20f;       // game value 9.99999997e-07 (states 10, 16, 5, 9)
constexpr float kNormalLimit = 0x1.47ae14p-2f;      // game value 0.319999993

}  // namespace

// Applies the displacement towards the target: when the "known" byte is below 2 the previous position is first set
// to the target (and the displacement cleared); the displacement (target - previous) is clamped to a limit that is
// tiny for states 5, 9, 10 and 16 and about 0.32 otherwise, and the clamped vector is added to the previous
// position.
void clamp_velocity(uint32_t player) {
    const int32_t state = load<int8_t>(player + kStateOffset);
    if (load<int8_t>(player + kTargetKnownOffset) < 2) {
        const float zero = 0.0f;
        store<float>(player + kClamped + 8, zero);
        store<float>(player + kClamped + 4, zero);
        store<float>(player + kClamped, zero);
        store<float>(player + kPrevious, load<float>(player + kTarget));
        store<float>(player + kPrevious + 4, load<float>(player + kTarget + 4));
        store<float>(player + kPrevious + 8, load<float>(player + kTarget + 8));
    }
    const float dx = load<float>(player + kTarget) - load<float>(player + kPrevious);
    const float dy = load<float>(player + kTarget + 4) - load<float>(player + kPrevious + 4);
    const float dz = load<float>(player + kTarget + 8) - load<float>(player + kPrevious + 8);
    const uint32_t code = static_cast<uint8_t>(state);
    const bool tiny = code == 10 || code == 16 || code == 5 || code == 9;
    const float limit = tiny ? kTinyLimit : kNormalLimit;
    {
        GuestFrame frame(12);  // saved register, return address and the stack argument
        store<uint32_t>(frame[0], player + kClamped + 8);
        call_game<void>(kClampFunction, player, kClampTable, player + kClamped, player + kClamped + 4, limit, dx, dy,
                        dz);
    }
    store<float>(player + kPrevious, load<float>(player + kPrevious) + load<float>(player + kClamped));
    store<float>(player + kPrevious + 4, load<float>(player + kPrevious + 4) + load<float>(player + kClamped + 4));
    store<float>(player + kPrevious + 8, load<float>(player + kPrevious + 8) + load<float>(player + kClamped + 8));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07A2A8, player_step_toward_target_clamped, game::player::clamp_velocity)
