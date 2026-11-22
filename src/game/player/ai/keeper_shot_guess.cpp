// Slot 9 of the player state dispatcher (action_dispatch.cpp): by its mechanics a keeper facing a shot. Phase 0
// reads where the shot will cross (an event-ring sample: its height and its sideways position, signed by the team's
// direction), counts it in the subject's left / centre / right history and picks one of nine cells of the goal - from
// the subject's pose when the side is controlled (pose_cell_store), otherwise at random, biased by the history and
// made to "read" the shot at higher difficulty. The cell either commits the keeper to the shot (flag +46) or sets a
// dive point; then the target, the speed level and a distance band are set. Phase 1 waits for the event, phase 2
// releases the keeper. The reading as a keeper is inferred from the mechanics (a 3x3 cell grid, a height and a
// sideways offset of the shot); the code is never reached in the sessions recorded so far.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "gfx/vector_unit.h"
#include "libc/runtime.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSetTargetPos = 0x0C0C869C;     // player_set_target_pos(player, mode, value, x, z)
constexpr uint32_t kPoseCellStore = 0x0C0A471E;    // pose_cell_store(state, &cell)
constexpr uint32_t kEventGetXyz = 0x0C070F50;      // match_event_get_xyz(ring, sequence, &x, &y, [stack] &z)
constexpr uint32_t kRandomAbs = 0x0C10AA1C;        // rand_float_abs() -> [0, 1)
constexpr uint32_t kStoreSpeedLevel = 0x0C0A2008;  // ai_store_speed_level(state)
constexpr uint32_t kOffsetByAngle = 0x0C0A46E0;    // math_offset_point_by_angle(state, &x, &z, x, z, distance)
constexpr uint32_t kClearState = 0x0C09C840;       // player_clear_state_record(state)
constexpr uint32_t kSetActionSlot = 0x0C09CB96;    // player_set_action_slot(state, slot)

constexpr uint32_t kShotHistory = 0x0C25B744;      // 4 bytes per team slot: right, centre, left, total
constexpr uint32_t kGuessCells = 0x0C134870;       // s8 cell by (row, column), 3 per row

// State record.
constexpr uint32_t kStateSubject = 0x00, kStatePlayer = 0x04;   // words
constexpr uint32_t kStateFlag = 0x09;          // byte
constexpr uint32_t kStateCode = 0x0B;          // u8: 7 once the target was first set
constexpr uint32_t kStateRelease = 0x0E;       // byte
constexpr uint32_t kStateBand = 0x12;          // byte: distance band of the dive point, 0..3
constexpr uint32_t kStateStance = 0x13;        // byte
constexpr uint32_t kStateWord36 = 0x24, kStateActive = 0x34;   // words
constexpr uint32_t kStateHalf120 = 0x78;       // u16
constexpr uint32_t kStateScale = 0x7C;         // float
constexpr uint32_t kStatePhase = 0x2C;         // u8: 0 decide, 1 wait, 2 release
constexpr uint32_t kStateStarted = 0x2D;       // byte
constexpr uint32_t kStateCommitted = 0x2E;     // byte: 1 when the keeper goes for the shot itself
constexpr uint32_t kStateEvent = 0x90;         // word: event sequence number
constexpr uint32_t kStateTargetX = 0xA0, kStateTargetY = 0xA4, kStateTargetZ = 0xA8;

// Subject record (a player record) and the player record the state drives.
constexpr uint32_t kSubjectTeam = 0x0E, kSubjectTeamSlot = 0x0F;   // s8
constexpr uint32_t kSubjectTargetWord = 0x28;
constexpr uint32_t kSubjectAction = 0x44;      // s16
constexpr uint32_t kSubjectX = 0x470, kSubjectZ = 0x478;
constexpr uint32_t kPlayerTargetWord = 0x84;
constexpr uint32_t kPlayerReach = 0x94;        // float
constexpr uint32_t kPlayerMode = 0x2FD;        // u8
constexpr uint32_t kPlayerGate = 0x2FE;        // u8
constexpr uint32_t kPlayerAiCode = 0x3C4;      // byte, set to 7 on every call
constexpr int16_t kActionReleases = 867;

