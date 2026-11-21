// The per-frame step of a ball-follower slot record (one of the four at 0C2E65A4): a small object that waits near
// the ball, is launched with the ball's velocity, falls and bounces, and is drawn as model 29045 - or, in its last
// state, is drawn in the hand of a player.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "math/current_matrix.h"
#include "player/context.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kDrawModel = 0x0C1145A6;    // model_draw_index_unit(id)
constexpr uint32_t kPlaySound = 0x0C11603E;    // snd_play_se_a(id)
constexpr uint32_t kTurnRate = 0x0C29E120;     // s32: frame rate scale; step = rate / 256
constexpr uint32_t kReplayMode = 0x0C29E168;   // s8: 5 silences the launch sound
constexpr uint32_t kSlotModel = 29045;
constexpr uint32_t kLaunchSound = 272;

// The slot record.
constexpr uint32_t kState = 1;          // u8: 0 waiting, 1 flying, 2 resting, 3 waiting for the holder, 4 held
constexpr uint32_t kSpin = 2;           // s16 binary angle
constexpr uint32_t kPosition = 4;       // x, y, z
constexpr uint32_t kVelocity = 16;      // x, y, z

// Context words used besides context.h's.
constexpr uint32_t kCtxWorld = 0x04, kCtxState = 0x08, kCtxCamera = 0x1C;
constexpr uint32_t kWorldBall = 14488, kWorldPreviousBall = 14492;     // ball records (position at +8, +12, +16)
constexpr uint32_t kStateHolder = 176;  // s32 in the state record: player-table index of the holder, -2 none
constexpr uint32_t kCameraMode = 204;   // u8
constexpr uint32_t kClockPhase = 16;    // s16 in the context's +0x34 record

// Player record fields.
constexpr uint32_t kPlayerAnimation = 68;    // s16
constexpr uint32_t kPlayerReach = 1184;      // float
constexpr uint32_t kPlayerSide = 14;         // u8
constexpr uint32_t kPlayerSquad = 3328;      // the player's squad record; its word +500 is a partner index
constexpr uint32_t kSquadPartner = 500;
constexpr uint32_t kPlayerSlotMatrices = 1920;

float position(uint32_t slot, int axis) { return load<float>(slot + kPosition + 4 * axis); }
float velocity(uint32_t slot, int axis) { return load<float>(slot + kVelocity + 4 * axis); }

uint32_t context_record(ContextPointer context, uint32_t offset) { return context_word(context, offset); }

// The player who holds the slot: the state record's holder; with camera mode 8 its squad partner when the partner
// plays animation 564, the holder plays 561 or 566 beyond reach 60, or the partner plays 563 beyond reach 60; in
// match phase 19 the fifth player of the side opposite the options' side.
uint32_t holder(ContextPointer context) {
    constexpr int32_t kNoHolder = -2;
    constexpr float kReachLimit = 60.0f;
    const uint32_t stateRecord = context_record(context, kCtxState);
    uint32_t player = 0;
    if (load<int32_t>(stateRecord + kStateHolder) != kNoHolder)
        player = context_word(context, kCtxPlayers + 4 * load<uint32_t>(stateRecord + kStateHolder));

    if (load<uint8_t>(context_record(context, kCtxCamera) + kCameraMode) == 8) {
        const uint32_t first = context_word(context, kCtxPlayers + 4 * load<uint32_t>(stateRecord + kStateHolder));
        const uint32_t squad = load<uint32_t>(first + kPlayerSquad);
        const uint32_t partner = context_word(context, kCtxPlayers + 4 * load<uint32_t>(squad + kSquadPartner));
        const float partnerReach = load<float>(partner + kPlayerReach);
        const float holderReach = load<float>(player + kPlayerReach);
        const uint16_t holderAnimation = static_cast<uint16_t>(load<int16_t>(player + kPlayerAnimation));
        const uint16_t partnerAnimation = static_cast<uint16_t>(load<int16_t>(partner + kPlayerAnimation));
        if (partnerAnimation == 564 || (holderReach > kReachLimit && holderAnimation == 561) ||
            (holderReach > kReachLimit && holderAnimation == 566) ||
            (partnerReach > kReachLimit && partnerAnimation == 563))
            player = partner;
    }

    if (load<int16_t>(context_record(context, kCtxClock) + kClockPhase) == 19) {
        const int32_t otherSide = 1 - load<int8_t>(context_record(context, kCtxOptions) + 10);
        player = context_word(context, kCtxPlayers + 4 * static_cast<uint32_t>(otherSide * 11 + 4));
    }
    return player;
}

