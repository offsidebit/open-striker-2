// The head matrix of a player model: the current matrix (the body's) turned toward a smoothed look target.
#include <cmath>

#include "abi.h"
#include "gfx/matrix.h"
#include "math/current_matrix.h"
#include "math/vector.h"

namespace vs2::game::math {
namespace {

constexpr uint32_t kStepToward = 0x0C05ABAA;     // s16_step_toward(value, target, step)
constexpr uint32_t kTurnRate = 0x0C29E120;       // s32: turn rate; step = rate * 1536 / 256
constexpr uint32_t kNeckOffset = 0x0C13521C;     // float: offset of the head joint along the matrix's x axis

// The model record's fields used here.
constexpr uint32_t kFlags = 24;                  // bit 0x20: smooth the target, bit 0x10: snap the head angles
constexpr uint32_t kLookTarget = 104;            // x, y, z: smoothed look target
constexpr uint32_t kHeadYaw = 116, kHeadPitch = 120;    // s32 angles (binary, 16 bits used)
constexpr uint32_t kBodyAngles = 776;            // u16 x3: the body pose's z, y and x angles
constexpr uint32_t kRawTarget = 704;             // x, y, z copied as the target when not smoothing
constexpr uint32_t kGoalTarget = 1232;           // x, y, z the smoothed target approaches
constexpr uint32_t kHeadMatrix = 1984;           // 4x4 matrix (xyz of each column at +0, +16, +32, +48)
constexpr uint32_t kHeadJointX = 3504;           // float: x of the head joint's base in the body frame
constexpr uint32_t kFlagSmoothTarget = 0x20, kFlagSnapHead = 0x10;

constexpr int32_t kYawLimit = 14563, kPitchLimit = 6371;    // about 80 and 35 degrees
constexpr float kMinSquaredLength = 0x1.AD7F28p-24f;      // 1e-7 (0x33D6BF94)

int32_t angle_of(ContextPointer context, float y, float x) {
    return static_cast<int16_t>(context_angle(context.address, y, x));
}

float horizontal_length(Vec3 v) {
    const float squared = v.x * v.x + v.y * v.y;
    return kMinSquaredLength > squared ? 0.0f : std::sqrt(squared);
}

}  // namespace

// Builds a player model's head matrix (+1984) from the current (body) matrix, which it modifies:
//  1. the look target (+104) is either copied from +704 or moved a quarter of the way toward +1232;
//  2. the head joint's base, body * (+3504, 0, 0), is stored as the head matrix's translation (+2032);
//  3. the current matrix is moved to the head joint (x offset 0C13521C) and turned by the body angles (+776: z, y,
//     x) and a quarter turn about z;
//  4. the target in that frame gives a yaw (about z, clamped to +-14563) and a pitch (clamped to +-6371); the head
//     angles (+116, +120) take them directly when flag 0x10 is set, else step toward them by the turn rate;
//  5. the matrix turned by the head angles is stored as the head matrix's rotation.
// The angle routine (context word 0) is called once more for each clamp test that passes, as in the original.
// Returns the head matrix's address.
uint32_t build_head_matrix(ContextPointer context, uint32_t model) {
    constexpr float kSmoothKeep = 3.0f, kSmoothScale = 0.25f;
    constexpr uint32_t kQuarterTurn = 16383;
    require_single_moves("math build_head_matrix entered with FPSCR.SZ=1");

    if ((load<uint32_t>(model + kFlags) & kFlagSmoothTarget) != kFlagSmoothTarget) {
        const Vec3 raw = load_vec3(model + kRawTarget);
        store_float(model + kLookTarget + 8, raw.z);
        store_float(model + kLookTarget + 4, raw.y);
        store_float(model + kLookTarget, raw.x);
    } else {
        const Vec3 current = load_vec3(model + kLookTarget), goal = load_vec3(model + kGoalTarget);
        const float x = (kSmoothKeep * current.x + goal.x) * kSmoothScale;
        const float y = (kSmoothKeep * current.y + goal.y) * kSmoothScale;
        const float z = (kSmoothKeep * current.z + goal.z) * kSmoothScale;
        store_float(model + kLookTarget + 8, z);
        store_float(model + kLookTarget + 4, y);
        store_float(model + kLookTarget, x);
    }

    gfx::push_matrix(0);
    translate_current_x(load_float(model + kHeadJointX));
    const float* m = current_matrix();
    store_float(model + kHeadMatrix + 56, m[14]);
    store_float(model + kHeadMatrix + 52, m[13]);
    store_float(model + kHeadMatrix + 48, m[12]);
    gfx::pop_matrix(1);

    translate_current_x(load_float(kNeckOffset));
    rotate_current_z(load<uint16_t>(model + kBodyAngles));
    rotate_current_y(load<uint16_t>(model + kBodyAngles + 2));
    rotate_current_x(load<uint16_t>(model + kBodyAngles + 4));
    rotate_current_z(kQuarterTurn);

    gfx::push_matrix(0);
    gfx::invert_rigid_matrix();
    const Vec3 world = load_vec3(model + kLookTarget);
    const Vec4 local = transform(current_matrix(), {world.x, world.y, world.z, 1.0f});
    gfx::pop_matrix(1);

    GuestFrame frame(36);    // saved r12, r13, fr13..fr15, pr and 12 bytes of locals
    const float rate = static_cast<float>(load<int32_t>(kTurnRate));
    const uint32_t step = static_cast<uint16_t>(op_ftrc(rate * 1536.0f / 256.0f));
    const auto snap = [&] { return (load<uint32_t>(model + kFlags) & kFlagSnapHead) == kFlagSnapHead; };

    int32_t yaw;
    if (-kYawLimit > angle_of(context, local.y, local.x))
        yaw = -kYawLimit;
    else if (kYawLimit >= angle_of(context, local.y, local.x))
        yaw = angle_of(context, local.y, local.x);
    else
        yaw = kYawLimit;
    if (snap())
        store<int32_t>(model + kHeadYaw, yaw);
    else
        store<int32_t>(model + kHeadYaw, call_game<int32_t>(kStepToward, load<int32_t>(model + kHeadYaw), yaw, step));

    const Vec3 local3{local.x, local.y, local.z};
    const auto pitch_of = [&] {
        const float horizontal = horizontal_length(local3);
        return static_cast<int16_t>(-angle_of(context, local.z, horizontal));
    };
    int32_t pitch;
    if (-kPitchLimit > pitch_of())
        pitch = -kPitchLimit;
    else if (kPitchLimit >= pitch_of())
        pitch = pitch_of();
    else
        pitch = kPitchLimit;
    if (snap())
        store<int32_t>(model + kHeadPitch, pitch);
    else
        store<int32_t>(model + kHeadPitch,
                       call_game<int32_t>(kStepToward, load<int32_t>(model + kHeadPitch), pitch, step));

    rotate_current_z(load<uint32_t>(model + kHeadYaw));
    rotate_current_y(load<uint32_t>(model + kHeadPitch));
    const float* head = current_matrix();
    for (int column = 0; column < 3; ++column)
        for (int row = 0; row < 3; ++row)
            store_float(model + kHeadMatrix + 16 * column + 4 * row, head[4 * column + row]);
    return model + kHeadMatrix;
}

}  // namespace vs2::game::math

VS2_GAME_FUNCTION(0x0C0A8E62, model_build_head_matrix, game::math::build_head_matrix)
