// One animated stadium object (the record passed by the stadium frame routine): its animation frame advances
// with the match, a sound starts its second animation when the match counter reaches the object's start time, and
// its model is drawn at a fixed spot of the stadium and then either three more times at offsets from it or once on
// a pose matrix of the player selected by the context.
//
// Register protocol. The original builds every matrix in XMTRX with pair moves (`fschg`) from scratch values in the
// front bank and keeps nothing it needs in front-bank registers across a call; the callees (model_draw_index_unit,
// player_probe_pose, snd_play_se_a, math_mtx_postmultiply) take their arguments in r4/r5/fr4 and otherwise read only
// XMTRX - a bank-aware liveness pass shows the "fr0..fr15" model_draw_index_unit appears to read are XMTRX, seen
// through gfx_mtx_push's bank swap. The original does not save fr12..fr15: math_mtx_postmultiply copies the caller's
// fr12 to FPUL and restores fr12..fr15 into the bank it leaves in front, exactly as math::multiply_current_by does
// with the untouched registers here.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/current_matrix.h"
#include "stadium/heading_matrix.h"

namespace vs2::game::stadium {
namespace {

constexpr uint32_t kDrawModel = 0x0C1145A6;        // model_draw_index_unit(id)
constexpr uint32_t kPlaySound = 0x0C11603E;        // snd_play_se_a(id)
constexpr uint32_t kProbePose = 0x0C0DA884;        // player_probe_pose(player, mask, frame)

// The object record.
constexpr uint32_t kObjectAnimation = 11;          // u8: 1 while the second animation runs
constexpr uint32_t kObjectFrame = 12;              // u8: animation frame
constexpr uint32_t kFirstModels = 0x0C16E8A8;      // s16 per frame, first animation (48 frames, looping)
constexpr uint32_t kSecondModels = 0x0C16EAB8;     // s16 per frame, second animation (66 frames, once)
constexpr uint32_t kFirstFrameCount = 48;
constexpr uint8_t kSecondFrameCount = 66;
constexpr uint32_t kStartSound = 272;

constexpr uint32_t kPauseRecord = 0x0C2D8198;      // s16 at +280: non-zero freezes the animation
constexpr uint32_t kPauseWord = 280;
constexpr uint32_t kFirstAnimationOn = 0x0C2E45E2; // u8: the first animation advances only when set
constexpr uint32_t kAttachMode = 0x0C2E6760;       // u8: 1 or 2 draws the object on the player's pose matrix

// Context and records reached from it.
constexpr uint32_t kCtxWorld = 4, kCtxState = 8, kCtxClock = 52, kCtxPlayers = 196, kCtxProbeOutput = 296;
constexpr uint32_t kWorldCounter = 4;              // s32: running match counter
constexpr uint32_t kWorldStartTime = 14744;        // s32: counter value at which the object's second animation starts
constexpr uint32_t kWorldHeading = 15484;          // s16 binary angle
constexpr uint32_t kStateSelectedPlayer = 176;     // s32: index into the context's player table
constexpr uint32_t kClockAngle = 48;               // u16, times 16 a binary angle
constexpr uint32_t kClockPhase = 16;               // s16
constexpr int16_t kPhaseFixedHeading = 10;

// The swing used for the first 25 counts after the start time: one u32 binary angle about x per count.
constexpr uint32_t kSwingAngles = 0x0C17AB24;
constexpr int32_t kSwingCounts = 25;
constexpr uint32_t kFixedHeading = 8192;           // an eighth of a turn

// The fixed spot and the offsets of the four draws there.
constexpr uint32_t kSpot = 0x0C17AB8C;             // x, y, z
constexpr float kFirstOffsetX = -0x1.A3C28Ep+6f;   // -104.94 (0xC2D1E147)
constexpr float kOffsetZ = 0x1.0FC28Ep+6f;         // 67.94 (0x4287E147)
constexpr float kSecondOffsetX = 0x1.A3C28Ep+6f;   // 104.94 (0x42D1E147)

// The attached draw: a pose matrix of the player (64 bytes each from +1920) and its lift.
constexpr uint32_t kPlayerSide = 14;               // u8: selects the pose and the probe mask
constexpr uint32_t kPlayerPoseFlags = 32;          // u32: a pose already computed
constexpr uint32_t kPlayerAnimFrame = 1184;        // float
constexpr uint32_t kPlayerPoseMatrices = 1920;
constexpr uint32_t kPoseFlagTable = 0x0C1939F8;    // u32 per pose
constexpr uint32_t kPoseFirstSide = 19, kPoseSecondSide = 18;
constexpr uint32_t kMaskFirstSide = 0x00040000, kMaskSecondSide = 0x00800000;
constexpr float kLiftPerFrame = 0x1.A36E2Ep-12f;   // 0.0004 (0x39D1B717)
constexpr float kLiftBase = -0x1.BC6A7Ep-1f;       // -0.868 (0xBF5E353F)

// prologue: r10..r13 and pr, then 80 bytes of locals (a matrix at +16)
constexpr uint32_t kFrameBytes = 4 * 4 + 4 + 80;
constexpr uint32_t kLocalMatrix = 16;

void set_translation(float x, float y, float z) {
    float* m = math::current_matrix();
    m[12] = x, m[13] = y, m[14] = z;
}

void draw(int16_t model) { call_game(kDrawModel, static_cast<uint32_t>(static_cast<int32_t>(model))); }

uint32_t clock_heading(ContextPointer context) {
    return (load<uint32_t>(load<uint32_t>(context.address + kCtxClock) + kClockAngle) & 0xFFFF) << 4;
}

// Advances the animation and returns the model of the current frame (read before the frame changes).
int16_t step_animation(uint32_t object, int32_t counter, int32_t startTime) {
    const bool paused = load<int16_t>(kPauseRecord + kPauseWord) != 0;
    if (load<uint8_t>(object + kObjectAnimation) == 1) {
        const int16_t model = load<int16_t>(kSecondModels + 2 * load<uint8_t>(object + kObjectFrame));
        if (paused) return model;
        store<uint8_t>(object + kObjectFrame, static_cast<uint8_t>(load<uint8_t>(object + kObjectFrame) + 1));
        if (load<uint8_t>(object + kObjectFrame) == kSecondFrameCount) {
            store<uint8_t>(object + kObjectAnimation, 0);
            store<uint8_t>(object + kObjectFrame, 0);
        }
        return model;
    }
    const int16_t model = load<int16_t>(kFirstModels + 2 * load<uint8_t>(object + kObjectFrame));
    if (!paused && load<uint8_t>(kFirstAnimationOn) != 0) {
        const int32_t next = static_cast<int32_t>(load<uint8_t>(object + kObjectFrame)) + 1;
        store<uint8_t>(object + kObjectFrame, static_cast<uint8_t>(game_mod(next, kFirstFrameCount)));
    }
    if (counter == startTime) {
        call_game(kPlaySound, kStartSound);
        store<uint8_t>(object + kObjectFrame, 0);
        store<uint8_t>(object + kObjectAnimation, 1);
    }
    return model;
}

// The orientation: for the first 25 counts from the start time the world heading with a swing about x, turned by
// the clock's heading (a product with the swing matrix kept in the frame); otherwise only a heading - an eighth of
// a turn in clock phase 10, else the clock's.
void set_orientation(ContextPointer context, uint32_t localMatrix, int32_t counter, int32_t startTime) {
    const bool swinging = counter > 0 && startTime > 0 && counter >= startTime &&
                          counter < static_cast<int32_t>(static_cast<uint32_t>(startTime) + kSwingCounts);
    if (swinging) {
        const uint32_t count = static_cast<uint32_t>(counter - startTime);
        const uint32_t world = load<uint32_t>(context.address + kCtxWorld);
        set_rotation_y(static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(world + kWorldHeading))));
        math::rotate_current_x(load<uint32_t>(kSwingAngles + 4 * count));
        gfx::vector_unit::store_matrix(localMatrix);
        set_rotation_y(clock_heading(context));
        math::multiply_current_by(localMatrix);
    } else if (load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockPhase) == kPhaseFixedHeading) {
        set_rotation_y(kFixedHeading);
    } else {
        set_rotation_y(clock_heading(context));
    }
}

