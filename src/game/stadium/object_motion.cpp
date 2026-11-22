// Idle motion of the stadium objects that the match frame updates every tick (the table at 0C2E42A8, 42 to 72
// objects depending on the stadium mode). Each object bobs along a rotating phase: its sine and cosine, scaled by an
// amplitude, are written to +16/+20, and a smoothed offset (+28, easing toward a target +32 over a number of slow
// frames +40) is added to +20. A small state machine (+1) picks amplitudes, targets and phase rates; it reacts to
// the match phase and to the world's countdown side (-2 = no countdown running), counts slow frames (the global
// byte at 0C2E45E2) and draws random delays. Each object is updated on every other tick (the parity of its id
// against the clock), and only every fourth tick outside match phase 9.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/fsca.h"

namespace vs2::game::stadium {
namespace {

// Stadium object record.
constexpr uint32_t kObjectId = 0;          // byte: id; its low bits pick the ticks it is updated on
constexpr uint32_t kObjectState = 1;       // byte: state of the motion
constexpr uint32_t kObjectCounter = 2;     // byte: slow frames counted in the state, or a random delay
constexpr uint32_t kObjectCounterB = 3;    // byte: cleared by state 3
constexpr uint32_t kObjectPhase = 4;       // word: phase; the angle is its bits from 7 (or 8 in phase 9) up
constexpr uint32_t kObjectPhaseRate = 8;   // u16: phase advance per unit of the global rate
constexpr uint32_t kObjectLean = 10;       // s16: steps by 2 toward kObjectLeanTarget on slow frames
constexpr uint32_t kObjectLeanTarget = 12; // s16
constexpr uint32_t kObjectSine = 16;       // float: sine of the phase times the amplitude
constexpr uint32_t kObjectCosine = 20;     // float: cosine of the phase times the amplitude, plus the offset
constexpr uint32_t kObjectOffset = 28;     // float: smoothed offset
constexpr uint32_t kObjectTarget = 32;     // float: target of the offset
constexpr uint32_t kObjectAmplitude = 36;  // float
constexpr uint32_t kObjectEaseFrames = 40; // float: slow frames left to reach the target

// Globals.
constexpr uint32_t kSlowFrame = 0x0C2E45E2;  // byte: non-zero on slow frames
constexpr uint32_t kRate = 0x0C29E120;       // word: playback rate of this tick (in 1/256 frames)

// Match context (r14) and its records.
constexpr uint32_t kContextWorld = 4;        // word: world record
constexpr uint32_t kContextClock = 52;       // word: clock record
constexpr uint32_t kClockPhase = 16;         // s16: match phase
constexpr uint32_t kClockTick = 44;          // word: tick count
constexpr uint32_t kWorldCountdownSide = 14752;  // word: side of the running countdown, -2 for none
constexpr int32_t kNoCountdown = -2;

constexpr uint32_t kRestartMotion = 0x0C091C94;  // stadium_object_restart(object, period)
constexpr uint32_t kStepMotion = 0x0C091CF8;     // stadium_object_step(object, amplitude)
constexpr uint32_t kRandomFloat = 0x0C10AA1C;    // rand_float_abs()

constexpr int16_t kPhaseHalfSpeed = 9;   // the phase advances at half speed, and the object updates every other tick
constexpr int16_t kPhaseRestartIdle = 11; // states 1 and 8 go back to state 0 while no countdown runs
constexpr int16_t kPhaseEndTurns = 2;     // state 24 goes back to state 0

}  // namespace

// stadium_object_restart: restarts an object's phase from its id (id * 0x543200) and picks a phase rate from `period`:
// period / 30 + rand * (period / 300) - period / 600, stored as 16 bits. The unsigned quotient is converted to a
// float the way the compiler does it (signed conversion, plus 2^32 when the top bit is set).
void stadium_object_restart(uint32_t object, uint32_t period) {
    constexpr uint32_t kIdPhaseStep = 0x00543200;
    constexpr uint32_t kBaseDivisor = 30, kSpreadDivisor = 300, kOffsetDivisor = 600;
    constexpr float kUnsignedBias = 0x1p32f;
    const SavedMacl savedMacl;
    GuestFrame frame(20);  // three saved registers, return address and MACL
    store<uint32_t>(object + kObjectPhase, multiply_32(kIdPhaseStep, load<uint8_t>(object + kObjectId)));
    const uint32_t base = game_udiv(period, kBaseDivisor);
    const float roll = call_game<float>(kRandomFloat);
    const uint32_t spread = game_udiv(period, kSpreadDivisor);
    float spreadValue = static_cast<float>(static_cast<int32_t>(spread));
    if (static_cast<int32_t>(spread) < 0) spreadValue = spreadValue + kUnsignedBias;
    const uint32_t rate = op_ftrc(roll * spreadValue) + base - game_udiv(period, kOffsetDivisor);
    store<uint16_t>(object + kObjectPhaseRate, static_cast<uint16_t>(rate));
}

// stadium_object_step: writes the phase's sine and cosine times `amplitude` (the angle runs at half speed in match phase
// 9) and advances the phase by the global rate times the object's phase rate.
void stadium_object_step(uint32_t object, float amplitude, ContextPointer context) {
    constexpr uint32_t kFastShift = 7, kSlowShift = 8;
    const SavedMacl savedMacl;
    const bool halfSpeed =
        load<int16_t>(load<uint32_t>(context.address + kContextClock) + kClockPhase) == kPhaseHalfSpeed;
    const uint32_t phase = load<uint32_t>(object + kObjectPhase);
    const math::SineCosine unit = math::fsca_sin_cos(phase >> (halfSpeed ? kSlowShift : kFastShift));
    store<float>(object + kObjectSine, unit.sin);
    store<float>(object + kObjectCosine, unit.cos);
    store<float>(object + kObjectSine, load<float>(object + kObjectSine) * amplitude);
    store<float>(object + kObjectCosine, load<float>(object + kObjectCosine) * amplitude);
    const uint32_t advance = multiply_32(load<uint32_t>(kRate), load<uint16_t>(object + kObjectPhaseRate));
    store<uint32_t>(object + kObjectPhase, load<uint32_t>(object + kObjectPhase) + advance);
}

// stadium_object_update: one tick of a stadium object (see the top of the file). States 0..5 are the entry points: each
// restarts the phase and sets up amplitude, target and lean, then moves to its waiting state. Odd states other
// than 1, 3 and 5, and states from 25 up, only run the common step.
void stadium_object_update(uint32_t object, ContextPointer context) {
    constexpr float kAmplitudeIdle = 0x1.999998p-6f;     // game value 0.0249999985
    constexpr float kAmplitudeSmall = 0x1.999998p-5f;    // game value 0.049999997
    constexpr float kAmplitudeLarge = 0x1.EB851Ep-5f;    // game value 0.0599999987
    constexpr float kTargetUp = 0x1.999998p-3f;          // game value 0.199999988
    constexpr float kTargetDown = -0x1.999998p-2f;       // game value -0.399999976
    constexpr float kEaseShort = 8.0f, kEaseMedium = 12.0f, kEaseLong = 16.0f;
    constexpr float kRandomChance = 0x1.EB851Ep-6f;      // game value 0.0299999993
    constexpr float kDelayShort = 15.0f, kDelayMedium = 8.0f, kDelayLong = 30.0f;
    constexpr uint32_t kPeriodNormal = 0x10000, kPeriodSlow = 0x28000, kPeriodMedium = 0x20000;
    constexpr uint8_t kCountShort = 15, kCountMedium = 12, kCountLong = 45, kCountWave = 90;
    constexpr uint16_t kLeanNone = 0, kLeanUp = 50, kLeanSmall = 30;
    constexpr uint16_t kLeanDown = 0xFFCE, kLeanDownSmall = 0xFFF1, kLeanDownMedium = 0xFFE2;  // -50, -15, -30
    constexpr int32_t kTickDivisor = 8, kGroupSize = 15, kParityDivisor = 3;
    constexpr uint32_t kStateCount = 25;

    const uint32_t ctx = context.address;
    const uint32_t clock = load<uint32_t>(ctx + kContextClock);
    const uint32_t id = load<uint8_t>(object + kObjectId);
    const uint32_t tick = load<uint32_t>(clock + kClockTick);
    if ((id & 1) != (tick & 1)) return;
    if (load<uint32_t>(kRate) == 0) return;
    if ((id & 3) != (tick & 3) && load<int16_t>(clock + kClockPhase) != kPhaseHalfSpeed) return;

    GuestFrame frame(44);  // six saved registers, four saved floats and the return address
    const bool slowFrame = load<int8_t>(kSlowFrame) != 0;  // read once on entry; some states read it again
    const auto phase = [&] { return load<int16_t>(load<uint32_t>(ctx + kContextClock) + kClockPhase); };
    const auto no_countdown = [&] {
        return load<int32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldCountdownSide) == kNoCountdown;
    };
    const auto set_state = [&](uint8_t state) { store<uint8_t>(object + kObjectState, state); };
    const auto set_counter = [&](uint8_t count) { store<uint8_t>(object + kObjectCounter, count); };
    const auto count_up = [&] {
        store<uint8_t>(object + kObjectCounter, static_cast<uint8_t>(load<uint8_t>(object + kObjectCounter) + 1));
        return load<uint8_t>(object + kObjectCounter);
    };
    const auto set_float = [&](uint32_t field, float value) { store<float>(object + field, value); };
    const auto set_lean_target = [&](uint16_t lean) { store<uint16_t>(object + kObjectLeanTarget, lean); };
    const auto restart = [&](uint32_t period) { call_game<void>(kRestartMotion, object, period); };
    const auto random_count = [&](float range) {
        return static_cast<uint8_t>(op_ftrc(call_game<float>(kRandomFloat) * range));
    };

