// Easing of the camera's yaw toward its target.
//
// The record handed to these functions is the player-like record the camera
// follows (the same layout camera.cpp's state helpers read: state codes at
// +0xCC/+0xCD). Its +0x78/+0x7C/+0x80 floats are the target angle, the current
// angle and the angular step added to it each frame.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match/match_record.h"
#include "sh4ctx.h"

namespace vs2::game::camera {
namespace {

constexpr uint32_t kCameraOutsideZone = 0x0C07A436;    // camera_outside_zone(x, z)
constexpr uint32_t kCameraStateLimit = 0x0C0BA23E;     // camera_state_limit(record)

class FollowSubject : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    float x() const { return load<float>(at(0x18)); }                    // position on the pitch
    float z() const { return load<float>(at(0x20)); }
    uint8_t zone_flag() const { return load<uint8_t>(at(0x5D)); }        // 1: ignore the zone test
    int8_t hold_count() const { return load<int8_t>(at(0x5F)); }         // below 2: stop dead
    float target_angle() const { return load<float>(at(0x78)); }
    float angle() const { return load<float>(at(0x7C)); }
    uint8_t mode_84() const { return load<uint8_t>(at(0x84)); }          // 2: medium easing
    uint32_t tracking() const { return load<uint32_t>(at(0x8C)); }       // nonzero: slow easing
    uint8_t locked() const { return load<uint8_t>(at(0xB0)); }           // 1: no easing at all
    uint8_t state() const { return load<uint8_t>(at(0xCC)); }
    uint8_t substate() const { return load<uint8_t>(at(0xCD)); }

    static constexpr uint32_t kTargetAngle = 0x78;
    static constexpr uint32_t kMode84 = 0x84;
    static constexpr uint32_t kAngle = 0x7C;
    static constexpr uint32_t kStep = 0x80;
};

// Match phases (s16 at +0x10 of the match state) with their own rates.
constexpr int16_t kPhase9 = 9, kPhase10 = 10;

constexpr float kMinStep = 0.01f;            // also the slow easing rate
constexpr float kFarSide = -17.0f;           // z beyond which the zone test is skipped
constexpr float kOutsideZoneRate = 0.015f;
constexpr float kMode84Rate = 0.04f;
constexpr float kSubstate7Or5Rate = 0x1.70A3D6p-4f;    // 0x3DB851EB, 0.09 one ulp low
constexpr float kSubstate3Or4Rate = 0x1.26E976p-4f;    // 0x3D9374BB, 0.072 one ulp low
constexpr float kSubstate0Rate = 0x1.BA5E32p-5f;       // 0x3D5D2F19, 0.054 two ulps low
constexpr float kDefaultRate = 0.03f;
constexpr float kSettleDivisor = 20.0f;

// The rate toward a positive angle difference, or its negation toward a
// negative (or NaN) one.
float toward(float delta, float rate) { return delta > 0.0f ? rate : -rate; }

// The world's (controller +4) current ball sample: x, y, z at +8.
uint32_t current_ball(ContextPointer context) {
    constexpr uint32_t kWorldCurrentBall = 0x3898;
    return load<uint32_t>(load<uint32_t>(context.address + 4) + kWorldCurrentBall);
}

}  // namespace

