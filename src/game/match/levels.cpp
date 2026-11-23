// Slowly varying match levels driven from the match controller (the context
// pointer). What the levels stand for is not established; they are named
// after where they live.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match_record.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kAmount = 0x0C2E2090;        // float: the crowd amount, 0..30000
constexpr uint32_t kAmountDelta = 0x0C2E2094;   // float: added to the amount each frame
constexpr float kMaxAmount = 30000.0f;

// While the crowd amount is below its maximum, adds the per-frame delta to it,
// clamped to 0..30000 (the sum is taken again for each test).
void ramp_crowd_amount() {
    if (kMaxAmount > load<float>(kAmount)) {
        float amount;
        if (0.0f > load<float>(kAmount) + load<float>(kAmountDelta)) {
            amount = 0.0f;
        } else if (load<float>(kAmount) + load<float>(kAmountDelta) > kMaxAmount) {
            amount = kMaxAmount;
        } else {
            amount = load<float>(kAmount) + load<float>(kAmountDelta);
        }
        store<float>(kAmount, amount);
    }
}

}  // namespace

// match_step_level_toward_distance: every tenth frame (by the match state's frame count, +0x2C),
// moves the level at +0x18 of `record` one step towards the pair distance of
// the record at 0C2E208C minus 10, truncated and kept within 0..70, and hands
// a changed level to snd_send_level. Then, while the float at 0C2E2090 is below
// 30000, adds the float at 0C2E2094 to it, clamped to 0..30000.
void step_levels(ContextPointer context, uint32_t record) {
    constexpr uint32_t kStateFrames = 0x2C;
    constexpr int32_t kEveryNthFrame = 10;
    constexpr uint32_t kLevel = 0x18;
    constexpr uint32_t kPairOwner = 0x0C2E208C;          // word: the record the distance is measured for
    constexpr uint32_t kPairDistance = 0x0C095248;      // ai_player_pair_distance(context, owner): float
    constexpr uint32_t kSetLevel = 0x0C095178;          // snd_send_level(owner, level)
    constexpr float kDistanceOffset = -10.0f;
    constexpr int32_t kMaxLevel = 70;

    {
        GuestFrame frame(12);   // one saved register, pr and a local
        const int32_t frames = load<int32_t>(MatchContext(context).match_state() + kStateFrames);
        if (game_mod(frames, kEveryNthFrame) == 0) {
            int32_t level = load<int32_t>(record + kLevel);
            const auto distance_level = [&] {
                const float distance = call_game<float>(kPairDistance, context, load<uint32_t>(kPairOwner));
                return static_cast<int32_t>(op_ftrc(distance + kDistanceOffset));
            };
            int32_t target = 0;
            if (distance_level() >= 0) {
                // The distance is measured again for the upper clamp and once more for the value.
                target = kMaxLevel >= distance_level() ? distance_level() : kMaxLevel;
            }
            if (level < target) {
                ++level;
            } else if (level > target) {
                --level;
            }
            if (load<int32_t>(record + kLevel) != level) {
                call_game(kSetLevel, load<uint32_t>(kPairOwner), static_cast<uint32_t>(level));
            }
        }
    }

    ramp_crowd_amount();
}

