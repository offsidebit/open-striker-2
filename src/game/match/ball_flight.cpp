// One 1/60 s step of the tracked object of the event ring (the ball, by its physics): drag and gravity on its
// horizontal speed and vertical velocity, then in the air the turn of the velocity by top spin and of the heading by
// side spin, on the ground either rolling (friction and the spin pulling the speed) or a bounce (the impact angle
// scales both velocity parts). The new position goes to +0x2C..+0x34 and the ring's end index is advanced; the
// event ring's state word collects "stopped" bits (1 rolling stopped, 2 landed, 4 no top spin, 8 no side spin).
//
// The object's state (in the ring record): position +0x20/+0x24/+0x28 (x, height, z) and the next position
// +0x2C/+0x30/+0x34, horizontal speed +0x50 (its direction is the heading word +0x4C), vertical velocity +0x54,
// side spin +0x44 and top spin +0x48.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kReadAngleSigned = 0x0C10996E;   // math_read_angle_signed(a, b): context angle of (a, b), folded

// Ring record.
constexpr uint32_t kRingSequence = 0x04, kRingEnd = 0x08;   // s32
constexpr uint32_t kRingLandedAfter = 0x0C;   // s32: samples from the sequence to the landing
constexpr uint32_t kRingLanded = 0x10;        // word: 1 once landed
constexpr uint32_t kRingState = 0x14;         // word: bit 1 rolling (read here; the bits are set in the context's ring)
constexpr uint32_t kRingBounced = 0x1C;       // byte
constexpr uint32_t kX = 0x20, kY = 0x24, kZ = 0x28;
constexpr uint32_t kNextX = 0x2C, kNextY = 0x30, kNextZ = 0x34;
constexpr uint32_t kHeadingCopy = 0x3C;       // u16 in a word, turned with the heading
constexpr uint32_t kSideSpin = 0x44, kTopSpin = 0x48;
constexpr uint32_t kHeading = 0x4C;           // u16 in a word: direction of the horizontal speed
constexpr uint32_t kSpeed = 0x50;             // float: horizontal speed
constexpr uint32_t kVerticalVelocity = 0x54;

constexpr uint32_t kContextRing = 4;          // the event ring whose state word receives the bits
constexpr uint32_t kStoppedRolling = 1, kLanded = 2, kNoTopSpin = 4, kNoSideSpin = 8;

constexpr float kMinSquared = 0x1.ad7f28p-24f;       // the game's 1e-7 (0x33D6BF94)
constexpr float kStepsPerSecond = 60.0f;
constexpr float kStep = 0x1.11111p-6f;               // 1/60 (0x3C888888)
constexpr float kLowHeight = 0x1.333332p-1f;         // the game's 0.6 (0x3F199999)
constexpr float kLowVerticalSpeed = 3.0f;
constexpr float kLowDrag = 0x1.233f22p-7f;           // 0.008888 (0x3C119F91)
constexpr float kLowGravity = -0x1.347aep+4f;        // -19.28 (0xC19A3D70)
constexpr float kDrag = 0x1.5d7ef4p-8f;              // 0.005333 (0x3BAEBF7A)
constexpr float kGravity = -15.0f;
constexpr float kGroundLevel = 0x1.e7c06cp-4f;       // 0.11908 (0x3DF3E036): below it the object is on the ground
constexpr float kRestHeight = 0x1.d3458cp-4f;        // 0.11408 (0x3DE9A2C6)
constexpr float kSpinTurn = 0x1.4e04a8p-12f;         // 0.000318545 (0x39A70254)
constexpr float kRadius = 0x1.6efe88p-1f;            // 0.716786 (0x3F377F44): spin times it is a surface speed
constexpr float kSideSpinTurn = 0x1.999998p-4f;      // the game's 0.1 (0x3DCCCCCC)
constexpr int32_t kHalfTurn = 0x8000;

constexpr float kRollFriction = 0x1.70a3d6p-2f;      // 0.36 (0x3EB851EB)
constexpr float kRollBrake = 0x1.999998p-6f;         // the game's 0.025 (0x3CCCCCCC)
constexpr float kRollStop = 0x1.999998p-5f;          // the game's 0.05 (0x3D4CCCCC)
constexpr float kRollSideSpinKeep = 0x1.da1cacp-1f;  // 0.926 (0x3F6D0E56)
constexpr float kRollPull = 0x1.c28f5cp-4f;          // 0.11 (0x3DE147AE)
constexpr float kRollSpeedCap = 0x1.580e9ep+2f;      // 5.375892 (0x40AC074F)
constexpr float kRollSpinCatch = 0x1.51eb84p-2f;     // 0.33 (0x3EA8F5C2)
constexpr float kMaxRollSpin = 7.5f;

