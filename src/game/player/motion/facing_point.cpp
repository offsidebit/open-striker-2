// The facing and state update of a motion record (its action byte is +0xCC, its stance byte +0xCD): a
// heading chosen from the action and stance, and the point one unit ahead of the record's position in that direction.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/fields.h"

namespace vs2::game::player {

// The heading (stored at +0x60 and +0xC8) is, for action 1, the direction from the match owner (player number at
// state +0xB0) to the world's tracked record (world +0x3898, its point at +0x08/+0x10); for actions 30 and 31, the
// direction from the owner to the player its AI names at +0x1F4; for stances 7 and 8, sub_0c0ba760's angle; otherwise
// the reverse of the direction from the record's position (+0x00, +0x08) to its point ahead (+0x18, +0x20). The point
// ahead is then set to the position plus (sin, cos) of the heading.
void motion_record_update_facing(uint32_t record, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 40;  // r11..r13, pr and six local words
    constexpr uint32_t kStanceAngle = 0x0C0BA760;  // sub_0c0ba760(record) -> angle
    constexpr uint32_t kStateOwner = 0xB0;         // word of the match state: a player number
    constexpr uint32_t kWorldTracked = 0x3898;     // pointer in the world record
    constexpr uint32_t kTrackedX = 0x08, kTrackedZ = 0x10;
    constexpr uint32_t kPlayerAi = 0xD00, kAiNamedPlayer = 0x1F4;
    constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;
    constexpr uint32_t kRecordX = 0x00, kRecordZ = 0x08;
    constexpr uint32_t kRecordAheadX = 0x18, kRecordAheadZ = 0x20;
    constexpr uint32_t kRecordHeading = 0x60, kRecordHeadingCopy = 0xC8;
    constexpr uint32_t kRecordAction = 0xCC, kRecordStance = 0xCD;  // u8
    constexpr uint32_t kHalfTurn = 0x8000;

    const GuestFrame frame(kFrameBytes);
    const MatchContext match(context);
    const uint32_t owner = match.player(static_cast<int32_t>(load<uint32_t>(match.state() + kStateOwner)));
    const uint8_t stance = load<uint8_t>(record + kRecordStance);
    const uint8_t action = load<uint8_t>(record + kRecordAction);
    const auto direction = [&](float dx, float dz) {
        return call_game<int32_t>(load<uint32_t>(context.address), dx, dz);
    };

    uint32_t heading;
    if (action == 1) {
        const uint32_t world = match.world();
        store<uint32_t>(frame[12], world);  // locals the original keeps in its frame
        const uint32_t tracked = load<uint32_t>(world + kWorldTracked);
        store<uint32_t>(frame[0], tracked);
        const float dz = load<float>(tracked + kTrackedZ) - load<float>(owner + kPlayerZ);
        const float dx = load<float>(tracked + kTrackedX) - load<float>(owner + kPlayerX);
        heading = static_cast<uint16_t>(direction(dx, dz));
    } else if (action == 30 || action == 31) {
        const uint32_t ai = load<uint32_t>(owner + kPlayerAi);
        const uint32_t named = match.player(static_cast<int32_t>(load<uint32_t>(ai + kAiNamedPlayer)));
        const float dz = load<float>(named + kPlayerZ) - load<float>(owner + kPlayerZ);
        const float dx = load<float>(named + kPlayerX) - load<float>(owner + kPlayerX);
        heading = static_cast<uint16_t>(direction(dx, dz));
    } else if (stance == 8 || stance == 7) {
        heading = call_game<uint32_t>(kStanceAngle, record) & 0xFFFF;
    } else {
        const float dz = load<float>(record + kRecordAheadZ) - load<float>(record + kRecordZ);
        const float dx = load<float>(record + kRecordAheadX) - load<float>(record + kRecordX);
        heading = (static_cast<uint32_t>(direction(dx, dz)) + kHalfTurn) & 0xFFFF;
    }
    store<uint32_t>(record + kRecordHeading, heading);
    store<uint32_t>(record + kRecordHeadingCopy, heading);

    const math::SineCosine unit = math::fsca_sin_cos(heading);
    store<float>(record + kRecordAheadX, load<float>(record + kRecordX) + unit.sin);
    store<float>(record + kRecordAheadZ, load<float>(record + kRecordZ) + unit.cos);
}

// The per-frame state update of a motion record: clears its flags, then - unless the options record (context +0x0C)
// has 2 at its u8 +0x09 and the action byte is 24..27, which hands the record to the routine at 0C0B9DEA - picks its
// stance and facing and sets state 10. Both endings are tail jumps.
void motion_record_update_state(uint32_t record, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 8;  // r13 and pr
    constexpr uint32_t kClearFlags = 0x0C076FE4;     // player_clear_flags(record)
    constexpr uint32_t kChooseStance = 0x0C0BA7F4;   // player_choose_stance(record)
    constexpr uint32_t kUpdateFacing = 0x0C0BA93E;   // motion_record_update_facing(record)
    constexpr uint32_t kSetState = 0x0C076ED4;       // player_set_state(record, state)
    constexpr uint32_t kSpecialActions = 0x0C0B9DEA; // the update for actions 24..27 in options mode 2
    constexpr uint32_t kCtxOptions = 0x0C, kOptionsMode = 0x09;
    constexpr uint32_t kRecordAction = 0xCC;
    constexpr int32_t kState = 10;

    bool special = false;
    {
        const GuestFrame frame(kFrameBytes);
        call_game<void>(kClearFlags, record);
        if (load<uint8_t>(load<uint32_t>(context.address + kCtxOptions) + kOptionsMode) == 2) {
            const int32_t action = load<uint8_t>(record + kRecordAction);
            special = !(action > 27) && action >= 24;
        }
        if (!special) {
            call_game<void>(kChooseStance, record);
            call_game<void>(kUpdateFacing, record);
        }
    }
    if (special) {
        tail_call_game<void>(kSpecialActions, record);
    } else {
        tail_call_game<void>(kSetState, record, kState);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B9DA8, motion_record_update_state, game::player::motion_record_update_state)
VS2_GAME_FUNCTION(0x0C0BA93E, motion_record_update_facing, game::player::motion_record_update_facing)
