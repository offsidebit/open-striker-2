// Averages of the axis steps of four role players of a team.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kStepAxis = 0x0C0C9896;  // player_step_axis(owner, level) -> float

// Team record fields.
constexpr uint32_t kFixedRoles = 124;       // s8: 0 = roles come from the formation tables
constexpr uint32_t kRoleSlots = 157;        // s8 player indices for roles 0, 1, 3, 4 (when +124 is set)
constexpr uint32_t kCodeOfRole = 382;       // s8 codes for roles 0, 1, 3, 4 (formation tables)
constexpr uint32_t kCellOfCode = 336;       // s8 per code - 47
constexpr uint32_t kMemberOfCell = 347;     // s8 per cell
constexpr uint32_t kMembers = 4;            // words: player indices
constexpr uint32_t kLevel = 688;            // s8, passed to every step
constexpr uint32_t kPlayerOwner = 0xD00;

}  // namespace

// Evaluates player_step_axis(owner, level) for the owners of the roles 0, 1, 3 and 4 (formation table codes
// +382/+383/+385/+386, or the fixed indices +157/+158/+160/+161) and stores the averages of roles 1 and 3, 1 and 0,
// and 3 and 4 into the three floats `outA`, `outB`, `outC`.
void team_role_axis_means(uint32_t team, uint32_t outA, uint32_t outB, uint32_t outC, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 36;  // r12, r13, fr13..fr15, pr and three saved arguments
    const GuestFrame frame(kFrameBytes);
    // The original keeps the three output addresses in its frame across the calls.
    store<uint32_t>(frame[4], outA);
    store<uint32_t>(frame[8], outB);
    store<uint32_t>(frame[0], outC);

    const bool fromTables = load<int8_t>(team + kFixedRoles) == 0;
    const auto step = [&](uint32_t role) {
        uint32_t index;
        if (fromTables) {
            const int32_t code = load<int8_t>(team + kCodeOfRole + role);
            const int32_t cell = load<int8_t>(team + kCellOfCode + static_cast<uint32_t>(code - 47));
            const int32_t member = load<int8_t>(team + kMemberOfCell + static_cast<uint32_t>(cell));
            index = load<uint32_t>(team + kMembers + 4 * static_cast<uint32_t>(member));
        } else {
            index = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(team + kRoleSlots + role)));
        }
        const uint32_t player = load<uint32_t>(context.address + 0xC4 + 4 * index);  // MatchContext::player
        const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
        return call_game<float>(kStepAxis, owner, static_cast<int32_t>(load<int8_t>(team + kLevel)));
    };
    const float role0 = step(0);
    const float role1 = step(1);
    const float role3 = step(3);
    const float role4 = step(4);
    store<float>(outA, (role1 + role3) / 2.0f);
    store<float>(outB, (role1 + role0) / 2.0f);
    store<float>(outC, (role3 + role4) / 2.0f);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C101C9E, team_role_axis_means, game::player::team_role_axis_means)