constexpr float kAngleUnit = 16384.0f;               // a quarter turn
constexpr float kBounceBase = -0.5f;
constexpr float kBounceSteep = 0x1.3851eap-2f;       // 0.305 (0x3E9C28F5)
constexpr float kBounceKeepBase = 0x1.666666p-2f;    // 0.35 (0x3EB33333)
constexpr float kBounceKeepFlat = 0x1.428f5cp-1f;    // 0.63 (0x3F2147AE)
constexpr float kBounceStop = 0x1.999998p-2f;        // the game's 0.4 (0x3ECCCCCC)
constexpr float kBounceSideSpinKeep = 0x1.ff7cecp-1f;   // 0.999 (0x3F7FBE76)
constexpr float kBouncePull = 0x1.999998p-3f;        // the game's 0.2 (0x3E4CCCCC)
constexpr float kBounceSpeedCap = 0x1.580e9ep+1f;    // 2.687946 (0x402C074F)
constexpr float kBounceSpinCatch = 0x1.333332p-1f;   // the game's 0.6 (0x3F199999)
constexpr float kMinSpin = 0x1.0624dcp-10f;          // the game's 0.001 (0x3A83126E)

float load_field(uint32_t ring, uint32_t field) { return load<float>(ring + field); }
void store_field(uint32_t ring, uint32_t field, float value) { store<float>(ring + field, value); }

float guarded_root(float squared) { return kMinSquared > squared ? 0.0f : std::sqrt(squared); }

void set_state_bits(ContextPointer context, uint32_t bits) {
    const uint32_t ring = load<uint32_t>(context.address + kContextRing);
    store<uint32_t>(ring + kRingState, load<uint32_t>(ring + kRingState) | bits);
}

int32_t read_angle(float a, float b) { return call_game<int32_t>(kReadAngleSigned, a, b); }

// heading (low half, signed) + turn, kept as a 16-bit value in its word.
void turn_heading(uint32_t ring, int32_t turn) {
    store<uint32_t>(ring + kHeading, static_cast<uint32_t>(load<int16_t>(ring + kHeading) + turn) & 0xFFFF);
}

// A negative speed is made positive by turning the heading (and its copy) half a turn; the top spin flips with it.
void normalise_speed(uint32_t ring) {
    if (!(0.0f > load_field(ring, kSpeed))) return;
    store_field(ring, kSpeed, -load_field(ring, kSpeed));
    turn_heading(ring, kHalfTurn);
    store<uint32_t>(ring + kHeadingCopy, (load<uint32_t>(ring + kHeadingCopy) + kHalfTurn) & 0xFFFF);
    store_field(ring, kTopSpin, -load_field(ring, kTopSpin));
}

// The side spin turns the heading a little (truncated) and decays by `keep`.
void spin_side(uint32_t ring, float keep) {
    const uint32_t heading = load<uint32_t>(ring + kHeading);
    const uint32_t turn = op_ftrc(-(load_field(ring, kSideSpin) * kSideSpinTurn));
    store<uint32_t>(ring + kHeading, (turn + heading) & 0xFFFF);
    store_field(ring, kSideSpin, load_field(ring, kSideSpin) * keep);
}

struct Planar {
    float along, across;   // sin and cos parts of the heading, times the speed
};

Planar planar_velocity(uint32_t ring) {
    const float speed = load_field(ring, kSpeed);
    const math::SineCosine heading = math::fsca_sin_cos(load<uint32_t>(ring + kHeading));
    return {heading.sin * speed, heading.cos * speed};
}

