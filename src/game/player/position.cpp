// Setting a player's position: blends towards the requested position over a few steps, then limits the x coordinate; and the store of a point
// mirrored into the world record.
#include "abi.h"
#include "camera/camera_record.h"
#include "guest.h"
#include "player/fields.h"
#include "player/motion/functions.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kModeLong = 2;
constexpr uint32_t kModeShort = 3;
constexpr float kLongSteps = 50.0f;
constexpr float kMediumSteps = 20.0f;
constexpr float kShortSteps = 10.0f;
constexpr uint32_t kContextRules = 52;  // in the context: record whose halfword at +16 is the rules code
constexpr uint32_t kRulesOffset = 16;
constexpr int16_t kRulesFreeKick = 3;
constexpr uint32_t kContextBall = 24;  // in the context: record of the ball
constexpr uint32_t kBallOwnerFlag = 120;  // word at the ball record's first word's +120: 1 selects the clamp
constexpr uint32_t kBallSide = 32;  // float of the ball record: side sign
constexpr float kXLimitLow = -55.5f;  // the x clamp range (game values -55.5 and 55.5)
constexpr float kXLimitHigh = 55.5f;

}  // namespace

// Moves the player's position to (x, y, z): immediately when no blend is active, otherwise one step along a blend
// from the stored start position (plus its offset) to the target, the step counter wrapping to zero (and the blend
// switching off) once it passes the blend's length. Finally the x coordinate is clamped to +-55.5, unless the clamp
// flag is set and the rules or ball state say otherwise.
void set_position(uint32_t player, float x, float y, float z, ContextPointer context) {
    camera::CameraRecord& cam = camera::camera_record(player);
    const int8_t mode = static_cast<int8_t>(cam.blendMode);
    if (mode == 0) {
        cam.blendStart.x = x;
        cam.lookAtTarget.x = x;
        cam.blendStart.z = z;
        cam.lookAtTarget.z = z;
        cam.blendStart.y = y;
        cam.lookAtTarget.y = y;
    } else {
        float startX, startY, startZ, length;
        if (cam.blendMode != kModeShort) {
            startX = cam.blendStart.x + cam.offset.x;
            startZ = cam.blendStart.z + cam.offset.z;
            startY = cam.blendStart.y + cam.offset.y;
            length = cam.blendMode == kModeLong ? kLongSteps : kMediumSteps;
        } else {
            startX = cam.blendStart.x;
            startZ = cam.blendStart.z;
            startY = cam.blendStart.y;
            length = kShortSteps;
        }
        const float step = cam.blendStep;
        cam.lookAtTarget.x = ((length - step) * startX + x * step) / length;
        const float stepZ = cam.blendStep;
        cam.lookAtTarget.z = ((length - stepZ) * startZ + z * stepZ) / length;
        const float stepY = cam.blendStep;
        cam.lookAtTarget.y = ((length - stepY) * startY + y * stepY) / length;
        const float next = cam.blendStep + 1.0f;
        cam.blendStep = next;
        if (next > length) {
            cam.blendStep = 0.0f;
            cam.blendMode = 0;
        }
    }

    if (cam.holding != 0) {
        if (load<int16_t>(load<uint32_t>(context.address + kContextRules) + kRulesOffset) != kRulesFreeKick) return;
        const uint32_t ball = load<uint32_t>(context.address + kContextBall);
        if (load<uint32_t>(load<uint32_t>(ball) + kBallOwnerFlag) != 1) return;
        const float side = load<float>(load<uint32_t>(context.address + kContextBall) + kBallSide);
        const uint32_t selected = side > 0.0f ? 0u : 1u;
        if (selected != 1) return;
    }
    const float low = kXLimitLow;
    const float high = kXLimitHigh;
    float clamped;
    if (low > high) {
        const float current = cam.lookAtTarget.x;
        if (high > current) {
            clamped = high;
        } else if (current > low) {
            clamped = low;
        } else {
            clamped = cam.lookAtTarget.x;
        }
    } else {
        const float current = cam.lookAtTarget.x;
        if (low > current) {
            clamped = low;
        } else if (cam.lookAtTarget.x > high) {
            clamped = high;
        } else {
            clamped = cam.lookAtTarget.x;
        }
    }
    cam.lookAtTarget.x = clamped;
}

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

VS2_GAME_FUNCTION(0x0C079B6A, player_set_position, game::player::set_position)
VS2_GAME_FUNCTION(0x0C0F25F8, player_store_pos_xy, game::player::player_store_pos_xy)
