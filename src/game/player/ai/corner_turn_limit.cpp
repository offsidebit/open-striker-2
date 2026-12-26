// Turn limits of a player near a pitch corner: for a point (x, z) more than 28.07 from the centre line, selects the
// turn state words (+160 value, +164 mode) of the player's record according to the state byte at +165. A point within
// 10 of the corner (+-52.5, 34) uses the near limit -1137, any other the wide limit -2730; the limit is negated on the
// left side (negative x), where the mode is also raised by 2. Returns the limit, or `limit` unchanged when the point
// is not far enough out.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "camera/camera_record.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::player {

using gfx::vector_unit::planar_length_squared;
namespace {

constexpr float kSideLimitX = 0x1.c11eb8p+4f;  // |x| beyond which the corner rules apply (28.07)
constexpr float kCornerX = 52.5f, kCornerZ = 34.0f;
constexpr float kCornerRadiusSquared = 100.0f;

constexpr int32_t kNearLimit = -1137, kWideLimit = -2730;
constexpr uint32_t kNearMode = 7, kWideMode = 6;
constexpr uint32_t kCornerValue = 240, kBlockedValue = 60, kDefaultValue = 90, kFarValue = 120;

}  // namespace

int32_t turn_limit_near_corner(uint32_t record, int32_t limit, float x, float z) {
    camera::CameraRecord& cam = camera::camera_record(record);
    if (!(std::fabs(x) > kSideLimitX)) return limit;
    const float cornerX = x > 0.0f ? kCornerX : -kCornerX;

    const float squared = planar_length_squared(x - cornerX, z - kCornerZ);

    const uint8_t state = static_cast<uint8_t>(cam.appliedTurnMode);
    if (kCornerRadiusSquared > squared) {
        limit = kNearLimit;
        uint32_t value = kDefaultValue;
        switch (state) {
            case 6:
            case 8:
                if (cam.state == 3) value = kCornerValue;
                break;
            case 14: value = kCornerValue; break;
            case 10:
            case 11:
            case 12:
            case 13: value = kBlockedValue; break;
            default: break;
        }
        cam.turnTimer = value;
        cam.turnMode = kNearMode;
    } else {
        limit = kWideLimit;
        const bool cornerState = state == 14 || state == 10 || state == 11 || state == 12 || state == 13;
        cam.turnTimer = cornerState ? kCornerValue : kFarValue;
        cam.turnMode = kWideMode;
    }

    if (0.0f > x) {
        limit = -limit;
        cam.turnMode = static_cast<int8_t>(cam.turnMode + 2);
    }
    return limit;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C079298, player_turn_limit_near_corner, game::player::turn_limit_near_corner)
