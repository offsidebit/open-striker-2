// The stadium effects that move around the camera: the per-entry steps the effect table's frame step calls
// (effect_table_frame_step, effect_frame.cpp) and the draw of one static effect of the stadium sections.
//
// An effect record: u8 state at +1, a 16-bit drift angle at +2 or spin angle at +6, the position x / y / z at +8 /
// +12 / +16, two floats at +20 / +24 (speeds and the draw fraction, by state), and for the dropping effect four
// points at +32 (12 bytes each: trail points while it falls, burst pieces after it lands) with the burst pieces'
// velocities at +80.
//
// Register protocol. Every matrix is built in XMTRX the way vector_unit.h models it (pair moves after `fschg`,
// frchg block loads); the callees (gfx_get_matrix_block, gfx_set_ctx_1, rand_float_abs, the model draws and the
// context's direction routine) take their arguments in r4 / fr4 / fr5 and read the rest from XMTRX and the context
// in r14, which these functions never change. The originals' front-bank scratch values (fr0..fr11 left by the
// vector moves) are not mirrored, as in the other matrix rewrites (stadium/object_models.cpp).
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "math/current_matrix.h"

namespace vs2::game::gfx {
namespace {

namespace vu = vector_unit;

constexpr uint32_t kMatrixBlock = 0x0C11442C;     // gfx_get_matrix_block() -> 16 floats: the view matrix
constexpr uint32_t kSetDrawScale = 0x0C02B420;    // gfx_set_ctx_1(scale)
constexpr uint32_t kRandomFloat = 0x0C10AA1C;     // rand_float_abs() -> [0, 1], uses the context
constexpr uint32_t kDrawModelUnit = 0x0C1145A6;   // model_draw_index_unit(model)
constexpr uint32_t kDrawModelFast = 0x0C1146EE;   // model_draw_index_fast(model)
constexpr uint32_t kDrawModelLerp = 0x0C1146F0;   // model_draw_index_lerp_fast(model, fraction)

constexpr uint32_t kFrameStep = 0x0C29E120;    // s32: time of this tick in 1/256 frames
constexpr uint32_t kMotionHold = 0x0C2D82B0;   // s16: non-zero holds every animation
constexpr uint32_t kDrift = 0x0C12F074;        // 32 pairs of floats (x, z), by the drift angle's top five bits

// Effect record.
constexpr uint32_t kState = 1;                      // u8
constexpr uint32_t kDriftAngle = 2, kSpinAngle = 6; // 16-bit binary angles
constexpr uint32_t kX = 8, kY = 12, kZ = 16;
constexpr uint32_t kSpeed = 20, kRise = 24;         // floats
constexpr uint32_t kPoints = 32, kVelocities = 80, kPointBytes = 12;
constexpr uint32_t kPointCount = 4;

constexpr float kTickUnit = 0x1p-8f;   // 1/256 frame

float field(uint32_t effect, uint32_t offset) { return load<float>(effect + offset); }
void set_field(uint32_t effect, uint32_t offset, float value) { store<float>(effect + offset, value); }

// The effect stays within 6 units of (x, z): a coordinate more than 6 away is moved 12 units back.
void wrap_around(uint32_t effect, float x, float z) {
    constexpr float kReach = 6.0f, kSpan = 12.0f, kNegativeReach = -6.0f;
    if (field(effect, kX) - x > kReach) set_field(effect, kX, field(effect, kX) - kSpan);
    if (field(effect, kZ) - z > kReach) set_field(effect, kZ, field(effect, kZ) - kSpan);
    if (kNegativeReach > field(effect, kX) - x) set_field(effect, kX, field(effect, kX) + kSpan);
    if (kNegativeReach > field(effect, kZ) - z) set_field(effect, kZ, field(effect, kZ) + kSpan);
}

// XMTRX = the view matrix translated to (x, y, z), with its upper 3x3 replaced by the identity (the model faces the
// screen); the bottom row (+3, +7, +11) is the view matrix's. The original saves the translation column on its
// stack and reloads it with the identity - a bit copy.
void place_facing_screen(float x, float y, float z) {
    vu::load_matrix(call_game<uint32_t>(kMatrixBlock));
    vu::translate(x, y, z);
    float* m = vu::xmtrx();
    m[0] = 1.0f, m[1] = 0.0f, m[2] = 0.0f;
    m[4] = 0.0f, m[5] = 1.0f, m[6] = 0.0f;
    m[8] = 0.0f, m[9] = 0.0f, m[10] = 1.0f;
}

// XMTRX columns 0..2 scaled; FPUL keeps the bits of +15, where the library parks fr15 during the frchg sequence.
void scale_matrix(float sx, float sy, float sz) {
    vu::scale_columns(sx, sy, sz);
    g_cpu.fpul = g_cpu.xf.u[15];
}

// The tick in 1/256 frames scaled by `unit`, 0 while animations are held.
float tick(float unit) {
    const float scaled = static_cast<float>(load<int32_t>(kFrameStep)) * unit;
    return load<int16_t>(kMotionHold) != 0 ? 0.0f : scaled;
}

}  // namespace

// effect_table_draw_entry @0C0912EC (effect, x, z): a drifting effect. Unless animations are held, its drift angle
// advances by the tick, it drifts by the drift table's entry for the angle, falls 0.01 per frame (back to 5 below
// the ground) and is kept within 6 units of (x, z). Then model 29046 is drawn there facing the screen.
void effect_drift_step(uint32_t effect, float x, float z) {
    constexpr float kFallPerFrame = 0x1.47ae14p-7f;   // 0.01 (0x3C23D70A)
    constexpr float kRestartHeight = 5.0f;
    constexpr uint32_t kModel = 29046;
    constexpr uint32_t kAngleShift = 11, kAngleMask = 31, kDriftBytes = 8;
    vu::require_single_moves("effect_table_draw_entry");
    GuestFrame frame(20);   // r13, pr and 12 bytes of locals
    const int32_t step = load<int32_t>(kFrameStep);
    float frames = static_cast<float>(step);
    frames = frames * kTickUnit;
    if (load<int16_t>(kMotionHold) == 0) {
        store<uint16_t>(effect + kDriftAngle,
                        static_cast<uint16_t>(static_cast<int32_t>(load<int16_t>(effect + kDriftAngle)) + step));
        const uint32_t angle = (static_cast<uint32_t>(load<uint16_t>(effect + kDriftAngle)) >> kAngleShift) & kAngleMask;
        const uint32_t drift = kDrift + angle * kDriftBytes;
        set_field(effect, kX, frames * load<float>(drift) + field(effect, kX));
        set_field(effect, kZ, frames * load<float>(drift + 4) + field(effect, kZ));
        g_cpu.fpul = float_bits(kFallPerFrame);
        const float fall = -(frames * kFallPerFrame);
        const float y = field(effect, kY) + fall;
        set_field(effect, kY, y);
        if (0.0f > y) set_field(effect, kY, kRestartHeight);
        wrap_around(effect, x, z);
    }
    place_facing_screen(field(effect, kX), field(effect, kY), field(effect, kZ));
    call_game(kDrawModelFast, kModel);
}

// effect_table_draw_particles @0C091464 (effect, x, z): a dropping effect with a burst. Its state (+1):
//  0 - falling: it spins (+6) and falls at its speed (+20) while drifting in x at half of it; once below the ground
//      it bursts into four pieces at random spots around it, flying off at random speeds (state 1). Otherwise it is
//      kept within 6 units of (x, z) and drawn (model 29065 at 1.4 times, spinning), followed by a trail of its last
//      four positions drawn smaller and fainter.
//  1 - burst: the pieces are drawn (fraction +20) and fly under gravity, and so does the centre (+24 its rising
//      speed) while the fraction shrinks by 0.01 per frame; below 0.01 the effect restarts falling from 7 units up
//      at a random speed (state 0).
// Other states draw nothing.
void effect_drop_step(uint32_t effect, float x, float z) {
    constexpr float kFrameUnit = 0x1.555554p-8f;   // the game's 1/192 (0x3BAAAAAA)
    constexpr float kSpinPerFrame = 2048.0f;
    constexpr float kDriftShare = 0.5f;
    constexpr float kTrailFade = 0x1.999998p-4f;   // the game's 0.1 (0x3DCCCCCC)
    constexpr uint32_t kModel = 29065;
    constexpr uint8_t kFalling = 0, kBurst = 1;
    constexpr uint32_t kFrameBytes = 6 * 4 + 4 * 4 + 4 + 24;   // r8..r13, fr12..fr15, pr and 24 bytes of locals
    vu::require_single_moves("effect_table_draw_particles");
    GuestFrame frame(kFrameBytes);
    const float frames = tick(kFrameUnit);
    const uint8_t state = load<uint8_t>(effect + kState);

    if (state == kFalling) {
        const float spin = frames * kSpinPerFrame;
        const uint32_t turn = op_ftrc(spin);
        g_cpu.fpul = float_bits(kDriftShare);
        store<uint16_t>(effect + kSpinAngle,
                        static_cast<uint16_t>(static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(effect + kSpinAngle))) + turn));
        const float drift = field(effect, kSpeed) * frames;
        set_field(effect, kX, kDriftShare * drift + field(effect, kX));
        const float fall = -(field(effect, kSpeed) * frames);
        set_field(effect, kY, field(effect, kY) + fall);