// Steps the slot and prepares the current matrix for drawing it; false when nothing is drawn.
bool step_and_place(ContextPointer context, uint32_t slot) {
    constexpr float kFollowDistance = 30.0f;
    constexpr float kCatchDistance = 0x1.b66f92p-3f;    // 0.21408 (0x3E5B37C9)
    constexpr float kCatchHeight = 0x1.419e2ep-2f;      // 0.31408 (0x3EA0CF17)
    constexpr float kLaunchLift = 0x1.999998p-4f;       // 0.1 (0x3DCCCCCC)
    constexpr float kGravity = 0x1.64c728p-9f;          // 0.002722 (0x3B326394)
    constexpr float kRestSpeed = 0x1.47AE14p-7f;        // 0.01 (0x3C23D70A)
    constexpr float kDrawLift = 0x1.999998p-5f;         // 0.05 (0x3D4CCCCC)
    constexpr float kHandOffset = -0x1.3fe5c8p-4f;      // -0.0781 (0xBD9FF2E4)
    constexpr float kHandDepth = 0.0625f;
    constexpr uint8_t kWaiting = 0, kFlying = 1, kHolderWait = 3, kHeld = 4;
    constexpr int16_t kPhaseNoFollow = 2;

    const SavedMacl savedMacl;    // the original saves and restores MACL around its multiply
    GuestFrame frame(36);         // saved r11..r13, fr14, fr15, pr, macl and 8 bytes of locals
    const uint32_t player = holder(context);

    if (load<int32_t>(kTurnRate) > 0) {
        g_cpu.fpul = load<uint32_t>(kTurnRate);
        const uint32_t ball = load<uint32_t>(context_record(context, kCtxWorld) + kWorldBall);
        const float dx = position(slot, 0) - load<float>(ball + 8);
        const float dz = position(slot, 2) - load<float>(ball + 16);
        const float distance = std::sqrt(dx * dx + dz * dz);
        const float step = static_cast<float>(load<int32_t>(kTurnRate)) / 256.0f;
        const int16_t phase = load<int16_t>(context_record(context, kCtxClock) + kClockPhase);
        if (distance > kFollowDistance && phase == kPhaseNoFollow) return false;

        const auto advance_state = [&] { store<uint8_t>(slot + kState, load<uint8_t>(slot + kState) + 1); };
        switch (load<uint8_t>(slot + kState)) {
            case kWaiting: {
                if (!(kCatchDistance > distance)) break;
                const uint32_t world = context_record(context, kCtxWorld);
                if (!(kCatchHeight > load<float>(load<uint32_t>(world + kWorldBall) + 12))) break;
                // Launched with the ball's last displacement per step, upward.
                for (int axis = 0; axis < 3; ++axis) {
                    const uint32_t now = load<uint32_t>(context_record(context, kCtxWorld) + kWorldBall);
                    const uint32_t before = load<uint32_t>(context_record(context, kCtxWorld) + kWorldPreviousBall);
                    const float delta = load<float>(now + 8 + 4 * axis) - load<float>(before + 8 + 4 * axis);
                    store<float>(slot + kVelocity + 4 * axis, delta / step);
                }
                if (0.0f > velocity(slot, 1)) store<float>(slot + kVelocity + 4, -velocity(slot, 1));
                g_cpu.fpul = 0x3DCCCCCC;    // the original moves the constant through FPUL
                store<float>(slot + kVelocity + 4, velocity(slot, 1) - kLaunchLift);
                if (load<int8_t>(kReplayMode) != 5) call_game(kPlaySound, kLaunchSound);
                advance_state();
                break;
            }
            case kFlying: {
                store<float>(slot + kPosition, step * velocity(slot, 0) + position(slot, 0));
                store<float>(slot + kPosition + 4, step * velocity(slot, 1) + position(slot, 1));
                g_cpu.fpul = 0x3B326394;    // kGravity, moved through FPUL
                const float fall = step * kGravity;
                store<float>(slot + kPosition + 8, step * velocity(slot, 2) + position(slot, 2));
                store<float>(slot + kVelocity + 4, velocity(slot, 1) - fall);
                const uint32_t rate = load<uint32_t>(kTurnRate);
                store<uint16_t>(slot + kSpin, static_cast<uint16_t>(load<int16_t>(slot + kSpin) + 6 * rate));
                if (!(0.0f > position(slot, 1))) break;
                // Bounce: on the ground, half the speed, the vertical speed reversed.
                store<float>(slot + kPosition + 4, 0.0f);
                store<float>(slot + kVelocity, velocity(slot, 0) * 0.5f);
                g_cpu.fpul = 0xBF000000;    // -0.5, moved through FPUL
                store<float>(slot + kVelocity + 8, velocity(slot, 2) * 0.5f);
                store<float>(slot + kVelocity + 4, velocity(slot, 1) * -0.5f);
                if (!(kRestSpeed > velocity(slot, 1))) break;
                store<uint16_t>(slot + kSpin, 0);
                store<uint8_t>(slot + kState, 2);
                break;
            }
            case kHolderWait:
                if (load<int16_t>(player + kPlayerAnimation) == 576) advance_state();
                break;
            default:
                break;
        }
    }

    math::require_single_moves("player slot_record_step with FPSCR.SZ=1");
    if (load<uint8_t>(slot + kState) == kHeld) {
        if (player == 0) return false;
        // In the holder's hand: its slot matrix 18 (side 0) or 19, offset and turned to face the camera side.
        const uint8_t side = load<uint8_t>(player + kPlayerSide);
        uint32_t matrixSlot = side == 0 ? 18 : 19;
        float depth = side == 0 ? kHandDepth : -kHandDepth;
        uint32_t turn = side == 0 ? 26520 : 3060;
        if (load<int16_t>(context_record(context, kCtxClock) + kClockPhase) == 19) {
            depth = kHandDepth;
            turn = 26520;
            matrixSlot = 18;
        }
        float* m = math::current_matrix();
        const uint32_t matrix = player + kPlayerSlotMatrices + 64 * matrixSlot;
        for (int i = 0; i < 16; ++i) m[i] = load<float>(matrix + 4 * i);
        math::store_column(m, 3, math::transform(m, {0.0f, kHandOffset, -depth, 1.0f}));
        math::rotate_current_y(turn);
    } else {
        float* m = math::current_matrix();
        for (int i = 0; i < 16; ++i) m[i] = i % 5 == 0 ? 1.0f : 0.0f;
        math::store_column(m, 3, math::transform(m, {position(slot, 0), position(slot, 1) + kDrawLift,
                                                     position(slot, 2), 1.0f}));
        if (load<int16_t>(slot + kSpin) != 0) {
            math::rotate_current_x(load<uint16_t>(slot + kSpin));
            math::rotate_current_z(load<uint16_t>(slot + kSpin));
        }
    }
    return true;
}

}  // namespace

void slot_record_step(ContextPointer context, uint32_t slot) {
    if (step_and_place(context, slot)) tail_call_game(kDrawModel, kSlotModel);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C08EAE0, ai_slot_record_step, game::player::slot_record_step)
