// The facing and state update of a motion record (its action byte is +0xCC, its stance byte +0xCD): a
// heading chosen from the action and stance, and the point one unit ahead of the record's position in that direction.
#include <cstdint>

#include "abi.h"
#include "camera/camera_record.h"
#include "guest.h"
#include "math/fsca.h"
#include "math/functions.h"
#include "player/fields.h"
#include "player/functions.h"
#include "player/motion/functions.h"
#include "player/team/functions.h"
#include "player/zones/functions.h"

namespace vs2::game::player {

// The heading (stored at +0x60 and +0xC8) is, for action 1, the direction from the match owner (player number at
// state +0xB0) to the world's tracked record (world +0x3898, its point at +0x08/+0x10); for actions 30 and 31, the
// direction from the owner to the player its AI names at +0x1F4; for stances 7 and 8, player_queue_angle's angle; otherwise
// the reverse of the direction from the record's position (+0x00, +0x08) to its point ahead (+0x18, +0x20). The point
// ahead is then set to the position plus (sin, cos) of the heading.
void motion_record_update_facing(uint32_t record, ContextPointer context) {
    camera::CameraRecord& cam = camera::camera_record(record);
    constexpr uint32_t kStateOwner = 0xB0;         // word of the match state: a player number
    constexpr uint32_t kWorldTracked = 0x3898;     // pointer in the world record
    constexpr uint32_t kTrackedX = 0x08, kTrackedZ = 0x10;
    constexpr uint32_t kPlayerAi = 0xD00, kAiNamedPlayer = 0x1F4;
    constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;
    constexpr uint32_t kHalfTurn = 0x8000;

    const MatchContext match(context);
    const uint32_t owner = match.player(static_cast<int32_t>(load<uint32_t>(match.state() + kStateOwner)));
    const uint8_t stance = cam.stance;
    const uint8_t action = cam.action;
    const auto direction = [&](float dx, float dz) { return call::math_atan2_fixed(dx, dz); };

    uint32_t heading;
    if (action == 1) {
        const uint32_t world = match.world();
        const uint32_t tracked = load<uint32_t>(world + kWorldTracked);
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
        heading = static_cast<uint32_t>(call::player_queue_angle(record)) & 0xFFFF;
    } else {
        const float dz = cam.lookAt.z - cam.eye.z;
        const float dx = cam.lookAt.x - cam.eye.x;
        heading = (static_cast<uint32_t>(direction(dx, dz)) + kHalfTurn) & 0xFFFF;
    }
    cam.aimHeading = heading;
    cam.headingCopy = heading;

    const math::SineCosine unit = math::fsca_sin_cos(heading);
    cam.lookAt.x = cam.eye.x + unit.sin;
    cam.lookAt.z = cam.eye.z + unit.cos;
}

// The per-frame state update of a motion record: clears its flags, then - unless the options record (context +0x0C)
// has 2 at its u8 +0x09 and the action byte is 24..27, which hands the record to the routine at 0C0B9DEA - picks its
// stance and facing and sets state 10. Both endings are tail jumps.
void motion_record_update_state(uint32_t record, ContextPointer context) {
    constexpr uint32_t kCtxOptions = 0x0C, kOptionsMode = 0x09;
    constexpr int32_t kState = 10;

    bool special = false;
    call::player_clear_flags(record);
    if (load<uint8_t>(load<uint32_t>(context.address + kCtxOptions) + kOptionsMode) == 2) {
        const int32_t action = camera::camera_record(record).action;
        special = !(action > 27) && action >= 24;
    }
    if (!special) {
        call::player_choose_stance(record);
        call::motion_record_update_facing(record);
    }
    if (special) {
        call::player_reset_state_step.tail(record);
    } else {
        call::player_set_state.tail(record, kState);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B9DA8, motion_record_update_state, game::player::motion_record_update_state)
VS2_GAME_FUNCTION(0x0C0BA93E, motion_record_update_facing, game::player::motion_record_update_facing)