        if (0.0f > field(effect, kY)) {
            // The burst: four pieces around the effect, on the ground, with random velocities.
            constexpr float kSpread = 0x1.999998p-4f;        // 0.1 (0x3DCCCCCC)
            constexpr float kSpreadOffset = -0x1.999998p-5f; // -0.05 (0xBD4CCCCC)
            constexpr float kKick = 0x1.eb851ep-5f;          // 0.06 (0x3D75C28F)
            constexpr float kKickOffset = -0x1.eb851ep-6f;   // -0.03 (0xBCF5C28F)
            constexpr float kLift = 0x1.eb851ep-6f;          // 0.03 (0x3CF5C28F)
            for (uint32_t offset = 0; offset < kPointCount * kPointBytes; offset += kPointBytes) {
                const uint32_t point = effect + kPoints + offset;
                const uint32_t velocity = effect + kVelocities + offset;
                float random;
                {
                    PushedWords pushed{point};
                    random = call_game<float>(kRandomFloat);
                }
                store<float>(point, random * kSpread + field(effect, kX) + kSpreadOffset);
                {
                    PushedWords pushed{point + 8};
                    random = call_game<float>(kRandomFloat);
                }
                store<float>(point + 8, random * kSpread + field(effect, kZ) + kSpreadOffset);
                store<float>(point + 4, 0.0f);
                {
                    PushedWords pushed{velocity};
                    random = call_game<float>(kRandomFloat);
                }
                store<float>(velocity, random * kKick + kKickOffset);
                {
                    PushedWords pushed{velocity + 8};
                    random = call_game<float>(kRandomFloat);
                }
                store<float>(velocity + 8, random * kKick + kKickOffset);
                {
                    PushedWords pushed{velocity + 4};
                    random = call_game<float>(kRandomFloat);
                }
                store<float>(velocity + 4, random * kLift + kLift);
            }
            set_field(effect, kY, 0.0f);
            set_field(effect, kRise, field(effect, kSpeed));
            set_field(effect, kSpeed, 1.0f);
            store<uint8_t>(effect + kState, kBurst);
            return;
        }