// Team record, match record (context +12), world / event ring (context +4) and the state record (context +52).
constexpr uint32_t kTeamSide = 0x34;           // float: +-1, the direction the team plays
constexpr uint32_t kTeamDirection = 0x4C;      // float
constexpr uint32_t kTeamTargetValue = 0x64;    // u16
constexpr uint32_t kContextWorld = 4, kContextMatch = 12, kContextState = 52;
constexpr uint32_t kMatchLevel = 0x0B;         // u8: difficulty 0..3
constexpr uint32_t kMatchSides = 0x24, kMatchSideBytes = 36, kMatchSideControlled = 24;   // s8 per team
constexpr uint32_t kWorldMode = 0x00;          // s8
constexpr uint32_t kWorldClock = 0x04;         // s32: current event sequence
constexpr uint32_t kWorldSamples = 0x98, kWorldSampleBytes = 28, kWorldSampleMask = 511;
constexpr uint32_t kSampleY = 0x0C, kSampleZ = 0x10;
constexpr uint32_t kWorldNoShot = 0x3978;      // s32: -2 when there is none
constexpr uint32_t kWorldShotEvent = 0x3990;   // s32: the shot's event, negative when unknown
constexpr uint32_t kWorldAltEvent = 0x397C;    // s32
constexpr uint32_t kStateSubScene = 0x10;      // s16 of the context's state record
constexpr int16_t kSubSceneA = 10, kSubSceneB = 9;

constexpr float kTargetDepth = 52.25f;
constexpr float kHistoryWide = 0x1.3c28f4p+0f;   // 1.235 (0x3F9E147A): beyond it a shot counts as left or right
constexpr float kReadWide = 0x1.deb84ep-1f;      // 0.935 (0x3F6F5C27)
constexpr float kCentreWide = 0x1.88f5cp+0f;     // 1.535 (0x3FC47AE0)
constexpr float kCentreDive = 0x1.333332p+0f;    // the game's 1.2 (0x3F999999)
constexpr float kNearDive = 0x1.266666p+1f;      // 2.3 (0x40133333), times the team side
constexpr float kFarDive = 0x1.666666p+1f;       // 2.8 (0x40333333), times the team side
constexpr float kHighCut = 0x1.933332p+0f;       // 1.575 (0x3FC99999)
constexpr float kMidHigh = 0x1.acccccp+0f;       // 1.675 (0x3FD66666)
constexpr float kMidLow = 0x1.dc28f6p-2f;        // 0.465 (0x3EEE147B)
constexpr float kLowCut = 0x1.10a3d6p+0f;        // 1.065 (0x3F8851EB)
constexpr float kLowDiveHeight = 0x1.d3458cp-3f;   // 0.22816 (0x3E69A2C6)
constexpr float kMidDiveHeight = 0x1.3851eap+0f;   // 1.22 (0x3F9C28F5)
constexpr float kHighDiveHeight = 0x1.c66664p+0f;  // 1.775 (0x3FE33332)
constexpr float kStandHeight = 0x1.87ae14p-1f;     // 0.765 (0x3F43D70A)
constexpr float kOverHeight = 0x1.6cccccp+1f;      // 2.85 (0x40366666)
constexpr float kReleaseReach = 0x1.d47aep+1f;     // 3.66 (0x406A3D70)
constexpr float kAheadDistance = 0x1.333332p-1f;   // the game's 0.6 (0x3F199999)
constexpr float kBandNear = 1.0f, kBandMid = 4.0f;
constexpr float kBandFar = 0x1.f5c28ep+2f;         // 7.84 (0x40FAE147)

uint32_t team_record(ContextPointer context, uint32_t subject) {
    return MatchContext(context).team(load<int8_t>(subject + kSubjectTeam));
}

bool side_controlled(ContextPointer context, uint32_t subject) {
    const uint32_t match = load<uint32_t>(context.address + kContextMatch);
    const int32_t team = load<int8_t>(subject + kSubjectTeam);
    const uint32_t entry = match + kMatchSides + kMatchSideBytes * static_cast<uint32_t>(team);
    return load<int8_t>(entry + kMatchSideControlled) != 0;
}