// match_update_balance: per-frame update of the s16 balance at 0C2E2098 and of the
// counters of `record`, for the side named by the word at +0x58 of the
// context's +0x08 record. In sub-states 2 and 19 both counters (+0x0C,
// +0x10) count up; outside sub-state 19 the side's own counter (+0x0C + 4 *
// side) counts up too, both are cleared when the ball is in an end zone
// (ball_end_zone_code not -2), and the balance moves towards the side:
//   * mode 10 (word +4 of the +0x08 record): 2 per frame;
//   * the side's team flags (+0x2E4) 0x0C: 4; 0x10: 3;
//   * otherwise 1 while within +-1000, then, by the sign of the ball's x
//     (current ring entry), 3 or 2 back towards the middle beyond 2000 / 500.
// Side 0 moves the balance down, any other side up (side 1 only for the
// single step).
void update_balance(ContextPointer context, uint32_t record) {
    constexpr uint32_t kSideRecord = 0x08, kSide = 0x58, kMode = 0x04;
    constexpr uint32_t kRing = 0x04, kRingCurrent = 0x3898, kEntryX = 0x08;
    constexpr uint32_t kCounterA = 0x0C, kCounterB = 0x10;
    constexpr uint32_t kTeamFlags = 0x2E4;
    constexpr uint32_t kFlagsStrong = 0x0C, kFlagsMedium = 0x10;
    constexpr uint32_t kBallEndZone = 0x0C094F0A;   // ball_end_zone_code(context): 1, 0 or -2
    constexpr uint32_t kBalance = 0x0C2E2098;       // s16
    constexpr uint32_t kStateSubstate = 0x10;
    constexpr int32_t kModeSteady = 10;
    constexpr int32_t kNotInZone = -2;

    const uint32_t side = load<uint32_t>(load<uint32_t>(context.address + kSideRecord) + kSide);
    const uint32_t team = MatchContext(context).team(side);
    int32_t zone;
    {
        GuestFrame frame(20);   // three saved registers, pr and a local
        zone = call_game<int32_t>(kBallEndZone, context);
    }
    const auto substate = [&] { return load<int16_t>(MatchContext(context).match_state() + kStateSubstate); };
    const auto add_to_counter = [](uint32_t address) { store<uint32_t>(address, load<uint32_t>(address) + 1); };
    const auto move_balance = [](int32_t step) {
        store<int16_t>(kBalance, static_cast<int16_t>(load<int16_t>(kBalance) + step));
    };

    const int16_t sub = substate();
    if (sub == 2 || sub == 19) {
        add_to_counter(record + kCounterA);
        add_to_counter(record + kCounterB);
    }
    if (substate() == 19) return;

    add_to_counter(record + kCounterA + 4 * side);
    if (zone != kNotInZone) {
        store<uint32_t>(record + kCounterA, 0);
        store<uint32_t>(record + kCounterB, 0);
    }

    // Steps towards side 0 are negative.
    const auto towards_side = [&](int32_t step) { move_balance(side == 0 ? -step : step); };
    if (load<int32_t>(load<uint32_t>(context.address + kSideRecord) + kMode) == kModeSteady) {
        towards_side(2);
        return;
    }
    if ((load<uint32_t>(team + kTeamFlags) & kFlagsStrong) != 0) {
        towards_side(4);
        return;
    }
    if ((load<uint32_t>(team + kTeamFlags) & kFlagsMedium) != 0) {
        towards_side(3);
        return;
    }
    if (side == 0 && load<int16_t>(kBalance) > -1000) {
        move_balance(-1);
        return;
    }
    if (side == 1 && load<int16_t>(kBalance) < 1000) {
        move_balance(1);
        return;
    }

    // Beyond the dead band the balance drifts back, by the ball's half.
    const uint32_t current = load<uint32_t>(load<uint32_t>(context.address + kRing) + kRingCurrent);
    const float ballX = load<float>(current + kEntryX);
    const int32_t balance = load<int16_t>(kBalance);
    if (0.0f > ballX) {
        if (balance < -2000) {
            move_balance(3);
        } else if (balance < -500) {
            move_balance(2);
        }
    } else {
        if (balance > 2000) {
            move_balance(-3);
        } else if (balance > 500) {
            move_balance(-2);
        }
    }
}