        constexpr float kSize = 0x1.666666p+0f;   // 1.4 (0x3FB33333)
        constexpr float kTrailSteps = 5.0f;
        wrap_around(effect, x, z);
        place_facing_screen(field(effect, kX), field(effect, kY), field(effect, kZ));
        math::rotate_current_z(load<uint16_t>(effect + kSpinAngle));
        scale_matrix(kSize, kSize, kSize);
        call_game(kSetDrawScale, kSize);
        call_game(kDrawModelFast, kModel);
        // The trail, oldest first: each point drawn smaller and fainter the older it is, then moved one step back.
        for (int32_t i = kPointCount - 1; i >= 0; --i) {
            const uint32_t point = effect + kPoints + static_cast<uint32_t>(i) * kPointBytes;
            place_facing_screen(load<float>(point), load<float>(point + 4), load<float>(point + 8));
            math::rotate_current_z(load<uint16_t>(effect + kSpinAngle));
            const float shrink = static_cast<float>(i) / kTrailSteps;
            const float size = kSize - shrink;
            scale_matrix(size, size, 1.0f);
            call_game(kSetDrawScale, kSize);
            call_game(kDrawModelLerp, kModel, static_cast<float>(static_cast<int32_t>(kTrailSteps) - i) * kTrailFade);
            if (i > 0) {
                const uint32_t newer = point - kPointBytes;
                store<float>(point, load<float>(newer));
                store<float>(point + 4, load<float>(newer + 4));
                store<float>(point + 8, load<float>(newer + 8));
            }
        }
        set_field(effect, kPoints, field(effect, kX));
        set_field(effect, kPoints + 4, field(effect, kY));
        set_field(effect, kPoints + 8, field(effect, kZ));
        return;
    }

    if (state == kBurst) {
        constexpr float kGravityPerFrame = 0x1.0624dcp-9f;   // 0.002 (0x3B03126E)
        constexpr float kPieceSize = 0x1.999998p-2f;          // the game's 0.4 (0x3ECCCCCC)
        const float gravity = frames * kGravityPerFrame;
        for (uint32_t offset = (kPointCount - 1) * kPointBytes, n = 0; n < kPointCount; ++n, offset -= kPointBytes) {
            const uint32_t point = effect + kPoints + offset;
            const uint32_t velocity = effect + kVelocities + offset;
            place_facing_screen(load<float>(point), load<float>(point + 4), load<float>(point + 8));
            scale_matrix(kPieceSize, kPieceSize, 1.0f);
            call_game(kSetDrawScale, kPieceSize);
            call_game(kDrawModelLerp, kModel, field(effect, kSpeed));
            store<float>(point, frames * load<float>(velocity) + load<float>(point));
            store<float>(point + 4, frames * load<float>(velocity + 4) + load<float>(point + 4));
            store<float>(point + 8, frames * load<float>(velocity + 8) + load<float>(point + 8));
            store<float>(velocity + 4, load<float>(velocity + 4) - gravity);
        }

        constexpr float kDriftPerFrame = 0x1.47ae14p-6f;   // 0.02 (0x3CA3D70A)
        constexpr float kSlowPerFrame = 0x1.0624dcp-8f;    // 0.004 (0x3B83126E)
        constexpr float kShrinkPerFrame = 0x1.47ae14p-7f;  // 0.01 (0x3C23D70A)
        constexpr float kRestartSpeed = 0x1.47ae14p-5f;    // 0.04 (0x3D23D70A)
        constexpr float kRestartHeight = 7.0f;
        place_facing_screen(field(effect, kX), field(effect, kY), field(effect, kZ));
        call_game(kDrawModelLerp, kModel, field(effect, kSpeed));
        set_field(effect, kY, frames * field(effect, kRise) + field(effect, kY));
        set_field(effect, kX, frames * kDriftPerFrame + field(effect, kX));
        g_cpu.fpul = float_bits(kSlowPerFrame);
        const float slow = frames * kSlowPerFrame;
        set_field(effect, kRise, field(effect, kRise) - slow);
        const float shrink = frames * kShrinkPerFrame;
        const float fraction = field(effect, kSpeed) - shrink;
        set_field(effect, kSpeed, fraction);
        if (kShrinkPerFrame > fraction) {
            const float random = call_game<float>(kRandomFloat);
            set_field(effect, kSpeed, random * kRestartSpeed + kRestartSpeed);
            set_field(effect, kY, kRestartHeight);
            store<uint8_t>(effect + kState, kFalling);
        }
    }
}

