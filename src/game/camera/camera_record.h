// The match camera's record: the 240 bytes of game memory that context +28 points to.
//
// The structure lies over the game's own memory, so code that uses it and code that works with addresses see the same
// data. Once nothing reaches the record by address, it can move to a host object.
//
// Pitch coordinates: x runs between the goals, z across the pitch, y up. Angles are in 1/65536 of a turn.
// A field whose meaning has not been established is named after its offset.
#pragma once
#include <cstddef>
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::camera {

struct Point3 {
    float x, y, z;
};

struct __attribute__((may_alias)) CameraRecord {
    static constexpr bool kInGameMemory = true;   // abi.h: passed by reference, never copied

    Point3 eye;                 // +0    where the camera stands
    Point3 previousEye;         // +12   where it stood the step before
    Point3 lookAt;              // +24   the point it aims at
    Point3 lookAtTarget;        // +36   where the aim is heading
    Point3 eyeTarget;           // +48   where the camera is heading
    Point3 lookAtStep;          // +60   the last step of the aim towards its target
    Point3 eyeStep;             // +72   the last step of the camera towards its target
    float pitch;                // +84
    float pitchGoal;            // +88
    uint8_t holding;            // +92   1 while a hold runs
    int8_t limitsEasing;        // +93   non-zero while the pitch limits ease outwards
    uint8_t targetHeld;         // +94
    int8_t targetKnownFrames;   // +95   frames since the target became known
    uint32_t aimHeading;        // +96
    int16_t holdTime;           // +100
    uint8_t blendMode;          // +102
    uint8_t unused103;
    float blendStep;            // +104
    Point3 blendStart;          // +108
    float distanceGoal;         // +120  wanted distance from the aim to the camera
    float distance;             // +124
    float distanceStep;         // +128
    uint8_t subjectClass;       // +132
    uint8_t unused133[3];
    uint32_t stateFrames;       // +136
    uint32_t tracking;          // +140
    Point3 offset;              // +144
    float offsetReach;          // +156
    uint32_t turnTimer;         // +160
    int8_t turnMode;            // +164  the turn asked for
    int8_t appliedTurnMode;     // +165
    uint16_t unused166;
    uint32_t turnTick;          // +168
    uint32_t lastTurnTick;      // +172
    uint8_t state;              // +176
    int8_t motionDirty;         // +177  non-zero: the motion fields need clearing first
    uint16_t unused178;
    float eyeZMin, eyeZMax;     // +180  limits of the eye's z
    float lookAtZMin, lookAtZMax;   // +188  limits of the aim's z
    uint32_t heading;           // +196
    uint32_t headingCopy;       // +200
    uint8_t action;             // +204
    uint8_t stance;             // +205
    uint8_t shot;               // +206  replay shot
    uint8_t previousShot;       // +207
    uint8_t shotStep;           // +208
    uint8_t listCursor;         // +209
    uint16_t counter;           // +210  a frame counter or an angle of the shot
    int16_t targetRate;         // +212  replay speed to reach
    uint16_t unused214;
    Point3 savedEye;            // +216
    float scratch;              // +228  a distance, ratio or step of the shot
    uint8_t hold;               // +232
    uint8_t unused233[3];
    float swingTimer;           // +236
};
static_assert(sizeof(CameraRecord) == 240);
static_assert(offsetof(CameraRecord, pitch) == 84 && offsetof(CameraRecord, distanceGoal) == 120);
static_assert(offsetof(CameraRecord, offset) == 144 && offsetof(CameraRecord, state) == 176);
static_assert(offsetof(CameraRecord, heading) == 196 && offsetof(CameraRecord, savedEye) == 216);
static_assert(offsetof(CameraRecord, swingTimer) == 236);

// The record at `address` in game memory.
inline CameraRecord& camera_record(uint32_t address) { return in_game_memory<CameraRecord>(address); }

// The match's camera: the word at +28 of the match context says where its record is.
inline constexpr uint32_t kContextCamera = 28;
inline uint32_t camera_address(uint32_t context) { return load<uint32_t>(context + kContextCamera); }
inline uint32_t camera_address(ContextPointer context) { return camera_address(context.address); }
inline CameraRecord& match_camera(uint32_t context) { return camera_record(camera_address(context)); }
inline CameraRecord& match_camera(ContextPointer context) { return camera_record(camera_address(context)); }

}  // namespace vs2::game::camera