// match_goal_crowd_reaction: the crowd's reaction when `side` scores. Only in match mode 3
// (state +4) and while no delayed effect is pending (0C2E20A4 zero), it picks a
// cheer level 0..3, plays its effect and arms the delayed effect with it:
//  * in sub-state 19, from the scorer's share of the two teams' +912 counts
//    (above 50% level 1, above 55% level 2) plus the difference of the two
//    sides' slot counters, kept at most 3 (as unsigned, so a negative sum is 3
//    too); the delay is 260 frames;
//  * otherwise from two values of the scoring team: `swing`, the match clock
//    (0C2E45E4) less 16384 halved plus the balance (0C2E2098), times the team's
//    factor at +72; and `amount`, the crowd amount (0C2E2090) plus the swing.
//    Nothing happens unless the amount exceeds 2000 or the swing 5000; the
//    delay is 360 frames, and level * factor * 1000 is added to the balance.
// MACL is saved on entry and restored on exit.
void goal_crowd_reaction(ContextPointer context, uint32_t side) {
    constexpr uint32_t kCrowdAmount = 0x0C2E2090;   // float
    constexpr uint32_t kBalance = 0x0C2E2098;       // s16
    constexpr uint32_t kMatchClock = 0x0C2E45E4;    // u16
    constexpr uint32_t kCheerLevel = 0x0C2E20A0;    // word: also the delayed effect's index
    constexpr uint32_t kEffectDelay = 0x0C2E20A4;   // u16: frames until the delayed effect
    constexpr uint32_t kCheerEffects = 0x0C134558;  // four effect ids by level
    constexpr uint32_t kPlayEffect = 0x0C11603E;    // snd_play_se_command_2(effect)
    constexpr uint32_t kTeamFactor = 72;            // float
    constexpr uint32_t kTeamCount = 912;            // s32
    constexpr uint32_t kStateMode = 0x04, kStateSubstate = 0x10;
    constexpr int16_t kModeReacting = 3, kSubstateCounted = 19;
    constexpr int32_t kClockMiddle = 16384;
    constexpr int32_t kMaxLevel = 3;
    constexpr int16_t kCountedDelay = 260, kPlainDelay = 360;
    constexpr float kPercent = 100.0f;
    constexpr int16_t kBalanceStep = 1000;

    const SavedMacl savedMacl;
    // Saved r8, r10..r13, pr, macl and two locals.
    GuestFrame frame(36);
    const uint32_t sideOffset = 4 * (side & 0xFF);
    store<uint32_t>(frame[0], sideOffset);
    const auto team = [&](uint32_t offset) { return load<uint32_t>(context.address + 0x4C + offset); };
    const auto factor = [&] { return op_ftrc(load<float>(team(sideOffset) + kTeamFactor)); };

    const uint32_t amount = op_ftrc(load<float>(kCrowdAmount));
    const int32_t halfClock = (static_cast<int32_t>(load<uint16_t>(kMatchClock)) - kClockMiddle) / 2;
    const uint32_t swing = multiply_32(static_cast<uint32_t>(halfClock + load<int16_t>(kBalance)), factor());
    const MatchContext match(context);
    if (load<int16_t>(match.match_state() + kStateMode) != kModeReacting) return;
    if (load<uint16_t>(kEffectDelay) != 0) return;
    const int32_t total = static_cast<int32_t>(amount + swing);

    if (load<int16_t>(match.match_state() + kStateSubstate) == kSubstateCounted) {
        const MatchRecord record(context);
        const int8_t current = record.current_slot();
        const int8_t other = static_cast<int8_t>(1 - current);
        const int32_t counterLead = static_cast<int32_t>(record.slot(static_cast<uint32_t>(current)).counter()) -
                                    static_cast<int32_t>(record.slot(static_cast<uint32_t>(other)).counter());
        store<int32_t>(frame[0], counterLead);
        store<uint32_t>(frame[4], context.address + 0x4C);
        const float own = static_cast<float>(load<int32_t>(team(4 * static_cast<uint32_t>(current)) + kTeamCount));
        const float theirs = static_cast<float>(load<int32_t>(team(4 * static_cast<uint32_t>(other)) + kTeamCount));
        const int32_t share = static_cast<int32_t>(op_ftrc((own * kPercent) / ((own + theirs) + 1.0f)));
        store<int32_t>(kCheerLevel, share > 55 ? 2 : share > 50 ? 1 : 0);
        const uint32_t level = static_cast<uint32_t>(counterLead + load<int32_t>(kCheerLevel));
        store<uint32_t>(kCheerLevel, level > kMaxLevel ? kMaxLevel : level);
        call_game(kPlayEffect, load<uint32_t>(kCheerEffects + 4 * load<uint32_t>(kCheerLevel)));
        store<int16_t>(kEffectDelay, kCountedDelay);
        return;
    }

    const int32_t swingValue = static_cast<int32_t>(swing);
    if (!(total > 2000) && !(swingValue > 5000)) return;
    int32_t level;
    if (swingValue > 5000 || (total > 7200 && swingValue > 3000)) {
        level = 3;
    } else if (swingValue > 4000 || (total > 5400 && swingValue > 2000)) {
        level = 2;
    } else if (swingValue > 3000 || (total > 3600 && swingValue > 1000)) {
        level = 1;
    } else {
        level = 0;
    }
    store<int32_t>(kCheerLevel, level);
    call_game(kPlayEffect, load<uint32_t>(kCheerEffects + 4 * load<uint32_t>(kCheerLevel)));
    store<int16_t>(kEffectDelay, kPlainDelay);
    // 16-bit products, as the original's muls.w.
    const int32_t weighted = multiply_s16(load<uint32_t>(kCheerLevel), factor());
    const int32_t step = multiply_s16(static_cast<uint32_t>(kBalanceStep), static_cast<uint32_t>(weighted));
    store<int16_t>(kBalance, static_cast<int16_t>(load<int16_t>(kBalance) + step));
}

