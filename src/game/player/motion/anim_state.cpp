// The per-frame animation state machine of a player's AI record: after the animation is advanced it runs the step
// of the current interaction state (+484), and when that step reports completion it moves on along the AI's step
// sequence (+472), which may start a new action through the action pipeline.
#include "abi.h"
#include "guest.h"
#include "player/context.h"
#include "player/fields.h"
#include "player/zones/planar.h"

namespace vs2::game::player {
namespace {

// Game routines called through the game's calling convention.
constexpr uint32_t kRequestWithMates = 0x0C0B5C7A;  // player_request_action_with_mates(code)
constexpr uint32_t kAnswerHandover = 0x0C0B8372;    // player_answer_handover(player)
constexpr uint32_t kAdvanceKeys = 0x0C0EF0CE;       // player_anim_advance_keys(player, &key, 0)
constexpr uint32_t kSetAnimTime = 0x0C0DAE38;       // player_set_value_4a4_clear_flag_100(player, time)
constexpr uint32_t kLookupPoseIndices = 0x0C0DFFE8;  // player_lookup_pose_indices(player)
constexpr uint32_t kRequestCloseToActive = 0x0C0B9A3C;  // player_request_close_to_active(player)
constexpr uint32_t kPlaySound = 0x0C116052;         // snd_play_se_command_3(effect)
constexpr uint32_t kPairDistanceCheck = 0x0C0B8CA6;  // player_pair_distance_check(player, partner) -> non-zero
constexpr uint32_t kModeAllowedBits = 0x0C113202;   // player_mode_allowed_bits(mode) -> bits
constexpr uint32_t kApplyAction = 0x0C061078;       // ai_pipeline_apply_action(record, player, key, table;
                                                    //   pushed: 1, 0, 0, 1)
constexpr uint32_t kStepAnim = 0x0C0BB42C;          // player_step_anim(player)

// Player record.
constexpr uint32_t kPlayerNumber = 12;    // s8
constexpr uint32_t kPlayerTeamCode = 14;  // s8, compared with another player's +15
constexpr uint32_t kOtherTeamCode = 15;   // s8
constexpr uint32_t kPlayerFlags = 24;     // word
constexpr uint32_t kPlayerHeading = 44;   // word: 16-bit angle
constexpr uint32_t kPlayerAnim = 68;      // s16: animation id
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerAnimTime = 1184;  // float
constexpr uint32_t kPlayerAi = 0xD00;
constexpr uint32_t kFlagClearedOnCode25 = 0x02, kFlagReached = 0x400;
constexpr uint32_t kFlagReachedShift = 10;

// AI record.
constexpr uint32_t kAiOptionsFirst = 12, kAiOptionsSecond = 13;  // s8: entries of the options table
constexpr uint32_t kAiSequence = 472;      // word: pointer to the next 16-byte step of the sequence, 0 for none
constexpr uint32_t kAiStepValue = 476;     // word: the step's first word (1 when the waiting state completes)
constexpr uint32_t kAiAnimFlags = 480;     // word
constexpr uint32_t kAiState = 484;         // word: interaction state, 0..18
constexpr uint32_t kAiStepArgument = 492;  // word
constexpr uint32_t kAiTimer = 496;         // word: frame counter of several states
constexpr uint32_t kAiPartner = 500;       // word: player number, -2 for none
constexpr uint32_t kAiSecondPartner = 504;  // word: player number, -2 for none
constexpr uint32_t kAiRequestBit = 508;    // u16: this player's bit in the request masks
constexpr uint32_t kAiPlaceX = 512, kAiPlaceZ = 516;  // floats: where the action places the player
constexpr uint32_t kAiProgress = 544;      // float
constexpr uint32_t kAiReady = 556;         // s8
constexpr uint32_t kAiPipeline = 628;      // the action pipeline record
constexpr uint32_t kAiTimeSet = 670;       // u8: set to 1 after the animation time is set
constexpr uint32_t kAnimFlagPartnerReady = 0x40, kAnimFlagPlaced = 0x80, kAnimFlagReport = 0x100;

// Sequence step: four words.
constexpr uint32_t kStepValue = 0, kStepArgument = 4, kStepTable = 8, kStepState = 12, kStepBytes = 16;
constexpr int32_t kStepEnd = -1;  // a step value of -1 ends the sequence; an argument of -1 keeps the AI's

// Match context and the records it points to.
constexpr uint32_t kCtxActionRecord = 28;  // pointer: record whose byte +204 is the current action code
constexpr uint32_t kActionCode = 204;      // u8
constexpr uint32_t kCtxOptionsTable = 12;  // pointer: 36-byte entries from +36, byte +14 compared
constexpr uint32_t kOptionsEntries = 36, kOptionsEntryBytes = 36, kOptionsEntryLevel = 14;
constexpr uint32_t kCtxReport = 40;        // pointer: report bytes from +16, one per player number
constexpr uint32_t kReportBytes = 16;
constexpr uint32_t kCtxAnimRecords = 56;   // pointer: animation record per animation id
constexpr uint32_t kAnimKeys = 4;          // pointer to a pointer to the first key
constexpr uint32_t kAnimKind = 17;         // u8
constexpr uint32_t kClockTick = 8, kClockPhase = 16, kClockSubPhase = 18;  // s16
constexpr uint32_t kClockFrames = 32, kClockWord84 = 84;  // words
constexpr uint32_t kStateFocusPlayer = 176;  // word in the match state: player number, -2 for none

// Global request masks and flags.
constexpr uint32_t kPendingMask = 0x0C2E6770;   // word: bits of pending requests
constexpr uint32_t kPendingFlags = 0x0C2E6774;  // word
constexpr uint32_t kSoundLatch = 0x0C2E6760;    // u8: 1 arms the effect of animation 906

// Action tables handed to the pipeline.
constexpr uint32_t kPresetKeys = 0x0C12BE14;     // first key used for action code 29
constexpr uint32_t kTablePlaced = 0x0C1389DC;    // when mode 1 allows it and the clock word +84 is clear
constexpr uint32_t kTableAhead = 0x0C138A58;     // when the first options level is above the second's
constexpr uint32_t kTableBehind = 0x0C1389D2;

constexpr int32_t kNone = -2;
constexpr uint32_t kEffectWhistle = 118;  // sound effect

// Animation ids and action codes tested by the states.
constexpr int16_t kAnimHandoverA = 490, kAnimHandoverB = 483, kAnimHandoverC = 491;
constexpr int16_t kAnimTimed150 = 606, kAnimSoundA = 906, kAnimSoundB = 685, kAnimSoundC = 629;
constexpr uint32_t kAnimReachA = 625, kAnimReachB = 584, kAnimLongWait = 576;
constexpr uint32_t kPartnerAnimA = 562, kPartnerAnimB = 563, kPartnerAnimC = 561, kPartnerAnimD = 566;
constexpr uint32_t kPartnerAnimTurn = 567;

}  // namespace

// One frame of a player's interaction state machine (AI record at +0xD00):
//  * under action code 27 handover animations ask the mates for the action; the handover is answered, the current
//    key of the animation advanced (the preset keys for action code 29), and with animation flags set some
//    animations get a fixed animation time; code 25 clears a player flag of the focus player;
//  * the step of the interaction state (+484) runs - waits on timers (+496), on the clock, on animation time or the
//    partner's state, places the player and applies an action through the pipeline - and may report completion;
//  * with the report flag (+0x100) the player's report byte is set; on completion (and an animation kind below 71)
//    the next step of the AI's sequence (+472) is taken: a step value of -1 ends it (clearing the request bit), else
//    its table (or the one chosen this frame) is applied, the animation time set, and its value, state and
//    argument copied into the AI record.
void player_anim_state_update(uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 68;  // r8-r13, pr and 40 bytes of locals
    constexpr uint32_t kLocalKey = 4;     // the current animation key, advanced in place
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const auto clock = [&] { return load<uint32_t>(context.address + kCtxClock); };
    const auto focusPlayer = [&] { return load<int32_t>(ctx.state() + kStateFocusPlayer); };
    const auto isFocus = [&] { return load<int8_t>(player + kPlayerNumber) == focusPlayer(); };
    const auto currentActionCode = [&] {
        return load<uint8_t>(load<uint32_t>(context.address + kCtxActionRecord) + kActionCode);
    };
    const auto requestBit = [&] { return static_cast<uint32_t>(load<uint16_t>(ai + kAiRequestBit)); };

    const int16_t anim = load<int16_t>(player + kPlayerAnim);
    const uint32_t animRecord = load<uint32_t>(load<uint32_t>(context.address + kCtxAnimRecords) + 4 * anim);
    uint32_t actionCode = currentActionCode();
    uint32_t focus = 0, focusAi = 0, partner = 0;
    int16_t partnerAnimId = 0;

    if (actionCode != 27 && isFocus()) {
        const int16_t current = load<int16_t>(player + kPlayerAnim);
        if (current == kAnimHandoverA || current == kAnimHandoverB || current == kAnimHandoverC) {
            actionCode = 27;
            call_game(kRequestWithMates, 27);
            store<uint8_t>(load<uint32_t>(context.address + kCtxActionRecord) + kActionCode, 27);
        }
    }
    call_game(kAnswerHandover, player);
    const uint32_t firstKey = actionCode == 29 ? kPresetKeys : load<uint32_t>(load<uint32_t>(animRecord + kAnimKeys));
    store<uint32_t>(frame[kLocalKey], firstKey);
    call_game(kAdvanceKeys, player, frame[kLocalKey], 0);
    if (load<uint32_t>(ai + kAiAnimFlags) == 0) return;

    if (load<int16_t>(player + kPlayerAnim) == kAnimHandoverA && isFocus()) {
        call_game(kSetAnimTime, player, 76.0f);
    } else if (load<int16_t>(player + kPlayerAnim) == kAnimTimed150 && actionCode == 5) {
        call_game(kSetAnimTime, player, 150.0f);
    }
    call_game(kLookupPoseIndices, player);
    if (actionCode == 25 && isFocus()) {
        store<uint32_t>(player + kPlayerFlags, load<uint32_t>(player + kPlayerFlags) & ~kFlagClearedOnCode25);
    }
    if (focusPlayer() != kNone) {
        focus = ctx.player(focusPlayer());
        focusAi = load<uint32_t>(focus + kPlayerAi);
    }
    // The original loads the tiny-square constant into the first float argument register here and keeps it there
    // through the (unused) partner distances below; the action pipeline may read it later.
    g_cpu.fr.f[4] = kTinySquare;
    if (load<int32_t>(ai + kAiPartner) != kNone) {
        partner = ctx.player(load<int32_t>(ai + kAiPartner));
        partnerAnimId = load<int16_t>(partner + kPlayerAnim);
    }
    if (focusPlayer() != kNone && load<int8_t>(player + kPlayerTeamCode) == load<int8_t>(focus + kOtherTeamCode) &&
        focusPlayer() != load<int32_t>(ai + kAiSecondPartner)) {
        call_game(kRequestCloseToActive, player);
    }

    const uint32_t ownAnim = static_cast<uint16_t>(anim);
    const uint32_t partnerAnim = static_cast<uint16_t>(partnerAnimId);
    const auto reached = [&] { return ((load<uint32_t>(player + kPlayerFlags) >> kFlagReachedShift) & 1) != 0; };
    const auto applyAction = [&](uint32_t table) {
        const PushedWords pushed{1, 0, 0, 1};
        call_game(kApplyAction, ai + kAiPipeline, player, load<uint32_t>(frame[kLocalKey]), table);
    };
    const auto setAnimTime = [&] {
        call_game(kSetAnimTime, player, load<float>(player + kPlayerAnimTime));
        store<uint8_t>(ai + kAiTimeSet, 1);
    };
    const auto placePlayer = [&] {
        store<float>(player + kPlayerX, load<float>(ai + kAiPlaceX));
        store<float>(player + kPlayerZ, load<float>(ai + kAiPlaceZ));
    };
    // Counts the timer down; true (with the timer back at 0) when it had run out.
    const auto timerExpired = [&] {
        const int32_t timer = load<int32_t>(ai + kAiTimer);
        store<int32_t>(ai + kAiTimer, timer - 1);
        if (timer != 0) return false;
        store<int32_t>(ai + kAiTimer, 0);
        return true;
    };

    bool done = false;
    uint32_t chosenTable = 0;
    switch (load<uint32_t>(ai + kAiState)) {
        case 6:
            if (load<uint8_t>(animRecord + kAnimKind) != 1) break;
            [[fallthrough]];
        case 0:
            if (load<int8_t>(ai + kAiReady) == 0) break;
            done = true;
            store<uint32_t>(ai + kAiStepValue, 1);
            break;
        case 1: {
            bool setReached = false;
            if (ownAnim == kAnimReachA && load<float>(player + kPlayerAnimTime) > 90.0f) setReached = true;
            if (!setReached && ownAnim == kAnimReachB && load<float>(player + kPlayerAnimTime) > 29.0f)
                setReached = true;
            if (setReached)
                store<uint32_t>(player + kPlayerFlags, load<uint32_t>(player + kPlayerFlags) | kFlagReached);
            if (load<uint8_t>(kSoundLatch) == 1 && load<int16_t>(player + kPlayerAnim) == kAnimSoundA &&
                load<float>(player + kPlayerAnimTime) > 86.0f) {
                store<uint8_t>(kSoundLatch, 2);
                call_game(kPlaySound, kEffectWhistle);
            }
            if (!reached()) break;
            done = true;
            if ((load<int16_t>(player + kPlayerAnim) == kAnimSoundB && isFocus()) ||
                load<int16_t>(player + kPlayerAnim) == kAnimSoundC) {
                call_game(kPlaySound, kEffectWhistle);
            }
            break;
        }
        case 2:
            if (currentActionCode() == 8) {
                if (load<int32_t>(ai + kAiTimer) == 0 || partnerAnim == kPartnerAnimA || partnerAnim == kPartnerAnimB) {
                    done = true;
                } else if (load<int32_t>(ai + kAiTimer) == 1) {
                    store<int32_t>(ai + kAiTimer, load<int32_t>(ai + kAiTimer) + 1);
                }
            }
            if (timerExpired()) done = true;
            break;
        case 4:
            store<uint32_t>(kPendingMask, load<uint32_t>(kPendingMask) & ~requestBit());
            if (load<int32_t>(clock() + kClockFrames) >= 120 && load<uint32_t>(kPendingMask) != 0) break;
            done = true;
            store<uint32_t>(player + kPlayerHeading, 0);
            break;
        case 5: done = true; break;
        case 7:
            if (load<int32_t>(ai + kAiPartner) == kNone) break;
            store<uint32_t>(ai + kAiAnimFlags, load<uint32_t>(ai + kAiAnimFlags) & ~kAnimFlagPartnerReady);
            if (call_game<int32_t>(kPairDistanceCheck, player, partner) != 0) done = true;
            break;
        case 8:
            if (currentActionCode() == 2 && 3.0f > load<float>(ai + kAiProgress)) {
                done = true;
                break;
            }
            if (load<float>(ai + kAiProgress) > 0.75f) break;
            store<uint32_t>(ai + kAiState, 9);
            [[fallthrough]];
        case 9:
            if (reached()) done = true;
            break;
        case 10:
            if ((load<uint32_t>(ai + kAiAnimFlags) & kAnimFlagPlaced) == 0) {
                call_game(kStepAnim, player);
                break;
            }
            placePlayer();
            if (call_game<int32_t>(kModeAllowedBits, 1) != 0 && load<uint32_t>(clock() + kClockWord84) == 0) {
                chosenTable = kTablePlaced;
            } else {
                const uint32_t options = load<uint32_t>(context.address + kCtxOptionsTable) + kOptionsEntries;
                const auto level = [&](uint32_t field) {
                    return load<uint8_t>(options + kOptionsEntryBytes * load<int8_t>(ai + field) + kOptionsEntryLevel);
                };
                const uint32_t first = level(kAiOptionsFirst);
                const uint32_t second = level(kAiOptionsSecond);
                chosenTable = static_cast<int32_t>(first - second) > 0 ? kTableAhead : kTableBehind;
            }
            applyAction(chosenTable);
            // The original tests the clock phase against 14 "or" 10 here, which always passes.
            setAnimTime();
            store<uint32_t>(ai + kAiState, 11);
            break;
        case 12:
            if (!timerExpired()) break;
            store<uint32_t>(ai + kAiAnimFlags, 0);
            {
                const int16_t phase = load<int16_t>(clock() + kClockPhase);
                if (phase == 16) break;
                if (load<int16_t>(clock() + kClockSubPhase) == 9 && phase == 17) break;
                store<uint32_t>(clock() + kClockFrames, 1);
            }
            break;
        case 13:
            // The focus AI is 0 when there is no focus player; the original reads through it all the same.
            if (load<int32_t>(focusAi + kAiPartner) == load<int8_t>(player + kPlayerNumber) &&
                load<int32_t>(focusAi + kAiTimer) >= 70) {
                break;
            }
            if (load<int32_t>(focusAi + kAiSecondPartner) != load<int8_t>(player + kPlayerNumber)) {
                done = true;
                break;
            }
            if (load<int32_t>(focusAi + kAiTimer) >= 60) break;
            done = true;
            break;
        case 14:
            if (actionCode == 8) {
                if (partnerAnim == kPartnerAnimC || partnerAnim == kPartnerAnimD) done = true;
                break;
            }
            if (actionCode != 10 || partnerAnim != kPartnerAnimTurn) break;
            if (60.0f > load<float>(partner + kPlayerAnimTime)) break;
            done = true;
            {
                const float dz = load<float>(partner + kPlayerZ) - load<float>(player + kPlayerZ);
                const float dx = load<float>(partner + kPlayerX) - load<float>(player + kPlayerX);
                const int32_t angle = context_angle(context.address, dx, dz);
                store<uint32_t>(player + kPlayerHeading, static_cast<uint16_t>(angle));
            }
            break;
        case 15:
            if (!(56.0f > load<float>(player + kPlayerAnimTime)) || ownAnim != kAnimLongWait) done = true;
            break;
        case 16:
            if (load<int16_t>(clock() + kClockTick) == 1) {
                if ((load<uint32_t>(ai + kAiAnimFlags) & kAnimFlagPlaced) == 0) {
                    call_game(kStepAnim, player);
                    // The original compares the masked flag with 1, which never holds.
                    const uint32_t placed = load<uint32_t>(ai + kAiAnimFlags) & kAnimFlagPlaced;
                    if (placed == 1) done = true;
                    break;
                }
                placePlayer();
                chosenTable = kTablePlaced;
            } else {
                if (load<int16_t>(clock() + kClockTick) == 0) {
                    if (load<int16_t>(clock() + kClockPhase) == 16 && load<int32_t>(clock() + kClockFrames) < 540) {
                        done = true;
                    }
                    break;
                }
                if ((load<uint32_t>(ai + kAiAnimFlags) & kAnimFlagPlaced) == 0) {
                    call_game(kStepAnim, player);
                    break;
                }
                placePlayer();
                chosenTable = kTableAhead;
            }
            applyAction(chosenTable);
            setAnimTime();
            store<uint32_t>(ai + kAiState, 11);
            break;
        case 17:
            if (load<int16_t>(clock() + kClockPhase) == 16 && load<int32_t>(clock() + kClockFrames) < 480) done = true;
            break;
        case 18: {
            const uint32_t kind = load<uint8_t>(animRecord + kAnimKind);
            if (kind == 1 || kind == 71 || kind == 72) done = true;
            break;
        }
        default:  // 3, 11 and anything from 19 on
            break;
    }

    if ((load<uint32_t>(ai + kAiAnimFlags) & kAnimFlagReport) != 0) {
        const uint32_t reports = load<uint32_t>(context.address + kCtxReport) + kReportBytes;
        store<uint8_t>(reports + load<int8_t>(player + kPlayerNumber), 1);
    }
    if (!done || load<uint8_t>(animRecord + kAnimKind) >= 71) return;
    const uint32_t step = load<uint32_t>(ai + kAiSequence);
    if (step == 0) return;

    if (load<int32_t>(step + kStepValue) == kStepEnd) {
        if ((requestBit() & load<uint32_t>(kPendingFlags)) == 0) {
            store<uint32_t>(ai + kAiAnimFlags, 0);
            return;
        }
        store<uint32_t>(kPendingFlags, load<uint32_t>(kPendingFlags) & ~requestBit());
        store<uint32_t>(ai + kAiState, 12);
        if (load<uint32_t>(ai + kAiTimer) != 0) return;
        store<uint32_t>(ai + kAiTimer, 60);
        return;
    }

    bool setTime;
    if (load<uint32_t>(step + kStepTable) != 0) {
        const int16_t phase = load<int16_t>(clock() + kClockPhase);
        applyAction(load<uint32_t>(step + kStepTable));
        setTime = phase != 14 && phase != 10;
    } else if (chosenTable != 0) {
        const int16_t phase = load<int16_t>(clock() + kClockPhase);
        applyAction(chosenTable);
        setTime = phase != 14 && phase != 10;
    } else {
        setTime = false;
    }
    if (setTime) setAnimTime();
    store<uint32_t>(ai + kAiStepValue, load<uint32_t>(step + kStepValue));
    store<uint32_t>(ai + kAiState, load<uint32_t>(step + kStepState));
    if (load<int32_t>(step + kStepArgument) != kStepEnd) {
        store<uint32_t>(ai + kAiStepArgument, load<uint32_t>(step + kStepArgument));
    }
    store<uint32_t>(ai + kAiSequence, step + kStepBytes);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B8E38, player_anim_state_update, game::player::player_anim_state_update)
