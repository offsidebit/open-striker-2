// Entering the camera's states: what each one sets up in the record before the per-frame step takes over.
#include <cstdint>
#include <cstring>

#include "camera/functions.h"
#include "abi.h"
#include "camera/camera_record.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "hud/functions.h"
#include "input/functions.h"
#include "libc/runtime.h"
#include "match/functions.h"
#include "math/fsca.h"
#include "math/functions.h"
#include "player/action_word.h"
#include "player/ball/functions.h"
#include "player/context.h"
#include "player/events/functions.h"
#include "player/fields.h"
#include "player/functions.h"
#include "player/motion/functions.h"
#include "player/player.h"
#include "player/team/functions.h"
#include "player/zones/functions.h"
#include "sh4ctx.h"
#include "sound/functions.h"

namespace vs2::game::camera {

using player::MatchContext;
using player::context_word;
using player::float_from_bits;
using player::kCtxOptions;
namespace {

// 16-bit value that a few state entries store at +0x60: the context's +0x18 record's signed 16-bit word at +0x3C,
// offset by 0x8000.
uint32_t heading_word(ContextPointer context) {
    const uint32_t record = load<uint32_t>(context.address + 24);
    return (static_cast<uint32_t>(load<int16_t>(record + 60)) + 32768u) & 0xFFFF;
}

constexpr uint32_t kStateFocus = 176;
constexpr uint32_t kOptionsEntries = 36, kOptionsEntrySize = 36;
constexpr uint32_t kEntryFlag = 24;  // s8
constexpr uint32_t kPlayerSide = 14;   // s8: 0 for the first side

// Defaults written at the end: the aim's target and the blend start at (0, kUp, 0), a pair of distances and a pair of
// pitches.
constexpr float kUp = 0x1.333332p+0f;               // game value 1.19999993

constexpr float kPairAValue = 13.0f;
constexpr float kPairBValue = 6.0f;
constexpr uint32_t kCounterStart = 100;

}  // namespace

// State 5 entry: clear flags, store the heading word at +0x60, set the state.
void enter_state_5(camera::CameraRecord& cam, ContextPointer context) {
    call::camera_clear_follow_flags(cam);
    cam.aimHeading = heading_word(context);
    call::camera_set_state.tail(cam, 5u);
}

// State 7 entry: as state 5.
void enter_state_7(camera::CameraRecord& cam, ContextPointer context) {
    call::camera_clear_follow_flags(cam);
    cam.aimHeading = heading_word(context);
    call::camera_set_state.tail(cam, 7u);
}

// State 6 entry: clear flags and set the state.
void enter_state_6(camera::CameraRecord& cam) {
    call::camera_clear_follow_flags(cam);
    call::camera_set_state.tail(cam, 6u);
}

// State 8 entry: clear flags and set the state.
void enter_state_8(camera::CameraRecord& cam) {
    call::camera_clear_follow_flags(cam);
    call::camera_set_state.tail(cam, 8u);
}

// State 3 or 4 entry: clear flags; state 3 when the record's word +0x78 is set and its float at +0x20 is not above 0
// (the heading word at +0x60 is then left alone), else state 4 with the heading word stored.
void enter_state_3_or_4(camera::CameraRecord& cam, ContextPointer context) {
    call::camera_clear_follow_flags(cam);
    const uint32_t record = load<uint32_t>(context.address + 24);
    uint32_t state = 4;
    if (load<uint32_t>(load<uint32_t>(record) + 120) != 0 && !(load<float>(record + 32) > 0.0f)) {
        state = 3;
    } else {
        cam.aimHeading = heading_word(context);
    }
    call::camera_set_state.tail(cam, state);
}

// camera_enter_focus_player_view @0C0B9DEA: clears the record's flags, marks +93, and by the focus player's options
// entry flag sets +205 to 5 or 6 and the heading (+96, +200) to face the pitch for the focus player's side, puts the
// aim point's x (+24 from +0) at the eye's plus the heading's sine and z (+32 from +8) plus its cosine, then sets
// state 16.
void enter_focus_player_view(camera::CameraRecord& cam, ContextPointer context) {
    const MatchContext ctx(context);
    const uint32_t focus = ctx.player(load<int32_t>(ctx.state() + kStateFocus));
    call::camera_clear_follow_flags(cam);
    cam.limitsEasing = 1;
    const uint32_t entry = context_word(context, kCtxOptions) + kOptionsEntries +
                           kOptionsEntrySize * signed_index(load<int8_t>(focus + kPlayerSide));
    uint32_t angle;
    if (load<int8_t>(entry + kEntryFlag) != 0) {
        cam.stance = 5;
        angle = load<int8_t>(focus + kPlayerSide) == 0 ? 47104 : 18432;
    } else {
        cam.stance = 6;
        angle = load<int8_t>(focus + kPlayerSide) == 0 ? 49152 : 16384;
    }
    angle &= 0xFFFF;
    cam.aimHeading = angle;
    cam.headingCopy = angle;
    const math::SineCosine first = math::fsca_sin_cos(angle);
    const uint32_t keptAngle = angle;
    const float sinKept = first.sin;
    cam.lookAt.x = cam.eye.x + sinKept;
    const math::SineCosine second = math::fsca_sin_cos(keptAngle);
    const float cosKept = second.cos;
    cam.lookAt.z = cam.eye.z + cosKept;
    call::camera_set_state(cam, 16);
}

// Enters state 21 without any preparation.
void enter_period_end_view(camera::CameraRecord& cam) {
    constexpr uint32_t kState = 21;
    call::camera_set_state.tail(cam, kState);
}

// Enters state 12. When the pair of slot records at the front of the match's slot table is in its mode 2 with the two
// slots' kinds (+14) different, and the slot of the player linked to the current state owner is not busy, the
// camera's follow flags are first cleared and its pitch (+84/+88) is reset to 4 and its distance (+120/+124) to 6.
void enter_time_up_view(camera::CameraRecord& cam, ContextPointer context) {
    constexpr uint32_t kState = 12;
    constexpr uint32_t kCtxState = 8, kCtxSlots = 12, kStateOwner = 176, kCtxPlayers = 196;
    constexpr uint32_t kSlotsMode = 9, kSlotsFirst = 36, kSlotSize = 36, kSlotBusy = 24, kSlotKind = 14;
    constexpr uint32_t kFirstKind = 50, kSecondKind = 86;
    constexpr uint8_t kPairMode = 2;
    const float kSlow = float_from_bits(0x40800000);  // 4
    const float kFast = float_from_bits(0x40C00000);  // 6
    {
        const uint32_t slots = load<uint32_t>(context.address + kCtxSlots);
        if (load<uint8_t>(slots + kSlotsMode) == kPairMode &&
            load<int8_t>(slots + kFirstKind) != load<int8_t>(slots + kSecondKind)) {
            const uint32_t owner = load<uint32_t>(load<uint32_t>(context.address + kCtxState) + kStateOwner);
            const uint32_t linked = load<uint32_t>(context.address + kCtxPlayers + 4 * owner);
            const int32_t kind = load<int8_t>(linked + kSlotKind);
            const uint32_t slot = load<uint32_t>(context.address + kCtxSlots) + kSlotsFirst + kSlotSize * kind;
            if (load<int8_t>(slot + kSlotBusy) == 0) {
                call::camera_clear_follow_flags(cam);
                cam.distance = kFast;
                cam.distanceGoal = kFast;
                cam.pitchGoal = kSlow;
                cam.pitch = kSlow;
            }
        }
    }
    call::camera_set_state.tail(cam, kState);
}

// Resets the motion fields (only when flagged) and the turn state, then stores the default parameters.
void enter_free_follow(camera::CameraRecord& cam) {
    if (cam.motionDirty != 0) call::camera_reset_motion(cam);
    call::camera_reset_turn(cam);
    constexpr float kZero = 0.0f;
    cam.blendStart.x = kZero;
    cam.lookAtTarget.x = kZero;
    cam.blendStart.y = kUp;
    cam.lookAtTarget.y = kUp;
    cam.blendStart.z = kZero;
    cam.lookAtTarget.z = kZero;
    cam.distanceGoal = kPairAValue;
    cam.distance = kPairAValue;
    cam.pitch = kPairBValue;
    cam.pitchGoal = kPairBValue;
    cam.state = 1;
    cam.tracking = kCounterStart;
}

// Initialisation for the first state variant: clears motion and turn state, then loads one of two parameter sets
// depending on the halfword at +8 of the context's +0x34 record (1 selects the set with the eye at (5, 1, 42)).
void enter_timed_orbit(camera::CameraRecord& cam, ContextPointer context) {
    constexpr uint32_t kContextModeRecord = 52;       // in the context: record whose halfword at +8 selects the set
    constexpr uint32_t kModeOffset = 8;
    {
        call::camera_reset_motion(cam);
        call::camera_reset_turn(cam);
    }
    if (load<int16_t>(load<uint32_t>(context.address + kContextModeRecord) + kModeOffset) == 1) {
        constexpr float kStartX = 5.0f, kStartY = 1.0f, kStartZ = 42.0f;
        cam.eye.x = kStartX;
        cam.eye.y = kStartY;
        cam.eye.z = kStartZ;
        cam.blendStart.x = kStartX;
        cam.lookAt.x = kStartX;
        cam.lookAtTarget.x = kStartX;
    } else {
        constexpr float kStartX = 18.0f, kStartY = 2.0f, kStartZ = 36.0f;
        cam.eye.x = kStartX;
        cam.eye.y = kStartY;
        cam.eye.z = kStartZ;
        cam.blendStart.x = 0.0f;
        cam.lookAt.x = 0.0f;
        cam.lookAtTarget.x = 0.0f;
    }
    constexpr float kHalf = 0.5f, kBig = 34.0f;
    cam.blendStart.y = kHalf;
    cam.lookAt.y = kHalf;
    cam.lookAtTarget.y = kHalf;
    cam.blendStart.z = kBig;
    cam.lookAt.z = kBig;
    cam.lookAtTarget.z = kBig;
    cam.state = 17;
}

// Initialisation for the second state variant: clears motion and turn state, zeroes three flag bytes, then derives
// the parameters from the record the context's current slot selects (two float scalings and a signed 16-bit angle
// whose sign comes from a byte of that record) and sets fixed values for the rest.
void enter_centre_swoop(camera::CameraRecord& cam, ContextPointer context) {
    constexpr uint32_t kContextCurrent = 24;          // in the context: record whose byte at +8 selects the slot
    constexpr uint32_t kCurrentSlotByte = 8;
    constexpr uint32_t kContextSlotRecords = 76;      // in the context: words indexed by slot
    constexpr uint32_t kRecordWidth = 76, kRecordHeight = 68;        // floats of the slot record that are scaled
    constexpr uint32_t kRecordSide = 48;              // byte of the slot record: selects the sign of the angle
    constexpr float kWidthScale = 0x1.4CCCCCp-1f;     // game value 0.649999976
    constexpr float kHeightScale = 0x1.B33332p-1f;    // game value 0.849999964
    constexpr float kRate = 0x1.999998p+0f;          // game value 1.5999999
    constexpr int32_t kAngle = 8192;
    // The record is read in the delay slot of the first call, before the reset runs.
    const uint32_t current = load<uint32_t>(context.address + kContextCurrent);
    const uint32_t slot = load<uint8_t>(current + kCurrentSlotByte);
    const uint32_t record = load<uint32_t>(context.address + kContextSlotRecords + 4 * slot);
    call::camera_reset_motion(cam);
    call::camera_reset_turn(cam);
    cam.motionDirty = 0;
    cam.state = 0;
    cam.targetKnownFrames = 0;
    const float scaledWidth = load<float>(record + kRecordWidth) * kWidthScale;
    cam.blendStart.x = scaledWidth;
    cam.lookAt.x = scaledWidth;
    cam.lookAtTarget.x = scaledWidth;
    const float scaledHeight = load<float>(record + kRecordHeight) * kHeightScale;
    cam.blendStart.z = scaledHeight;
    cam.lookAt.z = scaledHeight;
    cam.lookAtTarget.z = scaledHeight;

    const auto signedAngle = [&]() { return load<int8_t>(record + kRecordSide) == 0 ? kAngle : -kAngle; };
    uint32_t angle;
    if (signedAngle() < 0) {
        angle = 0u - (static_cast<uint32_t>(0 - signedAngle()) & 0xFFFF);
    } else {
        angle = static_cast<uint32_t>(signedAngle()) & 0xFFFF;
    }
    cam.heading = angle;
    cam.lookAt.y = kRate;
    cam.blendStart.y = kRate;
    cam.lookAtTarget.y = kRate;
    cam.distanceGoal = 9.0f;
    cam.distance = 9.0f;
    cam.pitch = -5.5f;
    cam.pitchGoal = -5.5f;
}

// camera_enter_ball_marker_view @0C078378: camera_reset_motion and camera_reset_turn on the camera, then the
// floats +108/+36 and +116/+44 to 0, +112/+40 to 1.8, +120/+124 to 10, +84/+88 to 5 and the byte +176 to 14.
void enter_ball_marker_view(camera::CameraRecord& cam) {
    constexpr float kTurnRate = 0x1.ccccccp+0f;   // 1.8 (0x3FE66666)
    constexpr float kReach = 10.0f, kStep = 5.0f;
    call::camera_reset_motion(cam);
    call::camera_reset_turn(cam);
    cam.blendStart.x = 0.0f;
    cam.lookAtTarget.x = 0.0f;
    cam.blendStart.y = kTurnRate;
    cam.lookAtTarget.y = kTurnRate;
    cam.blendStart.z = 0.0f;
    cam.lookAtTarget.z = 0.0f;
    cam.distanceGoal = kReach;
    cam.distance = kReach;
    cam.pitch = kStep;
    cam.pitchGoal = kStep;
    cam.state = 14;
}

// camera_enter_timed_track @0C0775E8(camera): resets the camera's motion, puts the eye at (16, 10, 0) and the aim,
// its target and the blend start at (0, 0.5, -30), sets state 19, resets the screen fade and starts fade 3 over 80
// frames (a tail call).
void enter_timed_track(camera::CameraRecord& cam) {
    call::camera_reset_motion(cam);
    cam.eye.x = 16.0f;
    cam.eye.y = 10.0f;
    cam.eye.z = 0.0f;
    cam.blendStart = cam.lookAt = cam.lookAtTarget = {0.0f, 0.5f, -30.0f};
    cam.state = 19;
    call::screen_fade_reset();
    call::screen_fade_start.tail(3u, 80u);
}

// camera_enter_timed_shots @0C077870(camera): resets the camera's motion and turn state, then puts the eye at
// (5, 20, 25) and the aim, its target and the blend start at (0, 1.5, -40), and sets state 22.
void enter_timed_shots(camera::CameraRecord& cam) {
    call::camera_reset_motion(cam);
    call::camera_reset_turn(cam);
    cam.blendStart = cam.lookAt = cam.lookAtTarget = {0.0f, 1.5f, -40.0f};
    cam.eye.x = 5.0f;
    cam.eye.y = 20.0f;
    cam.eye.z = 25.0f;
    cam.state = 22;
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C07808C, camera_enter_state_5, game::camera::enter_state_5)
VS2_GAME_FUNCTION(0x0C0781F6, camera_enter_state_7, game::camera::enter_state_7)
VS2_GAME_FUNCTION(0x0C0780D2, camera_enter_state_6, game::camera::enter_state_6)
VS2_GAME_FUNCTION(0x0C077FDA, camera_enter_state_3_or_4, game::camera::enter_state_3_or_4)
VS2_GAME_FUNCTION(0x0C0782F2, camera_enter_state_8, game::camera::enter_state_8)
VS2_GAME_FUNCTION(0x0C0B9DEA, camera_enter_focus_player_view, game::camera::enter_focus_player_view)
VS2_GAME_FUNCTION(0x0C0B9F40, camera_enter_period_end_view, game::camera::enter_period_end_view)
VS2_GAME_FUNCTION(0x0C0B9ED0, camera_enter_time_up_view, game::camera::enter_time_up_view)
VS2_GAME_FUNCTION(0x0C07725A, camera_enter_timed_orbit, game::camera::enter_timed_orbit)
VS2_GAME_FUNCTION(0x0C077CA4, camera_enter_centre_swoop, game::camera::enter_centre_swoop)
VS2_GAME_FUNCTION(0x0C077F18, camera_enter_free_follow, game::camera::enter_free_follow)
VS2_GAME_FUNCTION(0x0C078378, camera_enter_ball_marker_view, game::camera::enter_ball_marker_view)
VS2_GAME_FUNCTION(0x0C0775E8, camera_enter_timed_track, game::camera::enter_timed_track)
VS2_GAME_FUNCTION(0x0C077870, camera_enter_timed_shots, game::camera::enter_timed_shots)