// match_state_step: the crowd sequence of the match, run each frame on the
// sequence record (`record`, normally the one 0C2E208C points to) while the
// match is in mode 3 (state +4) and its sub-state is at most 10 or is 19.
// The record's word +0 is the step, +4 a step timer, +8 the delay before the
// next crowd call, +12 a queued effect (index into 0C133BFC) and +16 the delay
// before it plays. From step 4 on, every frame also runs the record's
// countdown sound (match_countdown_sound).
//
//   1      class sounds of the stadium kind, counter +0x20 cleared, 4 frames to step 2
//   2      waits, then step 3
//   3      kick-off: delays cleared, counter raised to 480, the balance (0C2E2098) set from the
//          match clock, the crowd amount set (2160 when the two sides' states pair up, else 0)
//          with a per-frame delta of 7200 over seven eighths of the match length, level 70; step 4
//   4      play: mode transition (outside sub-state 1), delayed effects, the queued effect, the
//          pending crowd call (0C2E209C) and the timed calls, the crowd amount ramp and the
//          level step, ending in 0C094966 on the record 0C2E2060 points to
//   5      a call and the event message of the 0C2E2060 record, step 6; 6: level step only
//   8 / 9  step 9; at step 9 the side sounds run until the +16 record's first word is 1, then a
//          call and 36 frames of step 10 (mode transition, side sounds, effect 310 on a change of
//          owner), then step 12 for 12 frames (mode transition, side sounds), back to step 4
//   11     a call, 60 frames of step 13 (side sounds, then level steps once the timer is out)
//   15/16  step 16: side sounds until the +16 record's first word is 1, then a call and step 17,
//          which keeps running the side sounds
//   18/19  a call (19: effect 313 when the owner is unchanged, else 310) and
//          step 20, which keeps running the side sounds
// Steps 0, 7, 14 and the unused values do nothing. "Side sounds" is match_step_level_by_state on the
// record 0C2E208C points to.
void state_step(ContextPointer context, uint32_t record) {
    constexpr uint32_t kFrameBytes = 36;                  // six saved registers, pr and two words of locals
    constexpr uint32_t kSequenceRecord = 0x0C2E208C;      // word: the current sequence record
    constexpr uint32_t kEventRecord = 0x0C2E2060;         // word: record of the event messages

    constexpr uint32_t kCountdownSound = 0x0C0944B4;      // match_countdown_sound(record)
    constexpr uint32_t kClassSounds = 0x0C093D5E;         // snd_start_class_sounds(index)
    constexpr uint32_t kRaiseCounter = 0x0C094474;        // match_raise_counter(record, value)
    constexpr uint32_t kPhaseStatCode = 0x0C113164;       // match_phase_stat_code(): byte
    constexpr uint32_t kSidesStatePair = 0x0C094848;      // match_sides_state_pair(): 1 when paired
    constexpr uint32_t kSendLevel = 0x0C095178;           // snd_send_level(record, level)
    constexpr uint32_t kModeTransition = 0x0C094EC4;      // match_mode_transition(record)
    constexpr uint32_t kDelayedEffects = 0x0C094EE2;      // snd_delayed_effect_tick()
    constexpr uint32_t kPlayEffect = 0x0C11603E;          // snd_play_se_command_2(effect)
    constexpr uint32_t kOwnerByte = 0x0C094F76;           // ai_match_owner_byte(): byte or -2
    constexpr uint32_t kStepLevels = 0x0C094F98;          // match_step_level_toward_distance(record)
    constexpr uint32_t kEventMessage = 0x0C0948D8;        // match_send_event_message(record)
    constexpr uint32_t kSideSounds = 0x0C095074;          // match_step_level_by_state(record)
    constexpr uint32_t kPlayStepEnd = 0x0C094966;         // 0C094966(record)

    // Sequence record fields.
    constexpr uint32_t kStep = 0x00, kTimer = 0x04, kCallDelay = 0x08, kQueuedEffect = 0x0C, kEffectDelay = 0x10;
    constexpr uint32_t kCounter = 0x20;

    // Match controller fields.
    constexpr uint32_t kOwnerRecord = 0x04;               // words +14516 (owner) and +14520 (owner known)
    constexpr uint32_t kBallRecord = 0x08;                // words +92 and +104: sides
    constexpr uint32_t kSignalRecord = 0x10;              // words +0 and +8 tested for 1
    constexpr uint32_t kOwnerByteRecord = 0x18;           // byte +8 compared with the owner at +14516
    constexpr uint32_t kStadiumRecord = 0x20;             // s8 +0: the stadium kind
    constexpr uint32_t kStatePhase = 0x04, kStateSubstate = 0x10;   // s16 fields of the match state
    constexpr uint32_t kOwner = 14516, kOwnerKnown = 14520;
    constexpr uint32_t kBallLastSide = 92, kBallSide = 104;
    constexpr uint32_t kSignalWord = 0x00, kSignalWord8 = 0x08;
    constexpr uint32_t kOwnerByte8 = 8;
    constexpr uint32_t kTeamMark = 872;                   // word: -2 when unset
    constexpr uint32_t kTeamCode = 728;                   // s8

    constexpr uint32_t kBalance = 0x0C2E2098;             // s16
    constexpr uint32_t kMatchClock = 0x0C2E45E4;          // s16
    constexpr int32_t kClockToBalance = -16384;
    constexpr uint32_t kPendingCall = 0x0C2E209C;         // word: -2 none, 1 long delay, else short
    constexpr uint32_t kMatchLengths = 0x0C17B620;        // word per statistics code: match length in frames
    constexpr uint32_t kQueuedEffects = 0x0C133BFC;       // word per queued effect index
    constexpr float kLengthShare = 0.875f, kAmountPerMatch = 7200.0f;
    constexpr float kPairedAmount = 0x1.0dfffep+11f;      // 2159.99976
    constexpr int32_t kNone = -2;

    constexpr uint32_t kCallEffect = 315, kSignalEffect = 314, kOwnerChangedEffect = 310, kOwnerKeptEffect = 313;
    constexpr int32_t kLongCallDelay = 360, kShortCallDelay = 240, kOwnerCallDelay = 300, kSideCallDelay = 240;
    constexpr uint32_t kRaisedCounter = 480, kKickOffLevel = 70;
    constexpr uint32_t kStepCount = 21;

    const auto match_state = [&] { return MatchContext(context).match_state(); };
    const auto sequence_record = [] { return load<uint32_t>(kSequenceRecord); };
    const auto play = [](uint32_t effect) { call_game(kPlayEffect, effect); };
    const auto set_step = [&](uint32_t step) { store<uint32_t>(record + kStep, step); };
    const auto signal_word = [&](uint32_t offset) {
        return load<int32_t>(load<uint32_t>(context.address + kSignalRecord) + offset);
    };
    // The byte +8 of the controller's +0x18 record matches the owner kept at +14516.
    const auto owner_kept = [&] {
        const uint8_t owner = load<uint8_t>(load<uint32_t>(context.address + kOwnerByteRecord) + kOwnerByte8);
        return owner == load<uint32_t>(load<uint32_t>(context.address + kOwnerRecord) + kOwner);
    };

    if (load<int16_t>(match_state() + kStatePhase) != 3) return;
    const int16_t substate = load<int16_t>(match_state() + kStateSubstate);
    if (substate > 10 && substate != 19) return;

    // Several steps end by jumping to another routine once the frame is gone.
    uint32_t finalRoutine = 0, finalArgument = 0;
    {
        GuestFrame frame(kFrameBytes);
        if (load<int32_t>(record + kStep) >= 4) call_game(kCountdownSound, sequence_record());
        const uint32_t step = load<uint32_t>(record + kStep);
        const uint32_t current = sequence_record();
        if (step >= kStepCount) return;

        switch (step) {
            case 1:
                call_game(kClassSounds, static_cast<uint32_t>(static_cast<int32_t>(
                                            load<int8_t>(load<uint32_t>(context.address + kStadiumRecord)))));
                store<uint32_t>(record + kCounter, 0);
                store<uint32_t>(record + kTimer, 4);
                set_step(2);
                break;
            case 2: {
                const uint32_t timer = load<uint32_t>(record + kTimer) - 1;
                store<uint32_t>(record + kTimer, timer);
                if (timer == 0) set_step(3);
                break;
            }
            case 3: {
                store<uint32_t>(record + kCallDelay, 0);
                store<uint32_t>(record + kEffectDelay, 0);
                call_game(kRaiseCounter, sequence_record(), kRaisedCounter);
                store<int16_t>(kBalance, static_cast<int16_t>(load<int16_t>(kMatchClock) + kClockToBalance));
                store<int32_t>(kPendingCall, kNone);
                const uint32_t code = call_game<uint32_t>(kPhaseStatCode) & 0xFF;
                const int32_t length = load<int32_t>(kMatchLengths + 4 * code);
                store<float>(kAmountDelta, kAmountPerMatch / (static_cast<float>(length) * kLengthShare));
                const float amount = call_game<int32_t>(kSidesStatePair) == 1 ? kPairedAmount : 0.0f;
                store<float>(kAmount, amount);
                call_game(kSendLevel, sequence_record(), kKickOffLevel);
                set_step(4);
                break;
            }
            case 4: {
                if (load<int16_t>(match_state() + kStateSubstate) != 1) call_game(kModeTransition, sequence_record());
                call_game(kDelayedEffects);
                if (load<int32_t>(record + kEffectDelay) > 0) {
                    store<int32_t>(record + kEffectDelay, load<int32_t>(record + kEffectDelay) - 1);
                } else if (load<uint32_t>(record + kQueuedEffect) != 0) {
                    call_game(kPlayEffect, load<uint32_t>(kQueuedEffects + 4 * load<uint32_t>(record + kQueuedEffect)));
                    store<uint32_t>(record + kQueuedEffect, 0);
                }

                const int32_t pending = load<int32_t>(kPendingCall);
                if (pending != kNone) {
                    play(kCallEffect);
                    store<int32_t>(record + kCallDelay, pending == 1 ? kLongCallDelay : kShortCallDelay);
                    store<int32_t>(kPendingCall, kNone);
                }
                if (load<int32_t>(record + kCallDelay) > 0) {
                    store<int32_t>(record + kCallDelay, load<int32_t>(record + kCallDelay) - 1);
                } else {
                    // A call when the ball side's team has its mark set and the owner byte is unset ...
                    const uint32_t side = load<uint32_t>(load<uint32_t>(context.address + kBallRecord) + kBallSide);
                    const uint32_t team = MatchContext(context).team(side);
                    if (load<int32_t>(team + kTeamMark) == kNone || call_game<int32_t>(kOwnerByte) != kNone) {
                        play(kCallEffect);
                        store<int32_t>(record + kCallDelay, kOwnerCallDelay);
                    } else if (load<uint32_t>(load<uint32_t>(context.address + kBallRecord) + kBallLastSide) == side &&
                               load<int8_t>(team + kTeamCode) == 3) {
                        // ... otherwise one when the ball's last side is that side and its team code is 3.
                        play(kSignalEffect);
                        store<int32_t>(record + kCallDelay, kSideCallDelay);
                    }
                }
                if (signal_word(kSignalWord8) == 1) play(kSignalEffect);
                ramp_crowd_amount();
                call_game(kStepLevels, sequence_record());
                finalRoutine = kPlayStepEnd;
                finalArgument = load<uint32_t>(kEventRecord);
                break;
            }
            case 5:
                play(kCallEffect);
                call_game(kEventMessage, load<uint32_t>(kEventRecord));
                set_step(6);
                break;
            case 6:
                finalRoutine = kStepLevels;
                finalArgument = current;
                break;
            case 8: set_step(9); break;
            case 9:
                call_game(kSideSounds, current);
                if (signal_word(kSignalWord) == 1) {
                    play(kSignalEffect);
                    store<uint32_t>(record + kTimer, 36);
                    set_step(10);
                }
                break;
            case 10: {
                const uint32_t timer = load<uint32_t>(record + kTimer) - 1;
                store<uint32_t>(record + kTimer, timer);
                if (timer == 0) {
                    store<uint32_t>(record + kTimer, 12);
                    set_step(12);
                    break;
                }
                call_game(kModeTransition, sequence_record());
                call_game(kSideSounds, sequence_record());
                if (!owner_kept() && load<int32_t>(load<uint32_t>(context.address + kOwnerRecord) + kOwnerKnown) == 1) {
                    play(kOwnerChangedEffect);
                }
                break;
            }
            case 11:
                play(kCallEffect);
                store<uint32_t>(record + kTimer, 60);
                set_step(13);
                break;
            case 12: {
                const uint32_t timer = load<uint32_t>(record + kTimer) - 1;
                store<uint32_t>(record + kTimer, timer);
                if (timer == 0) {
                    set_step(4);
                    break;
                }
                call_game(kModeTransition, sequence_record());
                finalRoutine = kSideSounds;
                finalArgument = sequence_record();
                break;
            }
            case 13:
                if (load<uint32_t>(record + kTimer) == 0) {
                    finalRoutine = kStepLevels;
                    finalArgument = current;
                    break;
                }
                store<uint32_t>(record + kTimer, load<uint32_t>(record + kTimer) - 1);
                finalRoutine = kSideSounds;
                finalArgument = sequence_record();
                break;
            case 15: set_step(16); break;
            case 16:
                call_game(kSideSounds, current);
                if (signal_word(kSignalWord) == 1) {
                    play(kSignalEffect);
                    set_step(17);
                }
                break;
            case 17:
            case 20:
                finalRoutine = kSideSounds;
                finalArgument = current;
                break;
            case 18:
                play(kCallEffect);
                set_step(20);
                break;
            case 19:
                play(owner_kept() ? kOwnerKeptEffect : kOwnerChangedEffect);
                set_step(20);
                break;
            default:   // 0, 7 and 14
                break;
        }
    }
    if (finalRoutine != 0) tail_call_game(finalRoutine, finalArgument);
}

