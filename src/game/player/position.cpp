// The store of a point mirrored into the world record.
#include "abi.h"
#include "camera/camera_record.h"
#include "guest.h"
#include "player/fields.h"
#include "player/motion/functions.h"
#include "player/player.h"

namespace vs2::game::player {

// Stores the point (x, z) in the record at +28/+32, mirrors it into the world record (+14692/+14696) and refreshes the
// motion values of both teams.
void player_store_pos_xy(uint32_t record, float x, float z, ContextPointer context) {
    constexpr uint32_t kRecordX = 28, kRecordZ = 32;
    constexpr uint32_t kWorldX = 14692, kWorldZ = 14696;
    constexpr uint32_t kTeamCount = 2;
    const MatchContext ctx(context);
    store<float>(record + kRecordX, x);
    store<float>(record + kRecordZ, z);
    store<float>(ctx.world() + kWorldX, load<float>(record + kRecordX));
    store<float>(ctx.world() + kWorldZ, load<float>(record + kRecordZ));
    for (uint32_t team = 0; team < kTeamCount; ++team) {
        call::player_calc_motion_speed(ctx.team(static_cast<int32_t>(team)));
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F25F8, player_store_pos_xy, game::player::player_store_pos_xy)
