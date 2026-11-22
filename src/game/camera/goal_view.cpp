// Camera decisions around the goals.
//
// The pitch is 105 x 68 m with the goal lines at x = +-52.5; a goal mouth is
// 7.32 m wide (posts at z = +-3.66) and 2.44 m high. These constants are what
// lets the two functions here be read as goal-related: the first projects the
// two posts (at half height) of a goal onto the screen, the second derives
// the camera's pitch angle from the target's position and state.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "sh4ctx.h"

namespace vs2::game::camera {
namespace {

// The record both functions work on (a player-like record; callers pass the
// object the camera follows).
class Target : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kPitch = 84;          // float: current pitch value, eased towards kPitchGoal
    static constexpr uint32_t kPitchGoal = 88;      // float: value the pitch eases towards
    static constexpr uint32_t kGoalVisible = 94;    // u8: cleared when the goal mouth is on screen
    float heading() const { return load<float>(at(0)); }       // float at +0 (scaled to a binary angle)
    float x() const { return load<float>(at(24)); }
    float z() const { return load<float>(at(32)); }
    uint8_t flag_93() const { return load<uint8_t>(at(93)); }  // 1 selects the faster easing in state 3
    uint32_t timer() const { return load<uint32_t>(at(136)); }
    uint8_t state() const { return load<uint8_t>(at(176)); }    // state code (the byte player_set_state writes)
};

constexpr uint32_t kGetViewState = 0x0C114238;     // gfx_get_view_matrix(): the view block
constexpr uint32_t kGetViewScale = 0x0C11428E;     // gfx_get_focal_length(): float of the view block
constexpr uint32_t kProjectPoint = 0x0C10CE0C;     // camera_project_point(view, &sx, &sy, x, y, z, w, scale)
constexpr uint32_t kOutsideZone = 0x0C07A436;      // camera_outside_zone(x, z)
constexpr uint32_t kPickStateParam = 0x0C0BA036;   // camera_pick_state_param(record): sets the pitch goal
constexpr uint32_t kClampOffset = 0x0C07A452;      // math_clamp_offset_float(target, value, limit)
constexpr uint32_t kTanU16 = 0x0C027970;           // math_tan_u16(angle)

}  // namespace

// camera_goal_mouth_off_screen: in state 7 of the target, and when the record for the side the
// context's team does not play on (context +0x54 + 4 * side) has a non-zero
// word at +28, projects the two posts of the goal at x = -52.5 (side byte 1)
// or +52.5 and returns 1 when the farther projected x is beyond 318 (off the
// 640-pixel screen); otherwise it clears the record's byte +94. 0 in all other
// cases.
int32_t goal_mouth_off_screen(ContextPointer context, uint32_t targetAddress) {
    constexpr uint32_t kTeam = 24, kSideByte = 8, kSideRecords = 84, kSideRecordWord = 28;
    constexpr uint8_t kGoalState = 7;
    constexpr float kGoalLine = 52.5f;
    constexpr float kPostHalfHeight = 0x1.3851EAp+0f;    // 1.22 (0x3F9C28F5, one unit below the nearest float)
    constexpr float kPostZ = 0x1.D47AEp+1f;              // 3.66 (0x406A3D70)
    constexpr float kScreenHalfWidth = 318.0f;
    const Target target(targetAddress);
    GuestFrame frame(48);    // r13, r12, fr15..fr12, pr and 20 bytes of locals

    const int8_t side = load<int8_t>(load<uint32_t>(context.address + kTeam) + kSideByte);
    const uint8_t otherSide = static_cast<uint8_t>(1 - side);
    const float goalX = otherSide == 0 ? -kGoalLine : kGoalLine;
    const uint32_t view = call_game<uint32_t>(kGetViewState);
    const float scale = call_game<float>(kGetViewScale);
    const uint32_t sideRecord = load<uint32_t>(context.address + kSideRecords + 4u * otherSide);
    if (load<uint32_t>(sideRecord + kSideRecordWord) == 0) return 0;
    if (target.state() != kGoalState) return 0;

    // Screen x of the posts at +0 and +4, the other outputs at +16 and +12.
    call_game(kProjectPoint, view, frame[0], frame[16], goalX, kPostHalfHeight, -kPostZ, 0.0f, scale);
    call_game(kProjectPoint, view, frame[4], frame[12], goalX, kPostHalfHeight, kPostZ, 0.0f, scale);
    float farthest = load<float>(frame[0]);
    const float other = load<float>(frame[4]);
    if (std::fabs(other) > std::fabs(farthest)) farthest = other;
    if (std::fabs(farthest) > kScreenHalfWidth) return 1;
    store<uint8_t>(targetAddress + Target::kGoalVisible, 0);
    return 0;
}