// match_start_levels: starts the levels of a match: the class sounds of the byte the context's +0x20 record points at,
// `record`'s words +0x20, +0x08 and +0x10 cleared and +0x04 set to 4, the pair owner's counter raised to 480, the
// balance (0C2E2098) set to the halfword at 0C2E45E4 minus 16384, the word at 0C2E209C to -2, the crowd delta to
// 7200 / (0.875 * the 0C17B620 entry of the current phase code), and the crowd amount to 2160 (0x4506FFFF, just
// below) when the two sides' states form a matching pair, else 0. Finally, as a tail call, snd_send_level sends the
// owner the level 70.
void start_levels(uint32_t record, ContextPointer context) {
    constexpr uint32_t kClassSounds = 0x0C093D5E;         // snd_start_class_sounds(index)
    constexpr uint32_t kRaiseCounter = 0x0C094474;        // match_raise_counter(record, value)
    constexpr uint32_t kPhaseCode = 0x0C113164;           // match_phase_stat_code() -> u8
    constexpr uint32_t kSidesPaired = 0x0C094848;         // match_sides_state_pair() -> 1 when paired
    constexpr uint32_t kSetLevel = 0x0C095178;            // snd_send_level(owner, level)
    constexpr uint32_t kPairOwner = 0x0C2E208C;           // word: the record the levels are kept for
    constexpr uint32_t kContextSoundRecord = 0x20;        // context: pointer to the class byte
    constexpr uint32_t kBalance = 0x0C2E2098;             // s16
    constexpr uint32_t kHeading = 0x0C2E45E4;             // s16
    constexpr uint32_t kWord209C = 0x0C2E209C;
    constexpr uint32_t kPhaseDelays = 0x0C17B620;         // s32 per phase code
    constexpr uint32_t kRecordWord04 = 0x04, kRecordWord08 = 0x08, kRecordWord10 = 0x10, kRecordWord20 = 0x20;
    constexpr uint32_t kRecordWord04Start = 4;
    constexpr uint32_t kStartCounter = 480;
    constexpr int16_t kHeadingOffset = -16384;
    constexpr int32_t kWord209CStart = -2;
    constexpr float kDelayScale = 0.875f, kDeltaNumerator = 7200.0f;
    constexpr float kPairedAmount = 0x1.0dfffep+11f;      // 2159.99976 (0x4506FFFF)
    constexpr uint32_t kStartLevel = 70;
    {
        GuestFrame frame(8);    // saved r13 and pr
        const uint32_t soundRecord = load<uint32_t>(context.address + kContextSoundRecord);
        call_game(kClassSounds, static_cast<int32_t>(load<int8_t>(soundRecord)));
        store<uint32_t>(record + kRecordWord20, 0);
        store<uint32_t>(record + kRecordWord04, kRecordWord04Start);
        store<uint32_t>(record + kRecordWord08, 0);
        store<uint32_t>(record + kRecordWord10, 0);
        call_game(kRaiseCounter, load<uint32_t>(kPairOwner), kStartCounter);
        store<int16_t>(kBalance, static_cast<int16_t>(load<int16_t>(kHeading) + kHeadingOffset));
        store<int32_t>(kWord209C, kWord209CStart);
        const uint32_t code = call_game<uint32_t>(kPhaseCode) & 0xFF;
        const float delay = static_cast<float>(load<int32_t>(kPhaseDelays + 4 * code)) * kDelayScale;
        store<float>(kAmountDelta, kDeltaNumerator / delay);
        store<float>(kAmount, call_game<int32_t>(kSidesPaired) == 1 ? kPairedAmount : 0.0f);
    }
    tail_call_game(kSetLevel, load<uint32_t>(kPairOwner), kStartLevel);
}