float random() { return call_game<float>(kRandomAbs); }

// 0 for the upper third of a roll (or NaN), 1 for the middle, 2 for the lower.
int32_t random_third() {
    const float roll = random();
    if (!(0x1.554c98p-1f > roll)) return 0;   // 0.6666 (0x3F2AA64C)
    if (!(0x1.554c98p-2f > roll)) return 1;   // 0.3333 (0x3EAAA64C)
    return 2;
}

void read_event(ContextPointer context, uint32_t state, int32_t sequence) {
    store<int32_t>(state + kStateEvent, sequence);
    const PushedWords pushed{state + kStateTargetZ};
    call_game<void>(kEventGetXyz, load<uint32_t>(context.address + kContextWorld), load<uint32_t>(state + kStateEvent),
                    state + kStateTargetX, state + kStateTargetY);
}

// The row of the guess: random, but with three or more shots counted the most frequent side (the integer share of
// each count, compared in the game's order) replaces it when its share is above one half, with a probability of
// 0.8 after more than four shots and 0.5 before.
int32_t guess_row(uint32_t history) {
    int32_t row = random_third();
    if (!(load<uint8_t>(history + 3) >= 3)) return row;
    const int32_t total = load<uint8_t>(history + 3);
    const float right = static_cast<float>(game_div(load<uint8_t>(history + 0), total));
    const float centre = static_cast<float>(game_div(load<uint8_t>(history + 1), total));
    const float left = static_cast<float>(game_div(load<uint8_t>(history + 2), total));
    int32_t likely = 0;
    float share = right;
    if (centre > right) {
        likely = 1;
        share = centre;
    } else if (left > centre) {
        likely = 2;
        share = left;
    }
    if (!(share > 0.5f)) return row;
    const float roll = random();
    if (load<uint8_t>(history + 3) > 4) {
        if (0x1.999998p-1f > roll) row = likely;   // the game's 0.8 (0x3F4CCCCC)
    } else {
        if (0.5f > roll) row = likely;
    }
    return row;
}

// Whether the difficulty lets the keeper read the shot: always at level 3, with probability 0.5 at level 2 and
// 0.34 at level 1, never at level 0.
bool reads_shot(ContextPointer context) {
    const uint32_t level = load<uint8_t>(load<uint32_t>(context.address + kContextMatch) + kMatchLevel);
    const float roll = random();
    if (level >= 3) return true;
    if (level == 2 && roll > 0.5f) return true;
    return level == 1 && roll > 0x1.51eb84p-1f;   // the game's 0.66 (0x3F28F5C2)
}

void set_dive(uint32_t state, float z, float y) {
    store<float>(state + kStateTargetZ, z);
    store<float>(state + kStateTargetY, y);
}

// The dive point for the cell, or the commitment to the shot when the shot is where the cell reaches.
void place_dive(uint32_t state, uint8_t cell, float side, float lateral, float height) {
    const float nearDive = side * kNearDive;
    const float farDive = side * kFarDive;
    const auto commit = [&] { store<uint8_t>(state + kStateCommitted, 1); };
    switch (cell) {
        case 0:
            if (!(std::fabs(lateral) > kCentreWide)) return commit();
            store<float>(state + kStateTargetZ, load<float>(state + kStateTargetZ) > 0.0f ? kCentreDive : -kCentreDive);
            return;
        case 8:
            if (-kReadWide > lateral && height > kHighCut) return commit();
            return set_dive(state, -nearDive, kHighDiveHeight);
        case 7:
            if (-kReadWide > lateral && !(height > kMidHigh) && height > kMidLow) return commit();
            return set_dive(state, -farDive, kMidDiveHeight);
        case 6:
            if (-kReadWide > lateral && !(height > kLowCut)) return commit();
            return set_dive(state, -nearDive, kLowDiveHeight);
        case 4:
            if (lateral > kReadWide && !(height > kLowCut)) return commit();
            return set_dive(state, nearDive, kLowDiveHeight);
        case 3:
            if (lateral > kReadWide && !(height > kMidHigh) && height > kMidLow) return commit();
            return set_dive(state, farDive, kMidDiveHeight);
        case 2:
            if (lateral > kReadWide && height > kHighCut) return commit();
            return set_dive(state, nearDive, kHighDiveHeight);
        default: return;
    }
}