    const uint32_t state = load<uint8_t>(object + kObjectState);
    if (state < kStateCount) {
        switch (state) {
            case 0:
                restart(kPeriodNormal);
                set_float(kObjectEaseFrames, kEaseLong);
                set_float(kObjectAmplitude, kAmplitudeSmall);
                set_lean_target(kLeanNone);
                set_float(kObjectTarget, kTargetDown);
                set_state(6);
                break;
            case 6:
                if (!no_countdown()) set_state(1);
                break;
            case 1:
                restart(kPeriodNormal);
                set_lean_target(kLeanNone);
                set_state(10);
                set_float(kObjectTarget, kTargetDown);
                set_counter(random_count(kDelayShort));
                set_float(kObjectEaseFrames, kEaseLong);
                if (phase() == kPhaseRestartIdle && no_countdown()) set_state(0);
                break;
            case 8:
                if (slowFrame) {
                    if (no_countdown()) count_up();
                    if (load<uint8_t>(object + kObjectCounter) == kCountShort) {
                        set_state(10);
                        set_counter(0);
                        set_float(kObjectEaseFrames, kEaseLong);
                    }
                }
                if (phase() == kPhaseRestartIdle && no_countdown()) set_state(0);
                break;
            case 10:
                if (slowFrame && count_up() == kCountShort) {
                    set_state(8);
                    set_counter(0);
                    set_float(kObjectTarget, kTargetUp);
                    set_float(kObjectEaseFrames, kEaseLong);
                }
                if (no_countdown()) set_state(0);
                break;
            case 2: {
                restart(kPeriodNormal);
                set_lean_target(kLeanNone);
                set_float(kObjectAmplitude, kAmplitudeLarge);
                set_float(kObjectEaseFrames, kEaseLong);
                set_counter(random_count(kDelayMedium));
                const int32_t group = game_div(static_cast<int32_t>(load<uint8_t>(object + kObjectId)), kParityDivisor);
                if ((group & 1) != 0) {
                    set_state(12);
                    set_float(kObjectTarget, kTargetUp);
                } else {
                    set_state(14);
                    set_float(kObjectTarget, kTargetDown);
                }
                break;
            }
            case 12:
                if (slowFrame && count_up() >= kCountLong) {
                    set_state(14);
                    set_counter(0);
                    set_float(kObjectTarget, kTargetDown);
                    set_float(kObjectEaseFrames, kEaseShort);
                }
                break;
            case 14:
                if (slowFrame && count_up() >= kCountLong) {
                    set_state(12);
                    set_counter(0);
                    set_float(kObjectTarget, kTargetUp);
                    set_float(kObjectEaseFrames, kEaseShort);
                }
                break;
            case 3: {
                restart(kPeriodSlow);
                set_counter(random_count(kDelayLong));
                store<uint8_t>(object + kObjectCounterB, 0);
                set_float(kObjectTarget, 0.0f);
                set_lean_target(kLeanDown);
                set_float(kObjectEaseFrames, kEaseShort);
                set_state(16);
                break;
            }
            case 16:
            case 18: {
                // These states keep the idle amplitude; the slow-frame flag is read again here.
                set_float(kObjectAmplitude, kAmplitudeIdle);
                if (load<int8_t>(kSlowFrame) == 0) break;
                const uint8_t counted = load<uint8_t>(object + kObjectCounter);
                count_up();
                if (counted == kCountWave) {
                    set_counter(0);
                    set_state(state == 16 ? 18 : 16);
                    set_lean_target(state == 16 ? kLeanUp : kLeanDown);
                }
                break;
            }
            case 4:
                restart(kPeriodMedium);
                set_float(kObjectTarget, 0.0f);
                set_float(kObjectAmplitude, kAmplitudeSmall);
                set_state(20);
                set_lean_target(kLeanDownSmall);
                set_float(kObjectEaseFrames, kEaseShort);
                break;
            case 19:
                if (slowFrame && kRandomChance > call_game<float>(kRandomFloat)) {
                    set_state(20);
                    set_lean_target(kLeanDownMedium);
                }
                break;
            case 20:
                if (slowFrame && kRandomChance > call_game<float>(kRandomFloat)) {
                    set_lean_target(kLeanSmall);
                    set_state(19);
                }
                break;
            case 5:
                restart(kPeriodNormal);
                set_lean_target(kLeanNone);
                set_float(kObjectAmplitude, kAmplitudeSmall);
                set_float(kObjectTarget, kTargetDown);
                set_state(24);
                set_float(kObjectEaseFrames, kEaseMedium);
                set_counter(0);
                break;
            case 22:
                if (slowFrame && count_up() == kCountMedium) {
                    set_state(24);
                    set_float(kObjectTarget, kTargetDown);
                    set_float(kObjectEaseFrames, kEaseLong);
                    set_counter(0);
                }
                break;
            case 24: {
                // Objects take turns by groups: the tick / 8 modulo 15 must match the id modulo 15.
                if (phase() == kPhaseEndTurns) set_state(0);
                const int32_t slot =
                    game_div(static_cast<int32_t>(load<uint32_t>(load<uint32_t>(ctx + kContextClock) + kClockTick)),
                             kTickDivisor);
                const int32_t turn = game_mod(slot, kGroupSize);
                if (game_umod(load<uint8_t>(object + kObjectId), kGroupSize) == static_cast<uint32_t>(turn)) {
                    set_float(kObjectTarget, kTargetUp);
                    set_state(22);
                    set_counter(0);
                    set_float(kObjectEaseFrames, kEaseLong);
                }
                break;
            }
            default: break;
        }
    }