// camera_smooth_follow: when the target angle is more than `dead_zone` away,
// the step is the excess times a rate chosen by the situation (and at least
// kMinStep in size); within the dead zone the camera stops, or - if it was
// held for two frames or more and is not already close - creeps by
// dead_zone / 20. The step is then added to the angle.
void smooth_follow(ContextPointer context, uint32_t subjectAddress, float dead_zone) {
    const FollowSubject subject(subjectAddress);
    const float delta = subject.target_angle() - subject.angle();
    if (subject.locked() == 1) return;

    // Saved r12, r13, fr12..fr15 and pr.
    GuestFrame frame(28);
    if (std::fabs(delta) > dead_zone) {
        const int16_t phase = load<int16_t>(match::MatchContext(context).match_state() + 0x10);
        const float excess = std::fabs(delta) - dead_zone;
        float rate;
        if (subject.tracking() != 0) {
            rate = toward(delta, kMinStep);
        } else {
            bool outside = false;
            if (!(subject.z() > kFarSide)) {
                const uint32_t zone = call_game<uint32_t>(kCameraOutsideZone, subject.x(), subject.z());
                outside = static_cast<uint8_t>(zone) != 0 && subject.zone_flag() != 1;
            }
            if (outside) {
                rate = toward(delta, kOutsideZoneRate);
            } else if (subject.mode_84() == 2) {
                rate = toward(delta, kMode84Rate);
            } else if (phase == kPhase10 || phase == kPhase9) {
                switch (subject.substate()) {
                    case 7:
                    case 5: rate = toward(delta, kSubstate7Or5Rate); break;
                    case 3:
                    case 4: rate = toward(delta, kSubstate3Or4Rate); break;
                    case 0: rate = toward(delta, kSubstate0Rate); break;
                    default: rate = toward(delta, kDefaultRate); break;
                }
            } else {
                rate = toward(delta, kDefaultRate);
            }
        }
        store<float>(subjectAddress + FollowSubject::kStep, excess * rate);
        // Re-read: the step just stored is what is tested and replaced.
        if (kMinStep > std::fabs(load<float>(subjectAddress + FollowSubject::kStep))) {
            const float stored = load<float>(subjectAddress + FollowSubject::kStep);
            store<float>(subjectAddress + FollowSubject::kStep, toward(stored, kMinStep));
        }
    } else {
        float step = 0.0f;
        if (subject.hold_count() >= 2 && !(kMinStep > std::fabs(delta))) {
            step = delta > 0.0f ? dead_zone / kSettleDivisor : -dead_zone / kSettleDivisor;
        }
        store<float>(subjectAddress + FollowSubject::kStep, step);
    }
    const uint32_t angle = subjectAddress + FollowSubject::kAngle;
    store<float>(angle, load<float>(angle) + load<float>(subjectAddress + FollowSubject::kStep));
}