void fly(uint32_t ring) {
    if (load_field(ring, kTopSpin) != 0.0f) {
        // Top spin turns the velocity in its vertical plane: the angle of (vertical, speed) plus the angle of the lift
        // against the speed, with the length of (speed, lift).
        const float speed = guarded_root(load_field(ring, kVerticalVelocity) * load_field(ring, kVerticalVelocity) +
                                         load_field(ring, kSpeed) * load_field(ring, kSpeed));
        const int32_t pitch = read_angle(load_field(ring, kVerticalVelocity), load_field(ring, kSpeed));
        const float lift = -(speed * load_field(ring, kTopSpin) * kSpinTurn);
        const int32_t turn = read_angle(lift, speed);
        const float length = guarded_root(lift * lift + speed * speed);
        const math::SineCosine direction = math::fsca_sin_cos(static_cast<uint32_t>(pitch + turn));
        store_field(ring, kVerticalVelocity, direction.sin * length);
        store_field(ring, kSpeed, direction.cos * length);
    }
    if (load_field(ring, kSideSpin) != 0.0f) {
        // Side spin turns the heading by the angle of the sideways push against the speed.
        const float push = load_field(ring, kSpeed) * load_field(ring, kSideSpin) * kSpinTurn;
        turn_heading(ring, read_angle(push, load_field(ring, kSpeed)));
        store_field(ring, kSpeed, guarded_root(push * push + load_field(ring, kSpeed) * load_field(ring, kSpeed)));
    }
    normalise_speed(ring);
    const Planar move = planar_velocity(ring);
    store_field(ring, kNextX, kStep * move.along + load_field(ring, kX));
    store_field(ring, kNextZ, kStep * move.across + load_field(ring, kZ));
    store_field(ring, kNextY, load_field(ring, kY) + load_field(ring, kVerticalVelocity) / kStepsPerSecond);
}

void roll(uint32_t ring, ContextPointer context) {
    const float speed = load_field(ring, kSpeed);
    store_field(ring, kSpeed, load_field(ring, kSpeed) - speed * speed * kRollFriction / 2.0f / kStepsPerSecond);
    if (load_field(ring, kSpeed) > kRollBrake) store_field(ring, kSpeed, load_field(ring, kSpeed) - kRollBrake);
    if (kRollStop > load_field(ring, kSpeed)) {
        store_field(ring, kSpeed, 0.0f);
        store_field(ring, kTopSpin, 0.0f);
        set_state_bits(context, kStoppedRolling);
    }
    spin_side(ring, kRollSideSpinKeep);

    // The top spin's surface speed pulls the speed and is pulled towards it.
    float surface = load_field(ring, kTopSpin) * kRadius;
    const float pull = surface * kRollPull / kStepsPerSecond;
    float capped = kRollSpeedCap;
    if (kRollSpeedCap > load_field(ring, kSpeed)) capped = load_field(ring, kSpeed);
    if (0.0f > pull || pull > load_field(ring, kSpeed)) {
        const float catchUp = (capped - surface) * kRollSpinCatch;
        store_field(ring, kSpeed, load_field(ring, kSpeed) + pull);
        surface = surface + catchUp / kStepsPerSecond;
    } else {
        surface = capped;
    }
    // Clamped to +-7.5. (The original also holds a variant of this clamp with the bounds swapped, on a path whose
    // flag is always set here.)
    float spin = surface / kRadius;
    if (-kMaxRollSpin > spin) {
        spin = -kMaxRollSpin;
    } else if (spin > kMaxRollSpin) {
        spin = kMaxRollSpin;
    } else {
        spin = surface / kRadius;
    }
    store_field(ring, kTopSpin, spin);

    normalise_speed(ring);
    const Planar move = planar_velocity(ring);
    store_field(ring, kNextX, kStep * move.along + load_field(ring, kX));
    store_field(ring, kNextZ, kStep * move.across + load_field(ring, kZ));
    store_field(ring, kNextY, kRestHeight);
}