void decide(uint32_t state, uint32_t subject, uint32_t player, uint32_t cell, ContextPointer context,
            const GuestFrame& frame) {
    if (side_controlled(context, subject)) call_game<void>(kPoseCellStore, state, cell);
    const auto world = [&] { return load<uint32_t>(context.address + kContextWorld); };
    if (load<int32_t>(world() + kWorldNoShot) == -2 && load<int32_t>(world() + kWorldShotEvent) < 0) return;

    const uint32_t history = kShotHistory + 4 * static_cast<uint32_t>(load<int8_t>(subject + kSubjectTeamSlot));
    store<uint8_t>(state + kStatePhase, static_cast<uint8_t>(load<int8_t>(state + kStatePhase) + 1));
    store<uint8_t>(state + kStateCommitted, 0);
    int32_t event = load<int32_t>(world() + kWorldShotEvent);
    if (event < 0 || (load<int32_t>(world() + kWorldAltEvent) > 0 && load<int32_t>(world() + kWorldAltEvent) < event)) {
        event = load<int32_t>(world() + kWorldAltEvent);
    }
    const float side = load<float>(team_record(context, subject) + kTeamSide);
    const uint32_t sample =
        world() + kWorldSamples + multiply_32(kWorldSampleBytes, static_cast<uint32_t>(event) & kWorldSampleMask);
    const float lateral = load<float>(sample + kSampleZ) * side;
    const float height = load<float>(sample + kSampleY);
    store<uint8_t>(history + 3, static_cast<uint8_t>(load<int8_t>(history + 3) + 1));
    const uint32_t counter = -kHistoryWide > lateral ? 2 : lateral > kHistoryWide ? 0 : 1;
    store<uint8_t>(history + counter, static_cast<uint8_t>(load<int8_t>(history + counter) + 1));
    read_event(context, state, event - 2);

    bool committed = false;
    if (!side_controlled(context, subject)) {
        const int32_t row = guess_row(history);
        const int32_t column = random_third();
        store<int8_t>(cell, load<int8_t>(kGuessCells + static_cast<uint32_t>(3 * row + column)));
        if (reads_shot(context)) {
            const uint8_t guess = load<uint8_t>(cell);
            if (lateral > kReadWide) {
                if (guess >= 2 && !(guess > 4)) store<uint8_t>(state + kStateCommitted, 1);
            } else if (-kReadWide > lateral) {
                if (guess >= 6 && !(guess > 8)) store<uint8_t>(state + kStateCommitted, 1);
            }
            committed = load<int8_t>(state + kStateCommitted) != 0;
        }
    }
    if (!committed) place_dive(state, load<uint8_t>(cell), side, lateral, height);

    store<uint8_t>(state + kStateStarted, 1);
    store<uint32_t>(state + kStateActive, 1);
    store<uint8_t>(state + kStateStance, 2);
    if (load<int8_t>(state + kStateCommitted) != 0 && load<int8_t>(cell) == 0 && kStandHeight > height) {
        store<uint8_t>(state + kStateStance, 1);
    } else if (load<uint8_t>(state + kStateCommitted) == 1) {
        read_event(context, state, event - 3);
    }

    call_game<void>(kSetTargetPos, player, 4u, load<uint32_t>(player + kPlayerTargetWord),
                    load<float>(state + kStateTargetX), load<float>(state + kStateTargetZ));
    call_game<void>(kStoreSpeedLevel, state);
    const uint32_t aheadX = frame[8], aheadZ = frame[12];
    call_game<void>(kOffsetByAngle, state, aheadX, aheadZ, load<float>(subject + kSubjectX),
                    load<float>(subject + kSubjectZ), kAheadDistance);
    const float dx = load<float>(aheadX) - load<float>(state + kStateTargetX);
    const float dz = load<float>(aheadZ) - load<float>(state + kStateTargetZ);
    const float distance = gfx::vector_unit::planar_length_squared(dx, dz);
    uint8_t band;
    if (load<int8_t>(state + kStateCommitted) != 0) {
        band = kBandNear > distance ? 0 : (kBandMid > distance || kBandFar > distance) ? 2 : 3;
    } else {
        band = kBandNear > distance ? 0 : kBandMid > distance ? 1 : kBandFar > distance ? 2 : 3;
    }
    store<uint8_t>(state + kStateBand, band);
    if (load<uint8_t>(state + kStateCommitted) == 1 && height > kOverHeight) store<uint8_t>(state + kStateCommitted, 0);
}