// camera_pick_follow_target: picks the value the subject eases toward (+0x78) by its state codes
// (10 at first, then 4..8; the "limit" states 24/25/26/28 take 7 once
// camera_state_limit reaches 180, else 4), sets mode byte +0x84 to 1, and
// scales the target by 0.9 while the controlled player's slot is in state 37
// (except in subject states 31, 1 and 4) or by 0.8 when the player is in
// action 625 with its +0x4A0 float above 30.
void update_target_pose(ContextPointer context, uint32_t subjectAddress) {
    constexpr float kInitialTarget = 10.0f;
    constexpr float kTargetNear = 4.0f, kTargetMiddle = 5.0f, kTargetDefault = 6.0f, kTargetWide = 7.0f;
    constexpr float kTargetWider = 8.0f;
    constexpr float kTargetAction576 = 0x1.333332p+1f;    // 2.4 as the game stores it (0x40199999)
    constexpr float kSlot37Scale = 0.9f;                  // 0x3F666666
    constexpr float kAction625Scale = 0x1.999998p-1f;     // 0.8 as the game stores it (0x3F4CCCCC)
    constexpr float kAction625Threshold = 30.0f;
    constexpr int16_t kAction576 = 576, kAction625 = 625;
    constexpr int32_t kLimitWide = 180;
    constexpr int8_t kSlotState37 = 37;
    constexpr uint32_t kPlayerAction = 0x44, kPlayerSlot = 0x0E, kPlayerValue4A0 = 0x4A0;

    const FollowSubject subject(subjectAddress);
    const uint32_t target = subjectAddress + FollowSubject::kTargetAngle;
    // Saved r12, r13, fr14, fr15 and pr.
    GuestFrame frame(20);
    const uint32_t controlled = load<uint32_t>(load<uint32_t>(context.address + 8) + 0xB0);
    const uint32_t player = load<uint32_t>(context.address + 0xC4 + 4 * controlled);
    store<float>(target, kInitialTarget);
    store<uint8_t>(subjectAddress + FollowSubject::kMode84, 1);

    float value;
    switch (subject.substate()) {
        case 1:
        case 2: value = load<int16_t>(player + kPlayerAction) == kAction576 ? kTargetAction576 : kTargetDefault; break;
        case 3:
        case 4: value = subject.state() == 29 ? kTargetWider : kTargetDefault; break;
        case 5:
        case 6: value = kTargetMiddle; break;
        case 7: value = kTargetNear; break;
        default: {
            const uint8_t state = subject.state();
            value = kTargetWide;
            if (state == 24 || state == 25 || state == 26 || state == 28) {
                value = call_game<int32_t>(kCameraStateLimit, subjectAddress) >= kLimitWide ? kTargetWide : kTargetNear;
            }
            break;
        }
    }
    store<float>(target, value);

    const int32_t slotIndex = load<int8_t>(player + kPlayerSlot);
    const uint32_t slot = load<uint32_t>(context.address + 0x0C) + 0x24 + 0x24 * static_cast<uint32_t>(slotIndex);
    if (load<int8_t>(slot + 0x08) == kSlotState37) {
        const uint8_t state = subject.state();
        if (!(state == 31 || state == 1 || state == 4)) store<float>(target, load<float>(target) * kSlot37Scale);
    } else if (load<int16_t>(player + kPlayerAction) == kAction625 &&
               load<float>(player + kPlayerValue4A0) > kAction625Threshold) {
        store<float>(target, load<float>(target) * kAction625Scale);
    }
}

// ball_follower_update: runs the record's update (player_ease_motion_offsets), then places it at
// the ball plus its offset (+0x90/+0x94/+0x98) and half a unit up. While the
// ball is more than one unit high its height is followed at 0.2 of it (0.12
// beyond z = -31); otherwise at height 0.
void follow_ball(ContextPointer context, uint32_t record) {
    constexpr uint32_t kUpdate = 0x0C079CB4;            // player_ease_motion_offsets(record)
    constexpr uint32_t kSetPosition = 0x0C079B6A;       // player_set_position(record, x, y, z)
    constexpr uint32_t kOffsetX = 0x90, kOffsetY = 0x94, kOffsetZ = 0x98;
    constexpr float kHeightFollow = 0x1.999998p-3f;     // 0.2 as the game stores it (0x3E4CCCCC)
    constexpr float kFarZ = -31.0f;
    constexpr float kFarHeightFollow = 0x1.333332p-1f;  // 0.6 as the game stores it (0x3F199999)
    constexpr float kLift = 0.5f;
    {
        // Saved r13, pr and two locals.
        GuestFrame frame(16);
        call_game(kUpdate, record);
    }
    float height = 0.0f;
    if (load<float>(current_ball(context) + 12) + -1.0f > 0.0f) {
        const uint32_t ball = current_ball(context);
        height = load<float>(ball + 12) * kHeightFollow;
        if (kFarZ > load<float>(ball + 16)) height = height * kFarHeightFollow;
    }
    const uint32_t ball = current_ball(context);
    const float x = load<float>(ball + 8) + load<float>(record + kOffsetX);
    const float z = load<float>(ball + 16) + load<float>(record + kOffsetZ);
    height = height + load<float>(record + kOffsetY);
    height = height + kLift;
    tail_call_game(kSetPosition, record, x, height, z);
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C079968, camera_smooth_follow, game::camera::smooth_follow)
VS2_GAME_FUNCTION(0x0C0D2000, ball_follower_update, game::camera::follow_ball)
VS2_GAME_FUNCTION(0x0C0BA0EC, camera_pick_follow_target, game::camera::update_target_pose)
