// A loose effect piece the ball can knock about (the effect table's step calls this for every entry while the
// match record's option 0x20 is set). A piece flies under gravity while spinning, comes to rest on the ground, and
// is kicked off again when the ball, moving and low, passes close to it. It is drawn while the ball is within 20
// units.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "gfx/vector_unit.h"
#include "hud/matrix_steps.h"
#include "math/fsca.h"

namespace vs2::game::gfx {
namespace {

namespace vu = vector_unit;

constexpr uint32_t kSetDrawScale = 0x0C02B420;   // gfx_set_ctx_1(scale)
constexpr uint32_t kDrawModel = 0x0C1145A6;      // model_draw_index_unit(model) with XMTRX
constexpr uint32_t kPlaySound = 0x0C11603E;      // snd_play_se_a(id)

constexpr uint32_t kFrameStep = 0x0C29E120;      // s32: time of this tick in 1/256 frames
constexpr uint32_t kMotionHold = 0x0C2D8198 + 280;   // s16: non-zero holds every animation
constexpr uint32_t kDrift = 0x0C12F074;          // 32 pairs of floats (horizontal, vertical), by spin angle
constexpr uint32_t kPieceModels = 0x0C12F174;    // s16 model per piece kind

// Piece record.
constexpr uint32_t kPieceKind = 0x00;     // u8: model and sound pitch
constexpr uint32_t kPieceState = 0x01;    // u8: kFlying or kResting
constexpr uint32_t kPieceAngle = 0x02;    // u16: spin angle (binary)
constexpr uint32_t kPieceSpin = 0x04;     // u16: spin speed
constexpr uint32_t kPieceX = 0x08, kPieceY = 0x0C, kPieceZ = 0x10;
constexpr uint32_t kPieceVX = 0x14, kPieceVY = 0x18, kPieceVZ = 0x1C;
constexpr uint8_t kFlying = 0, kResting = 1;

constexpr float kTickUnit = 0x1p-8f;               // 1/256 frame
constexpr float kDamping = 0.9f;                    // 0x3F666666
constexpr float kGravity = 0x1.64c728p-9f;         // 0.002722 (0x3B326394)
constexpr float kFallingDamping = 0x1.999998p-2f;  // the game's 0.4 (0x3ECCCCCC)
constexpr uint16_t kRisingSpin = 2048, kFallingSpin = 512;
constexpr float kGroundHeight = 0x1.47ae14p-6f;    // 0.02 (0x3CA3D70A)
constexpr float kDrawDistanceSquared = 400.0f;
constexpr float kDrawScale = 0.75f;
constexpr float kMinKickSpeedPerTick = 0x1.999998p-5f;   // the game's 0.05 (0x3D4CCCCC), per frame step
constexpr float kKickReach = 0x1.efb2aap-2f;             // 0.48408 (0x3EF7D955)
constexpr uint32_t kKickSound = 268;
constexpr uint16_t kKickSpinBase = 256, kKickSpinPerKind = 16;

// (dx, dz, 0, 0) and (dx, dy, dz, 0) squared with `fipr`, as the original computes them.
float length_squared(float dx, float dy, float dz) {
    g_cpu.fr.f[4] = dx;
    g_cpu.fr.f[5] = dy;
    g_cpu.fr.f[6] = dz;
    g_cpu.fr.f[7] = 0.0f;
    op_fipr(&g_cpu, 1, 1);
    return g_cpu.fr.f[7];
}

bool ball_near(uint32_t piece, float ballX, float ballZ) {
    const float dx = ballX - load<float>(piece + kPieceX);
    const float dz = ballZ - load<float>(piece + kPieceZ);
    return kDrawDistanceSquared > vu::planar_length_squared(dx, dz);
}

// Flight: damping, gravity, the drift picked by the spin angle, the move and the spin; landing below 0.02.
void fly(uint32_t piece, float tick) {
    const float damping = tick * kDamping;
    store<float>(piece + kPieceVX, load<float>(piece + kPieceVX) * damping);
    store<float>(piece + kPieceVZ, load<float>(piece + kPieceVZ) * damping);
    const float gravity = tick * kGravity;
    if (0.0f > load<float>(piece + kPieceVY)) {
        store<float>(piece + kPieceVY, load<float>(piece + kPieceVY) * kFallingDamping);
        store<uint16_t>(piece + kPieceSpin, kFallingSpin);
    } else {
        store<float>(piece + kPieceVY, load<float>(piece + kPieceVY) * damping);
        store<uint16_t>(piece + kPieceSpin, kRisingSpin);
    }
    store<float>(piece + kPieceVY, load<float>(piece + kPieceVY) - gravity);

    // Both horizontal components drift by the pair's first float.
    const uint32_t drift = kDrift + 8 * ((load<uint16_t>(piece + kPieceAngle) >> 11) & 31);
    store<float>(piece + kPieceVX, tick * load<float>(drift) + load<float>(piece + kPieceVX));
    store<float>(piece + kPieceVZ, tick * load<float>(drift) + load<float>(piece + kPieceVZ));
    store<float>(piece + kPieceVY, tick * load<float>(drift + 4) + load<float>(piece + kPieceVY));
    store<float>(piece + kPieceX, load<float>(piece + kPieceX) + load<float>(piece + kPieceVX));
    store<float>(piece + kPieceY, load<float>(piece + kPieceY) + load<float>(piece + kPieceVY));
    store<float>(piece + kPieceZ, load<float>(piece + kPieceZ) + load<float>(piece + kPieceVZ));

    const uint32_t turn = multiply_32(load<uint32_t>(kFrameStep), load<uint16_t>(piece + kPieceSpin)) >> 8;
    store<uint16_t>(piece + kPieceAngle, static_cast<uint16_t>(load<int16_t>(piece + kPieceAngle) + turn));

    if (!(load<float>(piece + kPieceY) > kGroundHeight)) {
        store<uint8_t>(piece + kPieceState, kResting);
        store<float>(piece + kPieceY, kGroundHeight);
    }
}

// A resting piece is kicked when the ball moved more than 0.05 per frame step (half the sum of the moves along x and
// z since the other sample), is below 0.48408 and within 0.48408 of it: it takes the ball's move as its velocity
// and spins by its kind.
void maybe_kick(uint32_t piece, float tick, float ballX, float ballY, float ballZ, float otherX, float otherZ) {
    const float moveZ = ballZ - otherZ;
    const float moveX = ballX - otherX;
    const float speed = (std::fabs(moveX) + std::fabs(moveZ)) * 0.5f;
    if (!(speed > tick * kMinKickSpeedPerTick)) return;
    if (!(kKickReach > ballY)) return;
    const float distanceSquared = length_squared(ballX - load<float>(piece + kPieceX),
                                                 ballY - load<float>(piece + kPieceY),
                                                 ballZ - load<float>(piece + kPieceZ));
    if (!(kKickReach * kKickReach > distanceSquared)) return;
    store<float>(piece + kPieceVX, moveX);
    store<float>(piece + kPieceVY, speed);
    store<float>(piece + kPieceVZ, moveZ);
    store<uint8_t>(piece + kPieceState, kFlying);
    store<uint16_t>(piece + kPieceAngle, 0);
    store<uint16_t>(piece + kPieceSpin, static_cast<uint16_t>(load<uint8_t>(piece + kPieceKind) * kKickSpinPerKind +
                                                              kKickSpinBase));
    call_game<void>(kPlaySound, kKickSound);
}

// Steps the piece and sets XMTRX for drawing it; false when it is not drawn.
bool step(uint32_t piece, float ballX, float ballY, float ballZ, float otherX, float otherZ) {
    constexpr uint32_t kFrameBytes = 44;   // r13, fr12..fr15, pr, macl and 16 bytes of locals
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    const float tick = static_cast<float>(load<int32_t>(kFrameStep)) * kTickUnit;
    const uint8_t state = load<uint8_t>(piece + kPieceState);
    if (state == kFlying) {
        if (load<int16_t>(kMotionHold) == 0) fly(piece, tick);
        if (!ball_near(piece, ballX, ballZ)) return false;
        // Spinning: about z, then about x, by the same angle, scaled to three quarters.
        hud::matrix_steps::place_at(piece + kPieceX);
        const math::SineCosine spin = math::fsca_sin_cos(load<uint16_t>(piece + kPieceAngle));
        vu::rotate_z(spin.sin, spin.cos);
        vu::rotate_x(spin.sin, spin.cos);
        hud::matrix_steps::scale_columns(kDrawScale, kDrawScale, kDrawScale);
        call_game<void>(kSetDrawScale, kDrawScale);
        return true;
    }
    if (state == kResting) {
        if (load<int16_t>(kMotionHold) == 0) maybe_kick(piece, tick, ballX, ballY, ballZ, otherX, otherZ);
        if (!ball_near(piece, ballX, ballZ)) return false;
        hud::matrix_steps::place_at(piece + kPieceX);
        return true;
    }
    return false;
}

}  // namespace

// (piece, ball x, y, z, other sample x, z). The draw is a tail call, made after the frame and MACL are restored.
void effect_loose_piece_step(uint32_t piece, float ballX, float ballY, float ballZ, float otherX, float otherZ) {
    vu::require_single_moves("effect_loose_piece_step entered with FPSCR.SZ=1");
    if (!step(piece, ballX, ballY, ballZ, otherX, otherZ)) return;
    const uint32_t model = static_cast<uint32_t>(static_cast<int32_t>(
        load<int16_t>(kPieceModels + 2 * static_cast<uint32_t>(load<uint8_t>(piece + kPieceKind)))));
    tail_call_game<void>(kDrawModel, model);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C090F90, effect_loose_piece_step, game::gfx::effect_loose_piece_step)
