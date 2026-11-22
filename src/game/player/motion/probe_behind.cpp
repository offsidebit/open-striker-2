// Animation probes started from a point behind another player.
#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {

// Starts the team record's animation probe (player_probe_advance_to_anim_limit, limit 60 frames) from the point 0.9
// units behind the player the team record names (+500), seen from `player`: the direction from `player` to it gives the
// angle, the start point is the other player's position minus 0.9 times the unit vector of that angle.
void player_probe_behind_target(uint32_t player, ContextPointer context) {
    constexpr uint32_t kProbeAdvance = 0x0C068308;  // (probe record, player, angle, limit, x, z)
    constexpr uint32_t kCtxPlayers = 196;
    constexpr uint32_t kPlayerTeamRecord = 3328, kPlayerX = 1136, kPlayerZ = 1144;
    constexpr uint32_t kTeamTarget = 500, kTeamProbe = 628;
    constexpr uint32_t kSinSlot = 0, kCosSlot = 4;
    constexpr uint32_t kFrameBytes = 24;  // three saved registers, the return address and 8 bytes of locals
    const float kBehind = float_from_bits(0xBF666666);  // -0.9
    const float kProbeLimit = float_from_bits(0x42700000);  // 60
    const GuestFrame frame(kFrameBytes);
    const uint32_t team = load<uint32_t>(player + kPlayerTeamRecord);
    const uint32_t target = load<uint32_t>(context.address + kCtxPlayers + 4 * load<uint32_t>(team + kTeamTarget));
    const int32_t angle = static_cast<int16_t>(context_angle(context, load<float>(target + kPlayerX) -
                                                             load<float>(player + kPlayerX),
                                                             load<float>(target + kPlayerZ) -
                                                             load<float>(player + kPlayerZ)));
    const math::SineCosine direction = math::fsca_sin_cos(static_cast<uint32_t>(angle) & 0xFFFF);
    store<float>(frame[kSinSlot], direction.sin);
    store<float>(frame[kCosSlot], direction.cos);
    store<float>(frame[kSinSlot], load<float>(frame[kSinSlot]) * kBehind);
    store<float>(frame[kCosSlot], load<float>(frame[kCosSlot]) * kBehind);
    const float startZ = load<float>(target + kPlayerZ) + load<float>(frame[kCosSlot]);
    const float startX = load<float>(target + kPlayerX) + load<float>(frame[kSinSlot]);
    call_game(kProbeAdvance, team + kTeamProbe, player, angle, kProbeLimit, startX, startZ);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0BC160, player_probe_behind_target, game::player::player_probe_behind_target)
