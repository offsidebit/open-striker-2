// Setting a player's position: blends towards the requested position over a few steps, then limits the x coordinate; and the store of a point
// mirrored into the world record.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

// Offsets in the player: three-float groups are (x, y, z) at +0, +4, +8 from the base given.
constexpr uint32_t kPosition = 36;  // current position (+0x24)
constexpr uint32_t kBlendStart = 108;  // position the blend starts from (+0x6C)
constexpr uint32_t kBlendOffset = 144;  // offset added to the start position (+0x90)
constexpr uint32_t kBlendMode = 102;  // byte: 0 = no blend, 2 = long blend, 3 = short blend, else medium
constexpr uint32_t kBlendStep = 104;  // float: blend progress, in steps
constexpr uint32_t kClampFlag = 92;  // byte: when non-zero the x clamp is limited to certain contexts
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
    const int8_t mode = load<int8_t>(player + kBlendMode);
    if (mode == 0) {
        store<float>(player + kBlendStart, x);
        store<float>(player + kPosition, x);
        store<float>(player + kBlendStart + 8, z);
        store<float>(player + kPosition + 8, z);
        store<float>(player + kBlendStart + 4, y);
        store<float>(player + kPosition + 4, y);
    } else {
        float startX, startY, startZ, length;
        if (load<uint8_t>(player + kBlendMode) != kModeShort) {
            startX = load<float>(player + kBlendStart) + load<float>(player + kBlendOffset);
            startZ = load<float>(player + kBlendStart + 8) + load<float>(player + kBlendOffset + 8);
            startY = load<float>(player + kBlendStart + 4) + load<float>(player + kBlendOffset + 4);
            length = load<uint8_t>(player + kBlendMode) == kModeLong ? kLongSteps : kMediumSteps;
        } else {
            startX = load<float>(player + kBlendStart);
            startZ = load<float>(player + kBlendStart + 8);
            startY = load<float>(player + kBlendStart + 4);
            length = kShortSteps;
        }
        const float step = load<float>(player + kBlendStep);
        store<float>(player + kPosition, ((length - step) * startX + x * step) / length);
        const float stepZ = load<float>(player + kBlendStep);
        store<float>(player + kPosition + 8, ((length - stepZ) * startZ + z * stepZ) / length);
        const float stepY = load<float>(player + kBlendStep);
        store<float>(player + kPosition + 4, ((length - stepY) * startY + y * stepY) / length);
        const float next = load<float>(player + kBlendStep) + 1.0f;
        store<float>(player + kBlendStep, next);
        if (next > length) {
            store<float>(player + kBlendStep, 0.0f);
            store<uint8_t>(player + kBlendMode, 0);
        }
    }

    if (load<int8_t>(player + kClampFlag) != 0) {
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
        const float current = load<float>(player + kPosition);
        if (high > current) {
            clamped = high;
        } else if (current > low) {
            clamped = low;
        } else {
            clamped = load<float>(player + kPosition);
        }
    } else {
        const float current = load<float>(player + kPosition);
        if (low > current) {
            clamped = low;
        } else if (load<float>(player + kPosition) > high) {
            clamped = high;
        } else {
            clamped = load<float>(player + kPosition);
        }
    }
    store<float>(player + kPosition, clamped);
}

// Stores the point (x, z) in the record at +28/+32, mirrors it into the world record (+14692/+14696) and refreshes the
// motion values of both teams.
void player_store_pos_xy(uint32_t record, float x, float z, ContextPointer context) {
    constexpr uint32_t kRecordX = 28, kRecordZ = 32;
    constexpr uint32_t kWorldX = 14692, kWorldZ = 14696;
    constexpr uint32_t kCalcMotionSpeed = 0x0C0FFE22;  // player_calc_motion_speed(team record)
    constexpr uint32_t kTeamCount = 2;
    constexpr uint32_t kSavedBytes = 16;  // three saved registers and the return address
    const MatchContext ctx(context);
    store<float>(record + kRecordX, x);
    store<float>(record + kRecordZ, z);
    store<float>(ctx.world() + kWorldX, load<float>(record + kRecordX));
    store<float>(ctx.world() + kWorldZ, load<float>(record + kRecordZ));
    const GuestFrame frame(kSavedBytes);
    for (uint32_t team = 0; team < kTeamCount; ++team) {
        call_game<void>(kCalcMotionSpeed, ctx.team(static_cast<int32_t>(team)));
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C079B6A, player_set_position, game::player::set_position)
VS2_GAME_FUNCTION(0x0C0F25F8, player_store_pos_xy, game::player::player_store_pos_xy)