// match_step_level_by_state: moves the level at +0x18 of `record` one step towards a target chosen by the record's
// state word (+0x00), on the frames where the match state's frame count (+0x2C) is a multiple of the state's period,
// and hands a changed level to snd_send_level (a tail call):
//   * states 9 and 16: target 60, every frame;
//   * states 10 and 17: target 0, every 4th frame;
//   * states 11, 12 and 20: target 0, every frame;
//   * any other state: every 2nd frame, the pair distance minus 10, truncated and kept within 0..70 (0 below 0;
//     the distance is measured again for the upper clamp and once more for the value), as in match_step_level_toward_distance.
// The original sets a flag to 1 just before testing it, so a fourth arm of its code (target 70 or 0 by the distance,
// period 2) is unreachable and not reproduced.
void step_level_by_state(uint32_t record, ContextPointer context) {
    constexpr uint32_t kStateFrames = 0x2C;
    constexpr uint32_t kLevel = 0x18;
    constexpr uint32_t kPairOwner = 0x0C2E208C;          // word: the record the distance is measured for
    constexpr uint32_t kPairDistance = 0x0C095248;      // ai_player_pair_distance(context, owner): float
    constexpr uint32_t kSetLevel = 0x0C095178;          // snd_send_level(owner, level)
    constexpr float kDistanceOffset = -10.0f;
    constexpr int32_t kMaxLevel = 70, kRaisedTarget = 60;
    int32_t level;
    {
        GuestFrame frame(16);   // saved r11..r13 and pr
        int32_t period, target;
        switch (load<int32_t>(record)) {
            case 9:
            case 16:
                period = 1;
                target = kRaisedTarget;
                break;
            case 10:
            case 17:
                period = 4;
                target = 0;
                break;
            case 11:
            case 12:
            case 20:
                period = 1;
                target = 0;
                break;
            default: {
                period = 2;
                const auto distance_level = [&] {
                    const float distance = call_game<float>(kPairDistance, context, load<uint32_t>(kPairOwner));
                    return static_cast<int32_t>(op_ftrc(distance + kDistanceOffset));
                };
                target = 0;
                if (distance_level() >= 0) target = kMaxLevel >= distance_level() ? distance_level() : kMaxLevel;
                break;
            }
        }
        const int32_t frames = load<int32_t>(MatchContext(context).match_state() + kStateFrames);
        if (game_mod(frames, period) != 0) return;
        level = load<int32_t>(record + kLevel);
        if (level < target) {
            ++level;
        } else if (level > target) {
            --level;
        }
        if (load<int32_t>(record + kLevel) == level) return;
    }
    tail_call_game(kSetLevel, load<uint32_t>(kPairOwner), static_cast<uint32_t>(level));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C094F98, match_step_level_toward_distance, game::match::step_levels)
VS2_GAME_FUNCTION(0x0C094D98, match_update_balance, game::match::update_balance)
VS2_GAME_FUNCTION(0x0C094618, match_goal_crowd_reaction, game::match::goal_crowd_reaction)
VS2_GAME_FUNCTION(0x0C094094, match_state_step, game::match::state_step)
VS2_GAME_FUNCTION(0x0C093EBC, match_start_levels, game::match::start_levels)
VS2_GAME_FUNCTION(0x0C095074, match_step_level_by_state, game::match::step_level_by_state)