// camera_update_pitch: sets the pitch goal (+88) from the camera state and the
// target's position, eases the pitch (+84) towards it by a per-state step,
// and returns the tangent of (pitch + 6) degrees.
//
// The base value grows with the square of the distance from the far touch
// line (z + 34). States 2 and 3 add offsets that depend on whether the
// target is outside the camera zone and how close it is to x = -17.1 / -20.1;
// states 4..7, 8 and 12 use fixed values (4..8 and 8 also set the pitch
// itself), state 9 uses 6 and states 10 and 16 take the goal from
// camera_pick_state_param. Other states keep the current goal.
float update_pitch(uint32_t targetAddress) {
    constexpr float kPitchBias = 6.0f;
    constexpr float kDefaultStep = 0x1.999998p-5f;      // 0.05 (0x3D4CCCCC)
    constexpr float kTouchLine = 34.0f;
    constexpr float kDistanceCurve = 0.00108f;          // 0x3A8D8EC9
    constexpr float kStep2Steady = 0x1.333332p-4f;      // 0.075 (0x3D999999)
    constexpr float kStep3Flagged = 0x1.999998p-3f;     // 0.2 (0x3E4CCCCC)
    constexpr float kStep3 = 0x1.1EB85p-4f;             // 0.07 (0x3D8F5C28)
    constexpr float kStepParam = 0.25f;
    constexpr float kDegreesToAngle = 0x1.6C16Cp+7f;    // 65536 / 360 (0x43360B60)
    const Target target(targetAddress);
    GuestFrame frame(28);    // r13, fr15, fr14, fr13, pr and 8 bytes of locals

    float step = kDefaultStep;
    const float depth = target.z() + kTouchLine;
    float goal = (depth * depth) * kDistanceCurve;
    switch (target.state()) {
        case 2:
            if (call_game<uint8_t>(kOutsideZone, target.x(), target.z()) != 0) {
                // Outside the zone: offset 2.5 or 4, minus the cosine of the
                // heading scaled to a binary angle (|heading / 52.5| * 32768).
                constexpr float kThreshold = -0x1.119998p+4f;    // -17.1 (0xC188CCCC)
                constexpr float kHeadingScale = 0x1.38138p-6f;   // 1 / 52.5 (0x3C9C09C0)
                constexpr float kHalfTurn = 32768.0f;
                const float offset = !(target.z() > kThreshold) ? 2.5f : 4.0f;
                const float turn = std::fabs(target.heading() * kHeadingScale) * kHalfTurn;
                const math::SineCosine angle = math::fsca_sin_cos(op_ftrc(turn) & 0xFFFF);
                goal = goal - angle.cos * 1.0f;
                goal = goal + offset;
                store<float>(targetAddress + Target::kPitchGoal, goal);
            } else if (target.timer() > 60) {
                constexpr float kNear = -0x1.13333p+3f;      // -8.6 (0xC1099998)
                constexpr float kFar = 0x1.119998p+4f;       // 17.1 (0x4188CCCC)
                constexpr float kRampScale = 0x1.333332p-1f; // 0.6 (0x3F199999)
                constexpr float kRampBase = 3.6f;            // 0x40666666
                constexpr float kMiddle = 1.8f;              // 0x3FE66666
                float offset;
                if (!(target.z() > kNear)) {
                    offset = (target.z() + -kNear) * kRampScale / kNear + kRampBase;
                } else {
                    offset = !(target.z() > kFar) ? kMiddle : kRampBase;
                }
                goal += offset;
                store<float>(targetAddress + Target::kPitchGoal, goal);
                step = kStep2Steady;
            }
            break;
        case 3:
            if (call_game<uint8_t>(kOutsideZone, target.x(), target.z()) != 0) {
                constexpr float kThreshold = -0x1.419998p+4f;    // -20.1 (0xC1A0CCCC)
                goal += !(target.z() > kThreshold) ? 4.0f : 6.5f;
            } else {
                goal += 5.0f;
            }
            store<float>(targetAddress + Target::kPitchGoal, goal);
            step = target.flag_93() == 1 ? kStep3Flagged : kStep3;
            break;
        case 4:
        case 5:
        case 6:
        case 7:
            store<float>(targetAddress + Target::kPitchGoal, 8.0f);
            store<float>(targetAddress + Target::kPitch, 8.0f);
            break;
        case 8:
            store<float>(targetAddress + Target::kPitchGoal, 12.0f);
            store<float>(targetAddress + Target::kPitch, 12.0f);
            break;
        case 12: store<float>(targetAddress + Target::kPitchGoal, -3.0f); break;
        case 9:
            store<float>(targetAddress + Target::kPitchGoal, kPitchBias);
            step = kStepParam;
            break;
        case 10:
        case 16:
            call_game(kPickStateParam, targetAddress);
            step = kStepParam;
            break;
        default: break;
    }

    const float pitch = call_game<float>(kClampOffset, load<float>(targetAddress + Target::kPitch),
                                         load<float>(targetAddress + Target::kPitchGoal), step);
    store<float>(targetAddress + Target::kPitch, pitch);
    const int16_t angle = static_cast<int16_t>(op_ftrc((pitch + kPitchBias) * kDegreesToAngle));
    return call_game<float>(kTanU16, static_cast<int32_t>(angle));
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C07A4B4, camera_goal_mouth_off_screen, game::camera::goal_mouth_off_screen)
VS2_GAME_FUNCTION(0x0C078BD4, camera_update_pitch, game::camera::update_pitch)
