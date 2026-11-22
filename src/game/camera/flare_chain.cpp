// A chain of eight sprite models drawn on the screen line between two points: a far point 30 units from the camera
// along a fixed direction (from the stadium record, or fixed in clock mode 1; negated when the camera heading is
// within a quarter turn of 0) and a near point 4.9 units along a direction derived from those angles and the
// camera's heading and pitch. The chain is drawn only when the far point projects inside the screen; its sprites
// fade with the far point's distance from the screen centre and pick their frame from that distance. In clock mode
// 1 (fixed direction, frame windows of the counter at 0C29E19E) the chain is also
// faded in and out, and hidden in two windows. The behaviour reads like a lens flare; the code does not say so.
//
// Register protocol. The original keeps its working values (30, 1e-7, the fade, the near point's z, the sprite
// index) in fr12..fr15, saved on entry and restored on exit; here they are locals. Its callees take only the
// arguments passed here (bank-aware liveness: the context angle routine fr4/fr5, math_sincos_angle r4..r7 and a
// stack word, camera_project_point r4..r6/fr4..fr8, gfx_set_ctx_1 fr4, the model drawer r4 and XMTRX).
// camera_project_point multiplies through math_mtx_postmultiply, which copies the caller's fr12 to FPUL: after each
// projection FPUL is set to the bits the original's fr12 held (1e-7 for the far point, the near point's z in the
// loop). Every projection also leaves FPSCR.FR toggled, natively as in the original.
#include <cmath>
#include <cstdint>
#include <cstring>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "math/current_matrix.h"

