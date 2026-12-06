// The two animation-step offsets of a player (player_anim_step_helper): from the team record's scales and the
// player's row in two of the small byte tables (player_table_byte_as_float).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {

// For the player whose record address is the word at `holder`: `*first` = -(team +52 * table(2, row, 3)), or 4 times
// the team's +72 when the team's mode byte (+60 when that offset is beyond 4 x +72, else +61) is 3; `*second` =
// -(team +52 * table(3, row, 3)). The row is the AI record's s8 +19; the products are also multiplied by 1.0 and the
// 4 x +72 is added to 0.0, as the original does.
void anim_step_helper(uint32_t holder, uint32_t first, uint32_t second, ContextPointer context) {
    constexpr uint32_t kTableByteAsFloat = 0x0C0C96EA;   // player_table_byte_as_float(kind, row, column) -> float
    constexpr uint32_t kCtxTeams = 76, kPlayerTeam = 14, kPlayerAi = 3328, kAiRow = 19;
    constexpr uint32_t kTeamScale = 52, kTeamReach = 72, kTeamModeBeyond = 60, kTeamModeWithin = 61;
    constexpr int32_t kColumn = 3, kModeReach = 3;
    constexpr float kReachFactor = 4.0f, kOne = 1.0f, kZero = 0.0f;
    const GuestFrame frame(28);   // r12, r13, fr14, fr15, pr and two saved pointers
    store<uint32_t>(frame[4], first);
    store<uint32_t>(frame[0], second);
    const uint32_t player = load<uint32_t>(holder);
    const int32_t teamIndex = load<int8_t>(player + kPlayerTeam);
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t team = load<uint32_t>(context.address + kCtxTeams + 4 * static_cast<uint32_t>(teamIndex));
    const auto row = [&] { return static_cast<int32_t>(load<int8_t>(ai + kAiRow)); };
    const float a = call_game<float>(kTableByteAsFloat, 2, row(), kColumn);
    float offset = -(load<float>(team + kTeamScale) * a * kOne);
    const float b = call_game<float>(kTableByteAsFloat, 3, row(), kColumn);
    const float other = load<float>(team + kTeamScale) * b * kOne;
    const float reach = kReachFactor * load<float>(team + kTeamReach) + kZero;
    const int8_t mode = load<int8_t>(team + (offset > reach ? kTeamModeBeyond : kTeamModeWithin));
    if (mode == kModeReach) offset = kReachFactor * load<float>(team + kTeamReach) + kZero;
    store<float>(load<uint32_t>(frame[4]), offset);
    store<float>(load<uint32_t>(frame[0]), -other);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0CA338, player_anim_step_helper, game::player::anim_step_helper)