// The attached draw: the translation of the player's pose matrix (probing the pose first when the player's flags
// do not have it), lifted with the animation frame, on an identity rotation turned by an eighth of a turn.
void draw_attached(ContextPointer context, int16_t model) {
    const uint32_t state = load<uint32_t>(context.address + kCtxState);
    const uint32_t player =
        load<uint32_t>(context.address + kCtxPlayers + 4 * load<uint32_t>(state + kStateSelectedPlayer));
    const bool secondSide = load<uint8_t>(player + kPlayerSide) != 0;
    const uint32_t pose = secondSide ? kPoseSecondSide : kPoseFirstSide;
    const uint32_t mask = secondSide ? kMaskSecondSide : kMaskFirstSide;
    uint32_t matrices = player;
    if ((load<uint32_t>(player + kPlayerPoseFlags) & load<uint32_t>(kPoseFlagTable + 4 * pose)) == 0) {
        matrices = load<uint32_t>(context.address + kCtxProbeOutput);
        call_game(kProbePose, player, mask, load<float>(player + kPlayerAnimFrame));
    }
    gfx::vector_unit::load_matrix(matrices + kPlayerPoseMatrices + 64 * pose);
    const float* m = math::current_matrix();
    const float x = m[12], y = m[13], z = m[14];

    gfx::vector_unit::load_identity();
    const float lifted = kLiftPerFrame * load<float>(player + kPlayerAnimFrame) + y;
    gfx::vector_unit::translate(x, lifted + kLiftBase, z);
    math::rotate_current_y(kFixedHeading);
    draw(model);
}

}  // namespace

// stadium_draw_object_models(object): advances the object's animation, orients it, draws it at the fixed spot and
// then either on the player's pose matrix (attach modes 1 and 2) or three more times at the offsets from the spot.
void draw_object_models(uint32_t object, ContextPointer context) {
    math::require_single_moves("stadium_draw_object_models entered with FPSCR.SZ=1");
    GuestFrame frame(kFrameBytes);
    const uint32_t world = load<uint32_t>(context.address + kCtxWorld);
    const int32_t startTime = load<int32_t>(world + kWorldStartTime);
    const int32_t counter = load<int32_t>(world + kWorldCounter);
    const int16_t model = step_animation(object, counter, startTime);
    set_orientation(context, frame[kLocalMatrix], counter, startTime);

    // The spot's copy is kept in the frame: each move changes one coordinate of it and reloads all three.
    float x = load<float>(kSpot), y = load<float>(kSpot + 4), z = load<float>(kSpot + 8);
    set_translation(x, y, z);
    draw(model);
    x = x + kFirstOffsetX;
    set_translation(x, y, z);

    const uint8_t attach = load<uint8_t>(kAttachMode);
    if (attach == 1 || attach == 2) {
        draw_attached(context, model);
        return;
    }
    draw(model);
    const float* m = math::current_matrix();
    x = m[12], y = m[13], z = m[14];    // re-read after the draw, as the original stores them back
    z = z + kOffsetZ;
    set_translation(x, y, z);
    draw(model);
    x = x + kSecondOffsetX;
    set_translation(x, y, z);
    draw(model);
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0F99DA, stadium_draw_object_models, game::stadium::draw_object_models)