// effect_frame_draw_unit @0C092914 (index, section, x, y, z): draws static effect `index` of the stadium section
// `section` at (x, y, -z), turned to face along the direction of (x, -z) as the context's direction routine gives
// it (plus half a turn). Its model is the animation table's entry for the effect's frame (the clock record's frame
// counter at +44 plus the index, 128 frames), from the second model set in sections 2..5. Ends with a tail call of
// model_draw_index_unit.
void effect_draw_static(uint32_t index, uint32_t section, float x, float y, float z, ContextPointer context) {
    constexpr uint32_t kContextClock = 52, kClockFrame = 44;
    constexpr uint32_t kFrameMask = 0x7F;
    constexpr uint32_t kModels = 0x0C133584;   // u16 model per frame
    constexpr uint32_t kSecondSetOffset = 544;
    constexpr uint8_t kFirstSecondSet = 2, kLastSecondSet = 5;
    constexpr int32_t kHalfTurn = 32768;
    vu::require_single_moves("effect_frame_draw_unit");
    const uint32_t frameIndex =
        (load<uint32_t>(load<uint32_t>(context.address + kContextClock) + kClockFrame) + (index << 2)) & kFrameMask;
    {
        GuestFrame frame(36);   // r13, fr15, fr14, pr and 20 bytes of locals
        vu::load_identity();
        const float back = -z;
        const int32_t direction = context_angle(context, x, back);
        const uint32_t heading = static_cast<uint16_t>(static_cast<int16_t>(direction) + kHalfTurn);
        vu::translate(x, y, back);
        math::rotate_current_y(heading);
    }
    const uint8_t set = static_cast<uint8_t>(section);
    uint32_t model = load<uint16_t>(kModels + 2 * frameIndex);
    if (set >= kFirstSecondSet && set <= kLastSecondSet) model += kSecondSetOffset;
    tail_call_game(kDrawModelUnit, model);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0912EC, effect_table_draw_entry, game::gfx::effect_drift_step)
VS2_GAME_FUNCTION(0x0C091464, effect_table_draw_particles, game::gfx::effect_drop_step)
VS2_GAME_FUNCTION(0x0C092914, effect_frame_draw_unit, game::gfx::effect_draw_static)