namespace vs2::game::camera {
namespace {

constexpr uint32_t kSinCosAngle = 0x0C0906B8;      // math_sincos_angle(pitch, yaw, &side, &up, [&forward])
constexpr uint32_t kGraphicsState = 0x0C114238;    // gfx_get_view_matrix() -> view
constexpr uint32_t kFocal = 0x0C1147B6;            // camera_get_focal() -> float
constexpr uint32_t kProjectPoint = 0x0C10CE0C;     // camera_project_point(view, &x, &y, x, y, z, offset, focal)
constexpr uint32_t kSetDrawScale = 0x0C02B420;     // gfx_set_ctx_1(float)
constexpr uint32_t kDrawModel = 0x0C1146EE;        // model_draw_index_fast(id)

// Per-class tables (class 0 in clock mode 1, else 1 or 2 by the stadium record's byte +2), copied to the frame.
constexpr uint32_t kFadeBase = 0x0C12F038;         // float[3]: 3.5, 1.8, 1.8
constexpr uint32_t kFadeRadius = 0x0C12F044;       // float[3]: 600, 900, 900 (at least 1)
constexpr uint32_t kDepthBase = 0x0C12F050;        // float[3]
constexpr uint32_t kDepthStep = 0x0C12F05C;        // float[3]
constexpr uint32_t kChainSpread = 0x0C12F068;      // float[3]: 100
constexpr uint32_t kSpriteScales = 0x0C192D88;     // float[8] per class
constexpr uint32_t kSpriteModels = 0x0C12EFD8;     // u16[6] per sprite: the model of each radius step
constexpr uint32_t kClassCount = 3, kSprites = 8;
constexpr uint32_t kMaxRadiusStep = 5;

constexpr uint32_t kScreenHalfWidth = 0x0C09097C;  // float 320, patched by the widescreen mode
constexpr float kScreenHalfHeight = 240.0f;
constexpr float kMinSquared = 0x1.AD7F28p-24f;     // 1e-7 (0x33D6BF94)
constexpr float kFarDistance = 30.0f;
constexpr float kNearDistance = 0x1.399998p+2f;    // 4.9 (0x409CCCCC)
constexpr float kRadiusPerStep = 16.0f;
constexpr float kTurn = 65536.0f;
constexpr float kDepthPerSprite = 0x1.4F8B58p-17f; // 1e-5 (0x3727C5AC)
constexpr float kFadeStep = 0x1.333332p-2f;        // 0.3 (0x3E999999)
constexpr float kSlowFadeStep = 0x1.560418p-3f;    // 0.167 (0x3E2B020C)

constexpr uint32_t kCtxCamera = 28, kCtxStadium = 36, kCtxClock = 52;
constexpr uint32_t kCameraEye = 0, kCameraTarget = 24;    // x, y, z each
constexpr uint32_t kClockMode = 4;                 // s16
constexpr uint32_t kStadiumPitch = 8, kStadiumYaw = 6, kStadiumMode = 2;
constexpr uint32_t kFrameCounter = 0x0C29E19E;     // u16
constexpr uint32_t kFixedPitch = 3600, kFixedYaw = 40144;

// prologue: r8..r13, fr12..fr15, pr; then 164 bytes of locals
constexpr uint32_t kFrameBytes = 6 * 4 + 4 * 4 + 4 + 164;
// Frame words handed to callees (written by them, read back).
constexpr uint32_t kScreenX = 0, kScreenY = 4;     // the far point's projection
constexpr uint32_t kChainY = 12, kChainX = 16;     // a sprite's projection
constexpr uint32_t kFarDirection = 20;             // side, up, forward
constexpr uint32_t kNearDirection = 40;            // side, up, forward

struct Vec3 {
    float x, y, z;
};

Vec3 load_vec3(uint32_t address) { return {load<float>(address), load<float>(address + 4), load<float>(address + 8)}; }

uint32_t camera(ContextPointer context) { return load<uint32_t>(context.address + kCtxCamera); }

uint32_t float_bits(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

// The camera's view direction: its heading (x, z) and its pitch (y against the horizontal distance, which is 0
// below 1e-7 squared), both through the context's angle routine and sign-extended.
int32_t camera_heading(ContextPointer context) {
    const uint32_t cam = camera(context);
    const float dz = load<float>(cam + kCameraTarget + 8) - load<float>(cam + kCameraEye + 8);
    const float dx = load<float>(cam + kCameraTarget) - load<float>(cam + kCameraEye);
    return static_cast<int16_t>(context_angle(context, dx, dz));
}
int32_t camera_pitch(ContextPointer context) {
    const uint32_t cam = camera(context);
    const float dx = load<float>(cam + kCameraTarget) - load<float>(cam + kCameraEye);
    const float dz = load<float>(cam + kCameraTarget + 8) - load<float>(cam + kCameraEye + 8);
    const float squared = dx * dx + dz * dz;
    const float horizontal = kMinSquared > squared ? 0.0f : std::sqrt(squared);
    const float dy = load<float>(cam + kCameraTarget + 4) - load<float>(cam + kCameraEye + 4);
    return static_cast<int16_t>(context_angle(context, dy, horizontal));
}

float turns(uint32_t angle) {
    g_cpu.fpul = angle;
    return static_cast<float>(static_cast<int32_t>(angle)) / kTurn;
}

// Twice the difference of two angles, as a binary angle: trunc((a - b) * 2 * 65536) with a and b in turns.
int32_t doubled_difference(float a, float b) {
    const int32_t angle = op_ftrc((a - b) * 2.0f * kTurn);
    g_cpu.fpul = static_cast<uint32_t>(angle);
    return angle;
}

// The context angle routine with one word kept pushed, as the original keeps a temporary on the stack across it.
int32_t heading_with_pushed(ContextPointer context, uint32_t word) {
    PushedWords pushed{word};
    return camera_heading(context);
}
int32_t pitch_with_pushed(ContextPointer context, uint32_t word) {
    PushedWords pushed{word};
    return camera_pitch(context);
}

// The fade factor of clock mode 1 from the frame counter; false when the chain is hidden.
bool counter_fade(float& fade) {
    const int32_t counter = load<uint16_t>(kFrameCounter);
    const auto scale = [&](int32_t frames, float step) {
        g_cpu.fpul = static_cast<uint32_t>(frames);
        fade = fade * (static_cast<float>(frames) * step);
    };
    if (counter > 1223 && !(counter > 1226))
        scale(counter - 1223, kFadeStep);
    else if (counter > 1241 && !(counter > 1244))
        scale(1244 - counter, kFadeStep);
    else if (counter > 1244 && !(counter > 1256))
        return false;
    else if (counter > 1256 && !(counter > 1259))
        scale(counter - 1256, kFadeStep);
    else if (counter > 1322 && !(counter > 1328))
        scale(1328 - counter, kSlowFadeStep);
    else if (counter > 1328 && !(counter > 1336))
        return false;
    else if (counter > 1336 && !(counter > 1339))
        scale(counter - 1336, kFadeStep);
    return true;
}

// camera_project_point with the original's stack depth: the two output addresses (and then the view) stay pushed
// while the view and, for the far point, the focal length are fetched.
float project(uint32_t outX, uint32_t outY, Vec3 p, float focal, bool fetchFocal) {
    uint32_t view;
    {
        PushedWords outputs{outY, outX};
        view = call_game<uint32_t>(kGraphicsState);
        if (fetchFocal) {
            PushedWords viewWord{view};
            focal = call_game<float>(kFocal);
        }
    }
    return call_game<float>(kProjectPoint, view, outX, outY, p.x, p.y, p.z, 0.0f, focal);
}

}  // namespace

// camera_compute_view (see the file comment).
void draw_flare_chain(ContextPointer context) {
    math::require_single_moves("camera_compute_view entered with FPSCR.SZ=1");
    GuestFrame frame(kFrameBytes);
    float fadeBase[kClassCount], fadeRadius[kClassCount], depthBase[kClassCount], depthStep[kClassCount];
    float spread[kClassCount];
    for (uint32_t i = 0; i < kClassCount; ++i) {
        fadeBase[i] = load<float>(kFadeBase + 4 * i);
        fadeRadius[i] = load<float>(kFadeRadius + 4 * i);
        depthBase[i] = load<float>(kDepthBase + 4 * i);
        depthStep[i] = load<float>(kDepthStep + 4 * i);
        spread[i] = load<float>(kChainSpread + 4 * i);
    }

    // The far direction: fixed in clock mode 1, else from the stadium record (half its pitch word, its yaw word plus
    // half a turn).
    const uint32_t clock = load<uint32_t>(context.address + kCtxClock);
    uint32_t farPitch;
    uint16_t farYaw;
    if (load<int16_t>(clock + kClockMode) == 1) {
        farPitch = kFixedPitch;
        farYaw = kFixedYaw;
    } else {
        const uint32_t stadium = load<uint32_t>(context.address + kCtxStadium);
        farPitch = static_cast<uint32_t>(static_cast<int32_t>(load<uint16_t>(stadium + kStadiumPitch)) >> 1);
        farYaw = static_cast<uint16_t>(load<int16_t>(stadium + kStadiumYaw) + 32768);
    }
    {
        PushedWords forward{frame[kFarDirection + 8]};
        call_game(kSinCosAngle, farPitch, static_cast<uint32_t>(static_cast<int16_t>(farYaw)), frame[kFarDirection],
                  frame[kFarDirection + 4]);
    }
    const uint16_t negatedPitch = static_cast<uint16_t>(-static_cast<int32_t>(farPitch));

    if (camera_pitch(context) < 0) return;
    // The far point's side: -1 when the camera heading is within a quarter turn of 0 (below 16384 or, asked again,
    // above 49152), else +1.
    int32_t sideSign = 1;
    if (static_cast<uint16_t>(camera_heading(context)) < 16384) {
        sideSign = -1;
    } else if (static_cast<uint16_t>(camera_heading(context)) > 49152) {
        sideSign = -1;
    }
    g_cpu.fpul = static_cast<uint32_t>(sideSign);
    const float side = static_cast<float>(sideSign);

    const Vec3 direction = load_vec3(frame[kFarDirection]);
    uint32_t cam = camera(context);
    const float farX = kFarDistance * (side * direction.x) + load<float>(cam + kCameraEye);
    cam = camera(context);
    const float farY = kFarDistance * (side * direction.y) + load<float>(cam + kCameraEye + 4);
    cam = camera(context);
    const float farZ = kFarDistance * (side * direction.z) + load<float>(cam + kCameraEye + 8);
    const Vec3 far{farX, farY, farZ};

    project(frame[kScreenX], frame[kScreenY], far, 0.0f, true);
    g_cpu.fpul = float_bits(kMinSquared);
    if (std::fabs(load<float>(frame[kScreenX])) > load<float>(kScreenHalfWidth)) return;
    if (std::fabs(load<float>(frame[kScreenY])) > kScreenHalfHeight) return;

    uint32_t cls = 0;
    if (load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockMode) != 1) {
        cls = load<uint8_t>(load<uint32_t>(context.address + kCtxStadium) + kStadiumMode) == 0 ? 1 : 2;
    }