void bounce(uint32_t ring, ContextPointer context) {
    store<uint8_t>(ring + kRingBounced, 1);
    // The part of the step before the impact, by the game's formula: (height above the rest height) over the length
    // of (old height, new height).
    const float before = load_field(ring, kY);
    const float after = load_field(ring, kNextY);
    const float part = (before + -kRestHeight) / guarded_root(before * before + after * after);
    {
        const Planar move = planar_velocity(ring);
        store_field(ring, kNextX, kStep * (part * move.along) + load_field(ring, kX));
        store_field(ring, kNextZ, kStep * (part * move.across) + load_field(ring, kZ));
        store_field(ring, kNextY, kRestHeight);
    }

    // The flatter the impact (the angle of (|vertical|, speed) against a quarter turn), the more speed is kept and the
    // less of the vertical velocity comes back.
    const int32_t impact =
        context_angle(context, std::fabs(load_field(ring, kVerticalVelocity)), load_field(ring, kSpeed));
    const float steep = static_cast<float>(static_cast<int32_t>(static_cast<uint16_t>(impact))) / kAngleUnit;
    const float flat = 1.0f - steep;
    store_field(ring, kVerticalVelocity, load_field(ring, kVerticalVelocity) * (kBounceBase - flat * kBounceSteep));
    store_field(ring, kSpeed, load_field(ring, kSpeed) * (kBounceKeepFlat * flat + kBounceKeepBase));
    if (kBounceStop > load_field(ring, kVerticalVelocity)) {
        store_field(ring, kVerticalVelocity, 0.0f);
        set_state_bits(context, kLanded);
        store<int32_t>(ring + kRingLandedAfter, load<int32_t>(ring + kRingEnd) - load<int32_t>(ring + kRingSequence));
        store<uint32_t>(ring + kRingLanded, 1);
    }
    spin_side(ring, kBounceSideSpinKeep);

    float surface = load_field(ring, kTopSpin) * kRadius;
    float capped = kBounceSpeedCap;
    if (kBounceSpeedCap > load_field(ring, kSpeed)) capped = load_field(ring, kSpeed);
    const float pull = surface * kBouncePull;
    const float catchUp = (capped - surface) * kBounceSpinCatch;
    if (0.0f > pull || pull > load_field(ring, kSpeed)) {
        surface = surface + catchUp;
        store_field(ring, kSpeed, load_field(ring, kSpeed) + pull);
    } else {
        surface = surface + catchUp;
    }
    store_field(ring, kTopSpin, surface / kRadius);

    // The rest of the step, after the impact.
    const float rest = 1.0f - part;
    normalise_speed(ring);
    const Planar move = planar_velocity(ring);
    store_field(ring, kNextX, kStep * (rest * move.along) + load_field(ring, kNextX));
    store_field(ring, kNextZ, kStep * (rest * move.across) + load_field(ring, kNextZ));
    const float rise = load_field(ring, kVerticalVelocity) / kStepsPerSecond;
    store_field(ring, kNextY, rest * rise + load_field(ring, kNextY));
}

}  // namespace

void ring_update_object_velocity(uint32_t ring, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 80;   // r10..r13, fr12..fr15, pr and 44 bytes of locals
    const GuestFrame frame(kFrameBytes);

    // Drag (stronger low and slow) and gravity; no gravity on the ground.
    const float speed = guarded_root(load_field(ring, kVerticalVelocity) * load_field(ring, kVerticalVelocity) +
                                     load_field(ring, kSpeed) * load_field(ring, kSpeed));
    float drag;
    float gravity;
    if (kLowHeight > load_field(ring, kY) && kLowVerticalSpeed > std::fabs(load_field(ring, kVerticalVelocity))) {
        drag = speed * kLowDrag;
        gravity = kLowGravity;
    } else {
        drag = speed * kDrag;
        gravity = kGravity;
    }
    const float speedChange = -(drag * load_field(ring, kSpeed));
    float verticalChange = -(drag * load_field(ring, kVerticalVelocity)) + gravity;
    if (kGroundLevel > load_field(ring, kY)) verticalChange = 0.0f;
    store_field(ring, kSpeed, load_field(ring, kSpeed) + speedChange / kStepsPerSecond);
    const float vertical = load_field(ring, kVerticalVelocity) + verticalChange / kStepsPerSecond;
    store_field(ring, kVerticalVelocity, vertical);
    store_field(ring, kNextY, load_field(ring, kY) + vertical / kStepsPerSecond);

    if (load_field(ring, kNextY) > kGroundLevel) {
        fly(ring);
    } else {
        if ((load<uint32_t>(ring + kRingState) & kLanded) != 0) {
            roll(ring, context);
        } else {
            bounce(ring, context);
        }
        if (kMinSpin > std::fabs(load_field(ring, kSideSpin))) {
            store_field(ring, kSideSpin, 0.0f);
            set_state_bits(context, kNoSideSpin);
        }
        if (kMinSpin > std::fabs(load_field(ring, kTopSpin))) {
            store_field(ring, kTopSpin, 0.0f);
            set_state_bits(context, kNoTopSpin);
        }
    }
    store<int32_t>(ring + kRingEnd, load<int32_t>(ring + kRingEnd) + 1);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C072130, match_ring_update_object_velocity, game::match::ring_update_object_velocity)