    call_game<void>(kStepMotion, object, load<float>(object + kObjectAmplitude));
    if (load<int8_t>(kSlowFrame) != 0) {
        if (load<float>(object + kObjectEaseFrames) > 0.0f) {
            const float frames = load<float>(object + kObjectEaseFrames);
            const float eased =
                (frames * load<float>(object + kObjectOffset) + load<float>(object + kObjectTarget)) / (frames + 1.0f);
            store<float>(object + kObjectOffset, eased);
            store<float>(object + kObjectEaseFrames, load<float>(object + kObjectEaseFrames) - 1.0f);
        } else {
            store<float>(object + kObjectOffset, load<float>(object + kObjectTarget));
        }
        const int32_t lean = load<int16_t>(object + kObjectLean);
        const int32_t leanTarget = load<int16_t>(object + kObjectLeanTarget);
        if (!(lean >= leanTarget - 1)) {
            store<uint16_t>(object + kObjectLean, static_cast<uint16_t>(load<int16_t>(object + kObjectLean) + 2));
        } else if (lean > leanTarget + 1) {
            store<uint16_t>(object + kObjectLean, static_cast<uint16_t>(load<int16_t>(object + kObjectLean) - 2));
        }
    }
    store<float>(object + kObjectCosine, load<float>(object + kObjectCosine) + load<float>(object + kObjectOffset));
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C091C94, stadium_object_restart, game::stadium::stadium_object_restart)
VS2_GAME_FUNCTION(0x0C091CF8, stadium_object_step, game::stadium::stadium_object_step)
VS2_GAME_FUNCTION(0x0C091D94, stadium_object_update, game::stadium::stadium_object_update)