    // The far point's distance from the screen centre picks the sprites' frame (16 units per step, at most 5)...
    const auto screen_radius = [&] {
        const float x = load<float>(frame[kScreenX]), y = load<float>(frame[kScreenY]);
        const float squared = x * x + y * y;
        return kMinSquared > squared ? 0.0f : std::sqrt(squared);
    };
    int32_t radiusStep = op_ftrc(screen_radius() / kRadiusPerStep);
    g_cpu.fpul = static_cast<uint32_t>(radiusStep);
    if ((radiusStep & 0xFFFF) > static_cast<int32_t>(kMaxRadiusStep)) radiusStep = kMaxRadiusStep;
    // ... and fades them.
    if (1.0f > fadeRadius[cls]) fadeRadius[cls] = 1.0f;
    float fade = fadeBase[cls] * (-(screen_radius() / fadeRadius[cls]) + 1.0f);
    if (load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockMode) == 1 && !counter_fade(fade)) return;

    // The near direction: pitch and yaw doubled away from the camera's.
    const float pitchTurns = turns(negatedPitch);
    const int32_t doubledPitch = doubled_difference(
        pitchTurns, turns(static_cast<uint16_t>(pitch_with_pushed(context, float_bits(pitchTurns)))));
    const int16_t nearPitch = static_cast<int16_t>(doubledPitch - pitch_with_pushed(context, doubledPitch));
    g_cpu.fpul = farYaw;
    const float yawTurns = -static_cast<float>(static_cast<int32_t>(farYaw)) / kTurn;
    const int32_t doubledYaw =
        doubled_difference(yawTurns, turns(static_cast<uint16_t>(heading_with_pushed(context, float_bits(yawTurns)))));
    const int32_t nearYaw = doubledYaw - heading_with_pushed(context, doubledYaw);
    {
        PushedWords forward{frame[kNearDirection + 8]};
        call_game(kSinCosAngle, static_cast<uint32_t>(static_cast<int32_t>(nearPitch)), static_cast<uint32_t>(nearYaw),
                  frame[kNearDirection], frame[kNearDirection + 4]);
    }

