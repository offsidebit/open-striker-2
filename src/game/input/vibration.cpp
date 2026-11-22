// Controller vibration during a match (called once per frame from the main loop, right before pad_ctrl_step).
//
// Each controller port (0 = A, 1 = B) gets a vibration unit from vibration_find_unit (one of its two expansion
// sockets whose device reports the vibration function 0x100; the chosen unit is kept at 0C35DECC + port). The port
// follows one side of the match: the side byte of the match state record, xor the port number. A small state
// machine per port turns what the side's player is doing into vibration effects, and every frame the effect's
// parameters go to the unit through 0C02418A (start vibration when the unit is ready).
//
// The player is the team's player named by the team word +0x308; its motion number is reached through the AI
// record (+0xD00, then +0x274, then the word there). The opposing side's player is found the same way. Which motion
// numbers mean what is not known; they are listed as the original tests them.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::input {
namespace {

// Game functions.
constexpr uint32_t kFindUnit = 0x0C116C8E;  // vibration_find_unit(port) -> 1 when a vibration unit was found
constexpr uint32_t kStartVibration = 0x0C02418A;  // vibration_start(unit, parameters) -> 0, -2 when not ready
constexpr uint32_t kJointPairLevel = 0x0C07BD40;  // player_pair_metric(player, pair, &out) -> 1 when out written

// Vibration state, per port.
constexpr uint32_t kInhibit = 0x0C2D82B0;      // u16: nonzero switches the whole step off
constexpr uint32_t kUnitOfPort = 0x0C35DECC;   // u8 per port: vibration unit chosen by vibration_find_unit
constexpr uint32_t kEffectOfPort = 0x0C35DECE; // u8 per port: current effect (EffectKind)
constexpr uint32_t kFrameOfPort = 0x0C35DED4;  // s32 per port: frames the effect has run
constexpr uint32_t kLengthOfPort = 0x0C35DEE0; // s32 per port: frames the effect lasts
constexpr uint32_t kBurstDelay = 0x0C35DEE8;   // u8: phase 9 countdown; the burst runs once it is down to 3

// Joint pairs tested for a contact: a list of four pair numbers, and per pair a mask bit and a reach.
constexpr uint32_t kPairList = 0x0C17FBD4;     // u8[4], copied to the frame first
constexpr uint32_t kSecondList = 0x0C17FBD8;   // u8[4], copied to the frame too but never read
constexpr uint32_t kListBytes = 4;
constexpr uint32_t kPairMask = 0x0C192AAC;     // u32 per pair
constexpr uint32_t kPairReach = 0x0C192958;    // float per pair
constexpr uint32_t kSinglePair = 2;           // the pair tested on its own (see below)
constexpr float kReachMargin = 0x1.333332p-2f; // 0.3 as the game stores it (0x3E999999)

// The match context (r14) and the records it points to.
constexpr uint32_t kCtxControl = 0x18;     // control record: byte +9 = the side whose phase effect runs
constexpr uint32_t kCtxPlayerData = 0x28;  // record of per-player words, indexed by the player's number
constexpr uint32_t kCtxState = 0x34;       // match state record
constexpr uint32_t kCtxTeams = 0x4C;       // team record pointers, by side
constexpr uint32_t kCtxControllers = 0x54; // controller record pointers, by side
constexpr uint32_t kCtxPlayers = 0xC4;     // player record pointers, by number
constexpr uint32_t kControlPhaseSide = 9;
constexpr uint32_t kStateScene = 4, kStateSub = 10, kStatePhase = 16, kStatePortSide = 84;
constexpr int16_t kSceneMatch = 3, kSubPlaying = 2;
constexpr int16_t kPhasePlay = 2, kPhasePlayAlt = 6, kPhaseDelayed = 9;
constexpr uint32_t kTeamSkip = 0x78;       // word: nonzero leaves the port alone this frame
constexpr uint32_t kTeamPlayer = 0x308;    // word: number of the team's player followed
constexpr uint32_t kPlayerNumber = 0x0C;   // s8
constexpr uint32_t kPlayerAi = 0xD00;      // word: AI record
constexpr uint32_t kAiMotion = 0x274;      // word: address of the motion number
constexpr uint32_t kDataPairMasks = 0x1F0; // u32 per player: pairs in contact
constexpr uint32_t kDataLevel = 0x2A0;     // float per player: compared with a joint pair's level
constexpr uint32_t kDataTouches = 0x140;   // u32 per player: one bit per player of either side (11 per side)
constexpr uint32_t kPlayersPerSide = 11;
constexpr uint32_t kControllerFlag = 46, kControllerMode = 19, kControllerDelay = 144;
constexpr uint8_t kModeDelayed = 2;

// Effects, per port. The power each one gives while it runs, and its frequency, are set by step_effect.
// Their meaning is not known; they are named after the power they give (kBurst: 7, 7, 2, then nothing).
enum EffectKind : uint8_t { kNone = 0, kPower5 = 1, kPower7 = 2, kBurst = 3, kPower2 = 4, kPower3 = 5, kPower6 = 6 };

// The vibration parameter block (unit, flag, power, frequency, increment) in the frame at kParamsAt.
constexpr uint32_t kFrameBytes = 112;  // six saved registers, fr15, pr, MACL and 76 bytes of locals
constexpr uint32_t kParamsAt = 68, kPairListAt = 64, kSecondListAt = 60;
constexpr uint32_t kLevelOutA = 36, kLevelOutB = 32, kLevelOutC = 28;  // float outputs of the pair level
constexpr uint8_t kParamUnit = 1;
constexpr int32_t kMaxPower = 7;
constexpr uint8_t kFrequencyOn = 15;

uint32_t word(uint32_t address) { return load<uint32_t>(address); }

uint8_t effect(uint32_t port) { return load<uint8_t>(kEffectOfPort + port); }
uint32_t frame_slot(uint32_t port) { return kFrameOfPort + 4 * port; }
uint32_t length_slot(uint32_t port) { return kLengthOfPort + 4 * port; }

// Starts `kind` lasting `length` frames; `restart` also clears the frame count (some transitions keep it).
void start_effect(uint32_t port, EffectKind kind, int32_t length, bool restart) {
    store<uint8_t>(kEffectOfPort + port, kind);
    store<int32_t>(length_slot(port), length);
    if (restart) store<int32_t>(frame_slot(port), 0);
}

// The side's followed player and its motion number.
uint32_t followed_player(ContextPointer ctx, uint32_t side) {
    const uint32_t team = word(ctx.address + kCtxTeams + 4 * side);
    return word(ctx.address + kCtxPlayers + 4 * word(team + kTeamPlayer));
}
int32_t player_number(uint32_t player) { return load<int8_t>(player + kPlayerNumber); }
int32_t motion_of(ContextPointer ctx, uint32_t player) {
    const uint32_t record = word(ctx.address + kCtxPlayers + 4 * player_number(player));
    return load<int32_t>(word(word(record + kPlayerAi) + kAiMotion));
}
uint32_t player_data(ContextPointer ctx, uint32_t field, uint32_t player) {
    return word(ctx.address + kCtxPlayerData) + field + 4 * player_number(player);
}

bool in(int32_t value, int32_t low, int32_t high) { return value >= low && value <= high; }

// The motion sets the original tests (motion numbers, meaning unknown).
bool in_motion_set_a(int32_t m) {
    return in(m, 510, 516) || in(m, 265, 267) || in(m, 539, 544) || m == 281 || m == 519 || m == 148 || m == 149;
}
bool in_motion_set_b(int32_t m) { return m == 477 || m == 479 || m == 480 || in(m, 483, 491); }
bool in_motion_set_c(int32_t m) { return m == 506 || m == 481 || m == 482 || m == 879 || m == 880 || in(m, 492, 506); }
bool in_motion_set_d(int32_t m) { return m == 506 || m == 481 || m == 482 || m == 879 || m == 880 || in(m, 497, 506); }
bool in_motion_set_e(int32_t m) {
    return in(m, 181, 264) || in(m, 271, 274) || in(m, 288, 315) || in(m, 891, 895) || m == 885 || m == 896 ||
           m == 900 || m == 904 || m == 905 || m == 907 || m == 908;
}
constexpr int32_t kSetFFirst = 276, kSetFLast = 280, kMotionG = 478;

// Whether joint pair `pair` of `player` is in contact and its level lies within the pair's reach (plus `margin`) of
// the player's data level. `levelOut` is the frame word the pair level is written to.
bool pair_within_reach(ContextPointer ctx, uint32_t player, uint32_t pair, uint32_t levelOut, bool margin) {
    if ((word(player_data(ctx, kDataPairMasks, player)) & word(kPairMask + 4 * pair)) == 0) return false;
    if (call_game<int32_t>(kJointPairLevel, player, pair, levelOut) == 0) return false;
    const float difference = load<float>(player_data(ctx, kDataLevel, player)) - load<float>(levelOut);
    float reach = load<float>(kPairReach + 4 * pair);
    if (margin) reach = reach + kReachMargin;
    return reach > std::fabs(difference);
}

// Advances the port's effect by a frame and returns the power to send; turns the frequency on where the effect
// does. A power of 0 sends nothing unless the burst effect is running.
int32_t step_effect(uint32_t port, uint8_t& frequency) {
    const uint8_t kind = effect(port);
    const uint32_t frames = frame_slot(port);
    int32_t power = 0;
    switch (kind) {
        case kBurst: {
            // Ignores the length: two strong frames, a weak one, then nothing until the effect is replaced.
            const int32_t frame = load<int32_t>(frames);
            power = (frame == 0 || frame == 1) ? 7 : frame == 2 ? 2 : 0;
            frequency = kFrequencyOn;
            break;
        }
        case kPower7:
        case kPower5:
        case kPower2:
        case kPower3:
        case kPower6: {
            constexpr int32_t kPower[] = {0, 5, 7, 0, 2, 3, 6};
            if (load<int32_t>(frames) < load<int32_t>(length_slot(port))) {
                power = kPower[kind];
                frequency = kFrequencyOn;
            }
            break;
        }
        default:
            frequency = kFrequencyOn;
            store<int32_t>(frames, 0);
            return 0;
    }
    store<int32_t>(frames, load<int32_t>(frames) + 1);
    return power;
}

void send(GuestFrame& frame, uint32_t port, int8_t power, uint8_t frequency) {
    const uint32_t params = frame[kParamsAt];
    store<uint8_t>(params + 1, 0);
    store<int8_t>(params + 2, static_cast<int8_t>(power < 0 ? 0 : power > kMaxPower ? kMaxPower : power));
    store<uint8_t>(params + 4, 0);
    store<uint8_t>(params + 0, kParamUnit);
    store<uint8_t>(params + 3, frequency);
    call_game<int32_t>(kStartVibration, static_cast<uint32_t>(load<uint8_t>(kUnitOfPort + port)), params);
}

// Chooses the port's effect from the followed player's motion and contacts during open play. Returns false when the
// frame's step is to be skipped altogether (the single pair is in contact but gave no level).
bool choose_play_effect(ContextPointer ctx, GuestFrame& frame, uint32_t port, uint32_t player, uint32_t rivalSide,
                        int32_t own, int32_t rival) {
    if (in_motion_set_a(own)) {
        if (effect(port) == kPower5) return true;
        if (in_motion_set_b(rival) && effect(port) != kPower5) start_effect(port, kPower5, 7, false);
        for (uint32_t i = 0; i < kListBytes; ++i) {
            const uint8_t pair = load<uint8_t>(frame[kPairListAt + i]);
            if (pair_within_reach(ctx, player, pair, frame[kLevelOutA], false)) start_effect(port, kPower5, 7, false);
        }
        // Any player of the other side touching this one while the rival's motion is in set C.
        const uint32_t firstBit = multiply_32(rivalSide, kPlayersPerSide);
        for (uint32_t i = 0; i < kPlayersPerSide; ++i) {
            const uint32_t bit = 1u << ((firstBit + i) & 31);
            if ((word(player_data(ctx, kDataTouches, player)) & bit) != 0 && in_motion_set_c(rival)) {
                start_effect(port, kPower5, 8, false);
            }
        }
        return true;
    }
    if (in_motion_set_b(rival)) {
        if (effect(port) != kPower6 && effect(port) != kPower2) start_effect(port, kPower6, 5, false);
        return true;
    }
    if ((word(player_data(ctx, kDataPairMasks, player)) & word(kPairMask + 4 * kSinglePair)) != 0) {
        const uint32_t levelOut = frame[kLevelOutB];
        if (call_game<int32_t>(kJointPairLevel, player, kSinglePair, levelOut) == 0) return false;
        const float difference = load<float>(player_data(ctx, kDataLevel, player)) - load<float>(levelOut);
        const float reach = load<float>(kPairReach + 4 * kSinglePair) + kReachMargin;
        if (reach > std::fabs(difference) && in_motion_set_e(own) && effect(port) != kBurst) {
            start_effect(port, kBurst, 4, true);
        }
        return true;
    }
    if (in(own, kSetFFirst, kSetFLast)) {
        if (effect(port) == kPower7) return true;
        for (uint32_t i = 0; i < kListBytes; ++i) {
            const uint8_t pair = load<uint8_t>(frame[kPairListAt + i]);
            if (pair_within_reach(ctx, player, pair, frame[kLevelOutC], true)) start_effect(port, kPower7, 9, false);
        }
        return true;
    }
    if (in_motion_set_b(own)) {
        if (effect(port) != kPower6 && effect(port) != kPower2) start_effect(port, kPower6, 15, true);
        return true;
    }
    if (in_motion_set_c(own)) {
        if (effect(port) != kPower2 && effect(port) != kPower6) start_effect(port, kPower2, 12, true);
        return true;
    }
    if (own == kMotionG) {
        if (effect(port) != kPower6 && effect(port) != kPower2) start_effect(port, kPower6, 20, true);
        return true;
    }
    if (in_motion_set_d(rival)) {
        if (effect(port) != kPower3 && effect(port) != kPower5) start_effect(port, kPower3, 6, true);
        return true;
    }
    // Nothing new: the shorter effects end here (the burst after its fourth frame).
    const uint8_t kind = effect(port);
    if ((kind == kBurst && load<int32_t>(frame_slot(port)) >= 4) || kind == kPower2 || kind == kPower3 ||
        kind == kPower5 || kind == kPower7) {
        store<uint8_t>(kEffectOfPort + port, kNone);
    }
    return true;
}

// The side a port follows, or -1 when the port has no unit or the side's team word +0x78 is set.
int32_t port_side(ContextPointer ctx, uint32_t port) {
    if (call_game<int32_t>(kFindUnit, port) == 0) return -1;
    const uint32_t state = word(ctx.address + kCtxState);
    const uint32_t side = (load<uint8_t>(state + kStatePortSide) ^ port) & 0xFF;
    if (word(word(ctx.address + kCtxTeams + 4 * side) + kTeamSkip) != 0) return -1;
    return static_cast<int32_t>(side);
}

bool phase_is(ContextPointer ctx, bool delayedPhase) {
    const uint32_t state = word(ctx.address + kCtxState);
    if (load<int16_t>(state + kStateScene) != kSceneMatch) return false;
    if (load<int16_t>(state + kStateSub) != kSubPlaying) return false;
    const int16_t phase = load<int16_t>(state + kStatePhase);
    return delayedPhase ? phase == kPhaseDelayed : (phase == kPhasePlay || phase == kPhasePlayAlt);
}

}  // namespace