void wait_for_event(uint32_t state, uint32_t subject, uint32_t player, ContextPointer context) {
    const uint32_t world = load<uint32_t>(context.address + kContextWorld);
    if (load<uint8_t>(player + kPlayerMode) != 20 && load<int16_t>(subject + kSubjectAction) != kActionReleases &&
        !(load<int32_t>(world + kWorldClock) >= load<int32_t>(state + kStateEvent))) {
        return;
    }
    store<uint8_t>(state + kStateStance, 0);
    store<uint32_t>(state + kStateActive, 0);
    store<float>(state + kStateScale, 1.0f);
    store<uint8_t>(state + kStatePhase, static_cast<uint8_t>(load<int8_t>(state + kStatePhase) + 1));
}

void release(uint32_t state, uint32_t subject, uint32_t player, ContextPointer context) {
    constexpr uint32_t kSlotAfterRelease = 8;
    constexpr uint16_t kControlledHalf = 360;
    if (load<uint8_t>(player + kPlayerMode) == 1) {
        store<uint8_t>(state + kStatePhase, static_cast<uint8_t>(load<int8_t>(state + kStatePhase) + 1));
        call_game<void>(kClearState, state);
        if (load<int8_t>(load<uint32_t>(context.address + kContextWorld) + kWorldMode) != 2) return;
        store<uint32_t>(state + kStateWord36, 1);
        store<uint16_t>(state + kStateHalf120, side_controlled(context, subject) ? kControlledHalf : 0);
        call_game<void>(kSetActionSlot, state, kSlotAfterRelease);
        store<uint8_t>(state + kStateFlag, 1);
        return;
    }
    const int16_t subScene = load<int16_t>(load<uint32_t>(context.address + kContextState) + kStateSubScene);
    store<uint8_t>(state + kStateRelease, subScene == kSubSceneA || subScene == kSubSceneB ? 0 : 2);
    const bool reaching =
        load<uint8_t>(player + kPlayerGate) == 75 && load<float>(player + kPlayerReach) > kReleaseReach;
    const uint32_t value =
        reaching ? load<uint32_t>(player + kPlayerTargetWord) : load<uint32_t>(subject + kSubjectTargetWord);
    call_game<void>(kSetTargetPos, player, 1u, value, load<float>(subject + kSubjectX),
                    load<float>(subject + kSubjectZ));
}

}  // namespace

void keeper_shot_guess_step(uint32_t state, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 72;   // r8..r13, fr12..fr15, pr, macl and 24 bytes of locals
    constexpr uint8_t kCodeTargetSet = 7;
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    const uint32_t subject = load<uint32_t>(state + kStateSubject);
    const uint32_t player = load<uint32_t>(state + kStatePlayer);
    if (load<uint8_t>(state + kStateCode) != kCodeTargetSet) {
        const uint32_t team = team_record(context, subject);
        store<uint8_t>(state + kStateCode, kCodeTargetSet);
        call_game<void>(kSetTargetPos, player, 4u, static_cast<uint32_t>(load<uint16_t>(team + kTeamTargetValue)),
                        load<float>(team + kTeamDirection) * kTargetDepth, 0.0f);
    }
    const uint32_t cell = frame[0];   // s8, also written by pose_cell_store
    store<uint8_t>(cell, 0);
    switch (load<uint8_t>(state + kStatePhase)) {
        case 0: decide(state, subject, player, cell, context, frame); break;
        case 1: wait_for_event(state, subject, player, context); break;
        case 2: release(state, subject, player, context); break;
        default: break;
    }
    store<uint8_t>(player + kPlayerAiCode, 7);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C09FFDE, ai_keeper_shot_guess_step, game::player::keeper_shot_guess_step)