    const Vec3 nearDirection = load_vec3(frame[kNearDirection]);
    cam = camera(context);
    const float nearX = kNearDistance * nearDirection.x + load<float>(cam + kCameraEye);
    cam = camera(context);
    const float nearY = kNearDistance * nearDirection.y + load<float>(cam + kCameraEye + 4);
    cam = camera(context);
    const float nearZ = kNearDistance * nearDirection.z + load<float>(cam + kCameraEye + 8);

    const uint32_t scales = kSpriteScales + 32 * cls;
    const uint32_t modelColumn = 2 * (static_cast<uint32_t>(radiusStep) & 0xFFFF);
    for (uint32_t sprite = 0; sprite < kSprites; ++sprite) {
        // Sprite i sits at 100 / (100 + i) of the way from the near point to the far one.
        g_cpu.fpul = sprite;
        const float index = static_cast<float>(static_cast<int32_t>(sprite));
        const float t = spread[cls] / (spread[cls] + index);
        const Vec3 at{t * (far.x - nearX) + nearX, t * (far.y - nearY) + nearY, t * (far.z - nearZ) + nearZ};
        project(frame[kChainX], frame[kChainY], at, index * depthStep[cls] + depthBase[cls], false);
        g_cpu.fpul = float_bits(nearZ);
        const float depth = index * kDepthPerSprite + depthBase[cls];

        gfx::vector_unit::load_identity();
        gfx::vector_unit::translate(load<float>(frame[kChainX]), load<float>(frame[kChainY]), depth);
        const float scale = load<float>(scales + 4 * sprite) * fade;
        gfx::vector_unit::scale_columns(scale, scale, scale);
        g_cpu.fpul = g_cpu.xf.u[15];    // the original parks the matrix's last element in FPUL while scaling
        call_game(kSetDrawScale, scale);
        call_game(kDrawModel, static_cast<uint32_t>(load<uint16_t>(kSpriteModels + 12 * sprite + modelColumn)));
    }
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C09070A, camera_draw_flare_chain, game::camera::draw_flare_chain)