// vibration_frame_step @0C116CFE. During open play (phase 2 or 6) each port's effect follows its player's motion;
// in phase 9 the side named by the control record gets the burst effect: its controller record's byte +144 is a
// countdown that restarts the effect each frame while above 3, after which the port runs at full power for six
// frames. The frequency byte starts at 0 and, once an effect turns it on, stays on for the other port too.
void vibration_frame_step(ContextPointer ctx) {
    const SavedMacl savedMacl;
    GuestFrame frame(kFrameBytes);
    uint8_t frequency = 0;
    int8_t phasePower = 0;
    copy_bytes(frame[kPairListAt], kPairList, kListBytes);
    copy_bytes(frame[kSecondListAt], kSecondList, kListBytes);
    if (load<uint16_t>(kInhibit) != 0) return;

    if (phase_is(ctx, false)) {
        for (uint32_t port = 0; port < 2; ++port) {
            const int32_t side = port_side(ctx, port);
            if (side < 0) continue;
            const uint32_t rivalSide = static_cast<uint32_t>(side) ^ 1;
            const uint32_t player = followed_player(ctx, static_cast<uint32_t>(side));
            const int32_t own = motion_of(ctx, player);
            const int32_t rival = motion_of(ctx, followed_player(ctx, rivalSide));
            if (!choose_play_effect(ctx, frame, port, player, rivalSide, own, rival)) continue;
            const int8_t power = static_cast<int8_t>(step_effect(port, frequency));
            if (power == 0 && effect(port) != kBurst) continue;
            send(frame, port, power, frequency);
        }
        return;
    }
    if (!phase_is(ctx, true)) return;
    for (uint32_t port = 0; port < 2; ++port) {
        const int32_t side = port_side(ctx, port);
        if (side < 0) continue;
        if (load<uint8_t>(word(ctx.address + kCtxControl) + kControlPhaseSide) == static_cast<uint32_t>(side)) {
            const uint32_t controller = word(ctx.address + kCtxControllers + 4 * side);
            if (load<int8_t>(controller + kControllerFlag) != 0 &&
                load<uint8_t>(controller + kControllerMode) == kModeDelayed && effect(port) != kBurst) {
                store<int8_t>(kBurstDelay, load<int8_t>(controller + kControllerDelay));
                store<uint8_t>(kEffectOfPort + port, kBurst);
            }
        } else {
            store<uint8_t>(kEffectOfPort + port, kNone);
        }
        if (effect(port) == kBurst) {
            if (load<uint8_t>(kBurstDelay) > 3) {
                store<int8_t>(kBurstDelay, static_cast<int8_t>(load<int8_t>(kBurstDelay) - 1));
                store<int32_t>(length_slot(port), 6);
                store<int32_t>(frame_slot(port), 0);
            } else {
                if (load<int32_t>(frame_slot(port)) < load<int32_t>(length_slot(port))) {
                    phasePower = kMaxPower;
                    frequency = kFrequencyOn;
                } else {
                    phasePower = 0;
                }
                store<int32_t>(frame_slot(port), load<int32_t>(frame_slot(port)) + 1);
            }
        } else {
            phasePower = 0;
            frequency = kFrequencyOn;
            store<int32_t>(frame_slot(port), 0);
        }
        send(frame, port, phasePower, frequency);
    }
}

}  // namespace vs2::game::input

VS2_GAME_FUNCTION(0x0C116CFE, vibration_frame_step, game::input::vibration_frame_step)
