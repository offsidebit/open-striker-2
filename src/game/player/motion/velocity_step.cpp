// The second tracked point of a player record: its position moves toward a requested position by at most a length
// the caller chooses (player_dispatch_state passes it per state). The same scheme as clamp_velocity
// (velocity_clamp.cpp) on the record's +24 block, with the clamp's parameter table at 0C12C1E0.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTargetKnownOffset = 95;      // byte: below 2 means the position must first be reset
constexpr uint32_t kPosition = 24;               // x, y, z floats: position before the step
constexpr uint32_t kTarget = 36;                 // x, y, z floats: requested position
constexpr uint32_t kClamped = 60;                // x, y, z floats: the clamped displacement
constexpr uint32_t kClampTable = 0x0C12C1E0;     // parameter table handed to the clamp
constexpr uint32_t kClampFunction = 0x0C07A590;  // vec_clamp_length3(player, table, &x, &y, fr4 = limit, dx, dy, dz)
                                                 // with &z pushed as the fifth integer argument

}  // namespace

// When the "known" byte is below 2 the displacement is cleared and the position set to the target. The
// displacement (target - position) is clamped to `limit` by vec_clamp_length3 and added to the position.
void step_toward_target_limited(uint32_t player, float limit) {
    if (load<int8_t>(player + kTargetKnownOffset) < 2) {
        const float zero = 0.0f;
        store<float>(player + kClamped + 8, zero);
        store<float>(player + kClamped + 4, zero);
        store<float>(player + kClamped, zero);
        store<float>(player + kPosition, load<float>(player + kTarget));
        store<float>(player + kPosition + 4, load<float>(player + kTarget + 4));
        store<float>(player + kPosition + 8, load<float>(player + kTarget + 8));
    }
    const float dx = load<float>(player + kTarget) - load<float>(player + kPosition);
    const float dy = load<float>(player + kTarget + 4) - load<float>(player + kPosition + 4);
    const float dz = load<float>(player + kTarget + 8) - load<float>(player + kPosition + 8);
    {
        GuestFrame frame(20);  // saved register, three saved floats and the return address
        const PushedWords pushed{player + kClamped + 8};
        call_game<void>(kClampFunction, player, kClampTable, player + kClamped, player + kClamped + 4, limit, dx, dy,
                        dz);
    }
    store<float>(player + kPosition, load<float>(player + kPosition) + load<float>(player + kClamped));
    store<float>(player + kPosition + 4, load<float>(player + kPosition + 4) + load<float>(player + kClamped + 4));
    store<float>(player + kPosition + 8, load<float>(player + kPosition + 8) + load<float>(player + kClamped + 8));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C079E64, player_step_toward_target_limited, game::player::step_toward_target_limited)
