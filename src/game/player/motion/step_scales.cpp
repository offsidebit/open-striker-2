// Step scale updates of a player's team record.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kStepAxis = 0x0C0C9896;  // player_step_axis(team, axis) -> float

}  // namespace

// Refreshes the four step scale floats of the player's team record (+464/+468 and their copies or successors at
// +456/+460) from the speed float (+52) of the slot's record. When the record's byte +8 is the player's own slot
// index (+14), the team's type byte (+17) and the slot's state byte (+128) choose a scale kind (3 or 4, else none)
// and the scales are the speed times the team float at +280 + 4 * kind and +324 + 4 * kind (or +64 of the slot for the
// special states); with no kind they are the speed times the team floats at +300/+304 stepped through
// player_step_axis. For another slot's record the floats +388/+384 are used the same way.
void player_update_step_scales(uint32_t source, uint32_t player, ContextPointer context) {
    constexpr uint32_t kPlayerSlot = 14, kPlayerTeam = 3328, kSourceSlot = 8;
    constexpr uint32_t kCtxSlots = 76, kTeamType = 17, kSlotState = 128, kSlotSpeed = 52, kSlotAlt = 64;
    constexpr uint32_t kTeamScaleA = 280, kTeamScaleB = 324;
    constexpr uint32_t kTeamX = 464, kTeamXCopy = 456, kTeamZ = 468, kTeamZCopy = 460;
    constexpr uint32_t kTeamStepA = 300, kTeamStepB = 304, kTeamOtherA = 388, kTeamOtherB = 384;
    constexpr uint32_t kFrameBytes = 16;  // three saved registers and the return address
    const float kSpecial = float_from_bits(0x41C8CCCC);  // 25.1
    const GuestFrame frame(kFrameBytes);
    const int32_t slot_index = load<int8_t>(player + kPlayerSlot);
    const uint32_t team = load<uint32_t>(player + kPlayerTeam);
    const uint32_t slot = load<uint32_t>(context.address + kCtxSlots + 4 * static_cast<uint32_t>(slot_index));

    const auto step = [&](uint32_t from, uint32_t axis, uint32_t x_out, uint32_t z_out) {
        store<float>(team + x_out, load<float>(slot + kSlotSpeed) * load<float>(team + from));
        store<float>(team + z_out, call_game<float>(kStepAxis, team, axis));
    };
    if (slot_index != static_cast<int32_t>(load<uint8_t>(source + kSourceSlot))) {
        step(kTeamOtherA, 5, kTeamX, kTeamZ);
        step(kTeamOtherB, 4, kTeamXCopy, kTeamZCopy);
        return;
    }

    const uint8_t team_type = static_cast<uint8_t>(load<int8_t>(team + kTeamType));
    const int8_t state = load<int8_t>(slot + kSlotState);
    int32_t kind = 0;
    if (state == 4) {
        if (team_type == 3 || team_type == 4) kind = 3;
    } else if (team_type == 15 || team_type == 16) {
        kind = 3;
    } else if (team_type == 19 || team_type == 20) {
        kind = 4;
    }
    if (kind == 0) {
        step(kTeamStepA, 5, kTeamX, kTeamZ);
        step(kTeamStepB, 6, kTeamXCopy, kTeamZCopy);
        return;
    }
    const uint32_t offset = 4 * static_cast<uint32_t>(kind);
    store<float>(team + kTeamX, load<float>(slot + kSlotSpeed) * load<float>(team + kTeamScaleA + offset));
    store<float>(team + kTeamXCopy, load<float>(team + kTeamX));
    float factor;
    float speed;
    if (load<int8_t>(slot + kSlotState) == 3 && (team_type == 15 || team_type == 16)) {
        speed = load<float>(slot + kSlotAlt + 4 * (team_type == 15 ? 0u : 1u));
        factor = kSpecial;
    } else {
        speed = load<float>(slot + kSlotSpeed);
        factor = load<float>(team + kTeamScaleB + offset);
    }
    store<float>(team + kTeamZ, speed * factor);
    store<float>(team + kTeamZCopy, load<float>(team + kTeamZ));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0EFF76, player_update_step_scales, game::player::player_update_step_scales)
