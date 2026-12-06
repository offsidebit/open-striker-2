// State 11 of the camera record during a goal replay (player/ai/state_dispatch.cpp runs it): while the replay plays
// (a non-zero playback rate), the shot code at +206 (see replay_director.cpp) picks where the camera stands - on the
// ball, on the player of the replayed event, on scripted points or on the shot's player - then the camera classifies
// and smoothly follows its target, steps toward it and player_update_movement finishes the frame. The scripted shot
// 14 drives itself from a table of 44-byte entries and sets its own look-at point.
//
// Pitch coordinates: x runs between the goals, z across the pitch, y up.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/fsca.h"

namespace vs2::game::camera {
namespace {

namespace vu = gfx::vector_unit;

constexpr uint32_t kSetPosition = 0x0C079B6A;       // player_set_position(camera, x, y, z)
constexpr uint32_t kFollowBall = 0x0C0D2000;        // ball_follower_update(camera)
constexpr uint32_t kClassifyTarget = 0x0C0794AE;    // camera_classify_target(camera); reads XMTRX
constexpr uint32_t kSmoothFollow = 0x0C079968;      // camera_smooth_follow(camera, rate)
constexpr uint32_t kStepTowardTarget = 0x0C079E64;  // player_step_toward_target_limited(camera, limit)
constexpr uint32_t kUpdateMovement = 0x0C079F2C;    // player_update_movement(camera); reads XMTRX

// Replay state.
constexpr uint32_t kPlaybackRate = 0x0C29E120;   // s32: 0 while no replay plays; 4 in the slowest playback
constexpr uint32_t kReadPosition = 0x0C29E124;   // s32: frame being played
constexpr uint32_t kReplayFrame = 0x0C29E128;    // s32
constexpr uint32_t kSlowMotion = 0x0C29E140;     // s32
constexpr uint32_t kRecordIndex = 0x0C29E15A;    // u8: goal record being played
constexpr uint32_t kShotPlayer = 0x0C29E169;     // s8: player number of the shot codes 8, 13 and 37
constexpr uint32_t kDisplayClock = 0x0C29E19E;   // u16
constexpr uint32_t kEventCursor = 0x0C29EC68;    // u8: event of the goal record the replay has reached
constexpr uint32_t kGoalRecords = 0x0C29E1A0;    // goal records, 120 bytes each
constexpr uint32_t kGoalRecordSize = 120;
constexpr uint32_t kRecordEventCount = 10;       // s8: the count in its low five bits
constexpr uint32_t kRecordEvents = 24;           // 12-byte events: s16 frame +0, s8 player +2, bitfields +8
constexpr uint32_t kEventSize = 12, kEventPlayer = 2, kEventBits = 8;
constexpr uint32_t kEventKind = 0x0205;          // bitfield: 5 bits from bit 2
constexpr uint32_t kEventMark = 0x0002;          // bitfield: the top 2 bits
// Shot 53's walk from the ball to the match state's player, in 60 steps.
constexpr uint32_t kWalkX = 0x0C2854A0, kWalkZ = 0x0C2854A4;  // floats
constexpr uint32_t kWalkSteps = 0x0C193210;      // s32
constexpr int32_t kWalkStepCount = 60;
// Shot 14's script: 44-byte entries.
constexpr uint32_t kScript = 0x0C140E8C;
constexpr uint32_t kScriptEntrySize = 44;
constexpr uint32_t kScriptTime = 0;      // s16: display clock until which the entry holds
constexpr uint32_t kScriptKind = 2;      // u16: 1 curve (mirrored for the second team), 0 look along the angles
constexpr uint32_t kScriptRate = 4;      // s32: playback rate
constexpr uint32_t kScriptX = 8, kScriptY = 12, kScriptZ = 16;     // floats: the camera position
constexpr uint32_t kScriptStepX = 20, kScriptStepY = 24, kScriptStepZ = 28;  // floats added every frame
constexpr uint32_t kScriptPitch = 32, kScriptYaw = 34, kScriptTurn = 36;    // u16 angles

// The camera record.
constexpr uint32_t kPositionX = 0, kPositionY = 4, kPositionZ = 8;   // floats
constexpr uint32_t kLookX = 24, kLookY = 28, kLookZ = 32;            // floats
constexpr uint32_t kTargetX = 36, kTargetY = 40, kTargetZ = 44;      // floats
constexpr uint32_t kDesiredX = 48, kDesiredY = 52, kDesiredZ = 56;   // floats
constexpr uint32_t kShot = 206, kPreviousShot = 207;  // s8
constexpr uint32_t kShotStep = 208;      // s8
constexpr uint32_t kScriptIndex = 210;   // s16 (the next script entry for shot 14)
constexpr uint32_t kSavedX = 216, kSavedY = 220, kSavedZ = 224;  // floats
constexpr uint32_t kHeld = 232;          // s8

// The match context (r14) and its records.
constexpr uint32_t kCtxWorld = 4, kCtxState = 8, kCtxTeams = 76, kCtxPlayers = 196;
constexpr uint32_t kWorldBall = 14488;
constexpr uint32_t kBallX = 8, kBallY = 12, kBallZ = 16;
constexpr uint32_t kStatePlayer = 124;   // s32: a player number
constexpr uint32_t kTeamMirrored = 192;  // s8: the first team plays the other way
constexpr uint32_t kPlayerFlags = 28;    // word: bit 13 picks the raised camera height
constexpr uint32_t kPlayerX = 1136, kPlayerY = 1140, kPlayerZ = 1144;
constexpr uint32_t kPlayerHeights = 2944;  // record of camera heights; +52 is the one used here
constexpr uint32_t kHeightsCamera = 52;
constexpr uint32_t kRaisedHeight = 0x2000;

constexpr float kHalf = 0.5f;
constexpr float kFollowRate = 0.5f;
constexpr float kStepLimit = 0x1.47ae14p-3f;  // 0.16 (0x3E23D70A)
constexpr float kEyeHeight = 1.5f;

// What follows the placement.
enum class Next {
    Follow,    // classify, follow and step toward the target, then the movement update
    Movement,  // the movement update only
    Done,      // nothing
};

uint32_t world_ball(ContextPointer context) {
    return load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldBall);
}

uint32_t player_record(ContextPointer context, int32_t number) {
    return load<uint32_t>(context.address + kCtxPlayers + 4 * static_cast<uint32_t>(number));
}

void set_position(uint32_t camera, float x, float y, float z) { call_game<void>(kSetPosition, camera, x, y, z); }

Next follow_ball(uint32_t camera) {
    call_game<void>(kFollowBall, camera);
    return Next::Follow;
}

// The event the replay is about to pass: the record's count (its low five bits) minus 2 against the cursor.
bool at_last_event(uint32_t record) {
    const int32_t count = load<int8_t>(record + kRecordEventCount) & 31;
    return count - 2 == static_cast<int32_t>(load<uint8_t>(kEventCursor));
}

uint32_t event_at(uint32_t record, int32_t index) {
    return record + kRecordEvents + static_cast<uint32_t>(index) * kEventSize;
}

// The camera at a player's position and camera height.
void stand_at_player_height(uint32_t camera, uint32_t player) {
    const float z = load<float>(player + kPlayerZ);
    const float y = load<float>(player + kPlayerHeights + kHeightsCamera);
    set_position(camera, load<float>(player + kPlayerX), y, z);
}

// Shot 4: the camera at the player of the event the replay is at (or the one before, until halfway between their
// frames), at eye height or - for a player flagged so - its camera height. At the halfway frame a change of player
// with an event of kind 2 restarts the script index at 1. Events of kind 0 with no mark, and the last event, leave
// the camera to the ball follower.
Next shot_event_player(uint32_t camera, ContextPointer context, uint32_t record) {
    const uint32_t cursor = load<uint8_t>(kEventCursor);
    if ((load<int8_t>(record + kRecordEventCount) & 31) == static_cast<int32_t>(cursor)) return follow_ball(camera);
    const uint32_t current = event_at(record, static_cast<int32_t>(load<uint8_t>(kEventCursor)));
    const uint32_t previous = cursor == 0 ? current : event_at(record, static_cast<int32_t>(cursor) - 1);
    const int32_t previousFrame = load<int16_t>(previous);
    const int32_t gap = load<int16_t>(current) - previousFrame;
    const int32_t halfway = previousFrame + gap / 2;
    const int32_t now = load<int32_t>(kReadPosition);
    const uint32_t event = halfway > now ? previous : current;
    if (halfway == now && load<int8_t>(event + kEventPlayer) != load<int8_t>(previous + kEventPlayer) &&
        bitfield_extract_u32(event + kEventBits, kEventKind) == 2) {
        store<int16_t>(camera + kScriptIndex, 1);
    }
    if (bitfield_extract_u32(event + kEventBits, kEventKind) == 0 &&
        bitfield_extract_u32(event + kEventBits, kEventMark) == 0) {
        return follow_ball(camera);
    }
    const uint32_t player = player_record(context, load<int8_t>(event + kEventPlayer));
    if ((load<uint32_t>(player + kPlayerFlags) & kRaisedHeight) == 0) {
        const float z = load<float>(player + kPlayerZ);
        set_position(camera, load<float>(player + kPlayerX), kHalf, z);
    } else {
        stand_at_player_height(camera, player);
    }
    return Next::Follow;
}

// Shot 53: step 0 puts the camera over the ball and starts the walk there; later steps walk the walk point 1/60 of
// the way from the ball to the match state's player each frame (60 times) and keep the camera on it at eye height;
// the step restarts at the last event.
Next shot_walk_to_player(uint32_t camera, ContextPointer context, uint32_t record) {
    if (load<int8_t>(camera + kShotStep) == 0) {
        const uint32_t ball = world_ball(context);
        set_position(camera, load<float>(ball + kBallX), 1.0f, load<float>(ball + kBallZ));
        store<uint32_t>(kWalkX, load<uint32_t>(world_ball(context) + kBallX));
        store<uint32_t>(kWalkZ, load<uint32_t>(world_ball(context) + kBallZ));
        store<int32_t>(kWalkSteps, 0);
        return Next::Follow;
    }
    const uint32_t player = player_record(
        context, load<int32_t>(load<uint32_t>(context.address + kCtxState) + kStatePlayer));
    const uint32_t ball = world_ball(context);
    const float steps = static_cast<float>(kWalkStepCount);
    const float stepX = (load<float>(player + kPlayerX) - load<float>(ball + kBallX)) / steps;
    const float stepZ = (load<float>(player + kPlayerZ) - load<float>(ball + kBallZ)) / steps;
    if (!(load<int32_t>(kWalkSteps) >= kWalkStepCount)) {
        store<float>(kWalkX, load<float>(kWalkX) + stepX);
        store<float>(kWalkZ, load<float>(kWalkZ) + stepZ);
        store<int32_t>(kWalkSteps, load<int32_t>(kWalkSteps) + 1);
    }
    set_position(camera, load<float>(kWalkX), kEyeHeight, load<float>(kWalkZ));
    if (at_last_event(record)) store<int8_t>(camera + kShotStep, 0);
    return Next::Follow;
}

// Shots 50 and 24: step 0 puts the camera over the ball; later steps stand on the player of the next-to-last event
// (at eye height), or in the slowest playback drift a fifth of the way from the look-at point toward it; the step
// restarts at the last event.
Next shot_last_player(uint32_t camera, ContextPointer context, uint32_t record, int32_t rate) {
    if (load<int8_t>(camera + kShotStep) == 0) {
        const uint32_t ball = world_ball(context);
        set_position(camera, load<float>(ball + kBallX), 1.0f, load<float>(ball + kBallZ));
        return Next::Follow;
    }
    constexpr int32_t kSlowestRate = 4;
    const int32_t last = (load<int8_t>(record + kRecordEventCount) & 31) - 2;
    const uint32_t player = player_record(context, load<int8_t>(event_at(record, last) + kEventPlayer));
    if (rate == kSlowestRate) {
        constexpr float kKeep = 0x1.999998p-1f;    // 0.8 (0x3F4CCCCC)
        constexpr float kMove = 0x1.999998p-3f;    // 0.2 (0x3E4CCCCC)
        constexpr float kLift = 0x1.333332p-2f;    // 0.3 (0x3E999999)
        const float x = kMove * load<float>(player + kPlayerX) + load<float>(camera + kLookX) * kKeep;
        const float z = kKeep * load<float>(camera + kLookZ) + 0.0f;
        const float y = kKeep * load<float>(camera + kLookY) + kLift;
        set_position(camera, x, y, z);
    } else {
        const float z = load<float>(player + kPlayerZ);
        set_position(camera, load<float>(player + kPlayerX), kEyeHeight, z);
    }
    if (at_last_event(record)) store<int8_t>(camera + kShotStep, 0);
    return Next::Follow;
}

// Shot 17: until ten frames before the next-to-last event the camera stands on that event's player (and moves to
// step 2); otherwise, and with fewer than two events, the ball follower places it.
Next shot_scorer(uint32_t camera, ContextPointer context, uint32_t record) {
    const int32_t count = load<int8_t>(record + kRecordEventCount) & 31;
    const uint32_t event = event_at(record, count - 2);
    if (count >= 2 && !(load<int16_t>(event) >= load<int32_t>(kReplayFrame) - 10)) {
        const uint32_t player = player_record(context, load<int8_t>(event + kEventPlayer));
        const float z = load<float>(player + kPlayerZ);
        const float y = load<float>(player + kPlayerY);
        set_position(camera, load<float>(player + kPlayerX), y, z);
        store<int8_t>(camera + kShotStep, 2);
        return Next::Follow;
    }
    return follow_ball(camera);
}

uint32_t script_entry(uint32_t index) { return kScript + index * kScriptEntrySize; }

// The entry before the camera's script index (index - 1, as a 32-bit product).
uint32_t current_script_entry(uint32_t camera) {
    const uint32_t index = static_cast<uint32_t>(load<uint16_t>(camera + kScriptIndex)) - 1;
    return kScript + index * kScriptEntrySize;
}

// Shot 14, a new entry: the camera position (x and z mirrored for a mirrored curve entry when the first team plays
// the other way) goes to the position, the desired position and the saved position, the entry's playback rate is
// set and the index advances; the look-at point is the position turned by the entry's angles, or the ball (which
// also becomes the target) for a curve entry.
void script_start_entry(uint32_t camera, ContextPointer context) {
    const int32_t mirrored = load<int8_t>(load<uint32_t>(context.address + kCtxTeams) + kTeamMirrored);
    const uint32_t entry = script_entry(load<uint16_t>(camera + kScriptIndex));
    float x = load<float>(entry + kScriptX), y = load<float>(entry + kScriptY), z = load<float>(entry + kScriptZ);
    if (load<uint16_t>(entry + kScriptKind) == 1 && static_cast<uint8_t>(mirrored) != 0) {
        x = -x;
        z = -z;
    }
    store<float>(camera + kDesiredX, x);
    store<float>(camera + kPositionX, x);
    store<float>(camera + kSavedX, x);
    store<float>(camera + kDesiredY, y);
    store<float>(camera + kPositionY, y);
    store<float>(camera + kSavedY, y);
    store<float>(camera + kDesiredZ, z);
    store<float>(camera + kPositionZ, z);
    store<float>(camera + kSavedZ, z);

    store<uint32_t>(kPlaybackRate, load<uint32_t>(script_entry(load<uint16_t>(camera + kScriptIndex)) + kScriptRate));
    store<int16_t>(camera + kScriptIndex, static_cast<int16_t>(load<int16_t>(camera + kScriptIndex) + 1));
    if (load<int16_t>(current_script_entry(camera) + kScriptKind) == 0) {
        const math::SineCosine yaw = math::fsca_sin_cos(load<uint16_t>(current_script_entry(camera) + kScriptYaw));
        store<float>(camera + kLookX, load<float>(camera + kPositionX) + yaw.sin);
        const math::SineCosine pitch = math::fsca_sin_cos(load<uint16_t>(current_script_entry(camera) + kScriptPitch));
        store<float>(camera + kLookY, load<float>(camera + kPositionY) + pitch.sin);
        const math::SineCosine yawAgain = math::fsca_sin_cos(load<uint16_t>(current_script_entry(camera) + kScriptYaw));
        store<float>(camera + kLookZ, load<float>(camera + kPositionZ) + yawAgain.cos);
        return;
    }
    store<uint32_t>(camera + kTargetX, load<uint32_t>(world_ball(context) + kBallX));
    store<uint32_t>(camera + kLookX, load<uint32_t>(world_ball(context) + kBallX));
    store<uint32_t>(camera + kTargetY, load<uint32_t>(world_ball(context) + kBallY));
    store<uint32_t>(camera + kLookY, load<uint32_t>(world_ball(context) + kBallY));
    const uint32_t ballZ = load<uint32_t>(world_ball(context) + kBallZ);
    store<uint32_t>(camera + kTargetZ, ballZ);
    store<uint32_t>(camera + kLookZ, ballZ);
}

// Shot 14, an entry that holds: XMTRX becomes the rotation about y by the entry's turn angle and turns the offset
// from the position to the look-at point. A curve entry moves the camera along parabolas of the display clock
// (mirrored for the first team playing the other way); any other entry moves it by the entry's steps. An entry of
// kind 0 then looks along the turned offset and ends the frame; the others go on to the follow step.
Next script_hold_entry(uint32_t camera, ContextPointer context) {
    const int32_t mirrored = load<int8_t>(load<uint32_t>(context.address + kCtxTeams) + kTeamMirrored);
    const float offsetX = load<float>(camera + kLookX) - load<float>(camera + kPositionX);
    const float offsetY = load<float>(camera + kLookY) - load<float>(camera + kPositionY);
    const float offsetZ = load<float>(camera + kLookZ) - load<float>(camera + kPositionZ);
    vu::load_identity();
    const math::SineCosine turn = math::fsca_sin_cos(load<uint16_t>(current_script_entry(camera) + kScriptTurn));
    vu::rotate_y(turn.sin, turn.cos);
    const vu::Vec4 turned = vu::transform({offsetX, offsetY, offsetZ, 0.0f});

    if (load<uint16_t>(current_script_entry(camera) + kScriptKind) == 1) {
        constexpr float kTwo = 1.0f + 1.0f;
        constexpr float kWidthX = 0x1.14021p+12f;   // 4416.1289 (0x458A0108)
        constexpr float kWidthZ = 0x1.1d3552p+13f;  // 9126.665 (0x460E9AA9)
        constexpr float kRise = 0x1.64840ep-13f;    // 0.00017 (0x39324207)
        constexpr float kBaseY = 0x1.999998p-4f;    // 0.1 (0x3DCCCCCC)
        constexpr int32_t kCentre = -1729, kTop = 2100;
        const auto squared = [](int32_t value) {
            return static_cast<float>(static_cast<int32_t>(static_cast<uint32_t>(value) * static_cast<uint32_t>(value)));
        };
        const int32_t fromCentre = static_cast<int32_t>(load<uint16_t>(kDisplayClock)) + kCentre;
        const float curveX = squared(fromCentre) * kTwo / kWidthX;
        if (mirrored == 0) {
            store<float>(camera + kPositionX, -curveX + 62.0f);
        } else {
            store<float>(camera + kPositionX, curveX + -62.0f);
        }
        const int32_t fromTop = kTop - static_cast<int32_t>(load<uint16_t>(kDisplayClock));
        store<float>(camera + kPositionY, kRise * squared(fromTop) + kBaseY);
        const int32_t again = static_cast<int32_t>(load<uint16_t>(kDisplayClock)) + kCentre;
        const float curveZ = squared(again) * kTwo / kWidthZ;
        store<float>(camera + kPositionZ, mirrored == 0 ? curveZ + -30.0f : -curveZ + 30.0f);
    } else {
        store<float>(camera + kPositionX,
                     load<float>(camera + kPositionX) + load<float>(current_script_entry(camera) + kScriptStepX));
        store<float>(camera + kPositionY,
                     load<float>(camera + kPositionY) + load<float>(current_script_entry(camera) + kScriptStepY));
        store<float>(camera + kPositionZ,
                     load<float>(camera + kPositionZ) + load<float>(current_script_entry(camera) + kScriptStepZ));
    }
    if (load<int16_t>(current_script_entry(camera) + kScriptKind) != 0) return Next::Follow;
    store<float>(camera + kLookX, load<float>(camera + kPositionX) + turned.x);
    store<float>(camera + kLookY, load<float>(camera + kPositionY) + turned.y);
    store<float>(camera + kLookZ, load<float>(camera + kPositionZ) + turned.z);
    return Next::Done;
}

// Shot 14: step 0 restarts the script at entry 0 (and moves to step 1); in step 1 the entry holds until the display
// clock passes its time, then the next one starts. Other steps do nothing here.
Next shot_script(uint32_t camera, ContextPointer context) {
    const uint8_t step = load<uint8_t>(camera + kShotStep);
    if (step == 0) {
        store<int16_t>(camera + kScriptIndex, 0);
        store<int8_t>(camera + kShotStep, static_cast<int8_t>(load<int8_t>(camera + kShotStep) + 1));
    } else if (step != 1) {
        return Next::Follow;
    }
    const uint32_t entryTime = static_cast<uint32_t>(
        int32_t{load<int16_t>(script_entry(load<uint16_t>(camera + kScriptIndex)) + kScriptTime)});
    const uint32_t clock = static_cast<uint32_t>(int32_t{load<int16_t>(kDisplayClock)});
    if (entryTime > clock) return script_hold_entry(camera, context);
    script_start_entry(camera, context);
    return Next::Done;
}

// The shots on the shot's player (8, 13 from step 10, 37 for players 0..21): at its camera height.
Next shot_player(uint32_t camera, ContextPointer context, int32_t number) {
    stand_at_player_height(camera, player_record(context, number));
    return Next::Follow;
}

Next place_camera(uint32_t camera, ContextPointer context, int32_t rate) {
    const uint32_t record = kGoalRecords + static_cast<uint32_t>(load<uint8_t>(kRecordIndex)) * kGoalRecordSize;
    const int32_t shotPlayer = load<int8_t>(kShotPlayer);
    switch (load<uint8_t>(camera + kShot)) {
    case 4:
        return shot_event_player(camera, context, record);
    case 13: {
        const uint8_t step = load<uint8_t>(camera + kShotStep);
        if (step >= 10) return shot_player(camera, context, shotPlayer);
        set_position(camera, 0.0f, load<uint8_t>(camera + kShotStep) == 3 ? 3.0f : 1.0f, 0.0f);
        return Next::Follow;
    }
    case 8:
        return shot_player(camera, context, shotPlayer);
    case 37:
        if (shotPlayer < 0 || shotPlayer >= 22) return follow_ball(camera);
        return shot_player(camera, context, shotPlayer);
    case 53:
        return shot_walk_to_player(camera, context, record);
    case 50:
    case 24:
        return shot_last_player(camera, context, record, rate);
    case 17:
        return shot_scorer(camera, context, record);
    case 14:
        return shot_script(camera, context);
    case 15: case 16: case 5: case 11: case 9: case 6: case 39: case 48: case 43: case 47: case 35: case 54: {
        // Over the ball at half its height.
        const uint32_t ball = world_ball(context);
        const float z = load<float>(ball + kBallZ);
        const float y = load<float>(ball + kBallY) * kHalf;
        set_position(camera, load<float>(ball + kBallX), y, z);
        return Next::Follow;
    }
    case 49: case 19: case 21: {
        // Steps 0 and 1 look at the ball (movement update only); later steps stand on it.
        if (load<uint8_t>(camera + kShotStep) < 2) {
            store<uint32_t>(camera + kLookX, load<uint32_t>(world_ball(context) + kBallX));
            store<uint32_t>(camera + kLookY, load<uint32_t>(world_ball(context) + kBallY));
            store<uint32_t>(camera + kLookZ, load<uint32_t>(world_ball(context) + kBallZ));
            return Next::Movement;
        }
        const uint32_t ball = world_ball(context);
        const float z = load<float>(ball + kBallZ);
        const float y = load<float>(ball + kBallY);
        set_position(camera, load<float>(ball + kBallX), y, z);
        return Next::Follow;
    }
    case 20: {
        // Unless slowed or held: over the ball at height 0.5, x at most 48.5.
        constexpr float kMaxX = 48.5f;
        if (load<int32_t>(kSlowMotion) != 0 || load<int8_t>(camera + kHeld) != 0) return Next::Follow;
        float x = load<float>(world_ball(context) + kBallX);
        if (x > kMaxX) x = kMaxX;
        set_position(camera, x, kHalf, load<float>(world_ball(context) + kBallZ));
        return Next::Follow;
    }
    default:
        return follow_ball(camera);
    }
}

}  // namespace

// player_update_movement_frame @0C0D20A0 (state 11 of the camera record): see the file comment.
void replay_frame(uint32_t camera, ContextPointer context) {
    // r8..r13, fr12..fr15, the return address, MACL and 64 bytes of locals.
    const GuestFrame frame(112);
    if (load<int8_t>(camera + kShot) != load<int8_t>(camera + kPreviousShot)) {
        store<int8_t>(camera + kPreviousShot, load<int8_t>(camera + kShot));
    }
    const int32_t rate = load<int32_t>(kPlaybackRate);
    Next next = Next::Movement;
    if (rate != 0) next = place_camera(camera, context, rate);
    if (next == Next::Follow) {
        call_game<void>(kClassifyTarget, camera);
        call_game<void>(kSmoothFollow, camera, kFollowRate);
        call_game<void>(kStepTowardTarget, camera, kStepLimit);
    }
    if (next != Next::Done) call_game<void>(kUpdateMovement, camera);
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C0D20A0, player_update_movement_frame, game::camera::replay_frame)
