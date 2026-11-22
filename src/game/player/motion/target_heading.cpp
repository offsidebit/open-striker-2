// The heading a motion record turns toward in player_update_movement (the alternative to player_apply_turn_rate).
// The record (action byte +0xCC, see motion/facing_point.cpp) keeps its heading at +96, a hold flag at +94, a timer
// at +100 and a state byte at +176. While the timer is below the state's limit the action step runs and the record
// keeps its heading; after that the heading follows the aim record (the context's +24: heading +60, mode +8, and
// through its first word the index of the followed player at +792), unless the goal mouth is off screen or, in
// states 5..7, the followed player has one of a few object ids - then the current heading is held. In state 7 a
// hold is dropped again when the aim is closer to the followed player's AI heading than the held heading is.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kStateLimit = 0x0C0BA23E;         // camera_state_limit(record) -> timer limit
constexpr uint32_t kActionStep = 0x0C0BA2A4;         // player_action_step(record, limit)
constexpr uint32_t kGoalMouthOffScreen = 0x0C07A4B4; // camera_goal_mouth_off_screen(record) -> non-zero

constexpr uint32_t kContextAim = 24;          // word: the aim record
constexpr uint32_t kContextPlayers = 196;     // player record per player index
constexpr uint32_t kAimMode = 8;              // u8: 1 turns state 1 to the left
constexpr uint32_t kAimHeading = 60;          // s16
constexpr uint32_t kAimFollowRecord = 0;      // word: record whose word +792 is the followed player's index
constexpr uint32_t kFollowIndex = 792;

constexpr uint32_t kPlayerObjectId = 68;      // u16
constexpr uint32_t kPlayerAi = 3328;          // word: AI record, s16 heading at +244
constexpr uint32_t kAiHeading = 244;

constexpr uint32_t kRecordHold = 94;          // s8 / byte
constexpr uint32_t kRecordHeading = 96;       // word; its low half is the heading
constexpr uint32_t kRecordTimer = 100;        // s16
constexpr uint32_t kRecordState = 176;        // u8

constexpr uint32_t kHalfTurn = 32768;
constexpr int32_t kNoLimit = -1;
constexpr int32_t kState1Left = -64, kState1Right = 64;

bool followed_id_holds(uint32_t id) {
    return id == 435 || id == 434 || id == 444 || id == 445 || id == 420 || id == 421;
}

uint32_t followed_player(uint32_t ctx) {
    const uint32_t follow = load<uint32_t>(load<uint32_t>(ctx + kContextAim) + kAimFollowRecord);
    return load<uint32_t>(ctx + kContextPlayers + 4 * load<uint32_t>(follow + kFollowIndex));
}

uint32_t absolute_u16(int16_t value) {
    return static_cast<uint16_t>(value >= 0 ? value : -static_cast<int32_t>(value));
}

}  // namespace

// motion_target_heading @0C078EB4.
int32_t motion_target_heading(uint32_t record, ContextPointer context) {
    const uint32_t ctx = context.address;
    GuestFrame frame(20);   // four saved registers and the return address
    const uint8_t state = load<uint8_t>(record + kRecordState);

    int32_t limit = kNoLimit;
    if (state == 5 || state == 7 || state == 6 || state == 8 || state == 4) {
        limit = 0;
    } else if (state == 10 || state == 16) {
        limit = call_game<int32_t>(kStateLimit, record);
    }
    if (limit < 0) {
        if (state != 1) return 0;
        return load<uint8_t>(load<uint32_t>(ctx + kContextAim) + kAimMode) == 1 ? kState1Left : kState1Right;
    }
    if (!(load<int16_t>(record + kRecordTimer) >= limit)) {
        call_game<void>(kActionStep, record, limit);
        return load<int32_t>(record + kRecordHeading);
    }

    uint32_t aim = static_cast<uint16_t>(load<int16_t>(load<uint32_t>(ctx + kContextAim) + kAimHeading) + kHalfTurn);
    if (state == 10 || state == 16) aim = load<uint32_t>(record + kRecordHeading);

    // Off screen: hold. States 5..7: hold for the listed ids, else follow and clear the flag. Other states follow
    // and leave the flag as it is.
    uint32_t heading = aim;
    const bool offScreen = call_game<int32_t>(kGoalMouthOffScreen, record) != 0;
    if (!offScreen && !(state == 5 || state == 7 || state == 6)) {
        store<uint32_t>(record + kRecordHeading, aim);
    } else if (offScreen || followed_id_holds(load<uint16_t>(followed_player(ctx) + kPlayerObjectId))) {
        heading = load<uint32_t>(record + kRecordHeading);
        store<uint8_t>(record + kRecordHold, 1);
    } else {
        store<uint32_t>(record + kRecordHeading, aim);
        store<uint8_t>(record + kRecordHold, 0);
    }

    if (load<int8_t>(record + kRecordHold) == 0 || state != 7) return static_cast<int32_t>(heading);
    const uint32_t ai = load<uint32_t>(followed_player(ctx) + kPlayerAi);
    const int16_t heldOff =
        static_cast<int16_t>(load<int16_t>(record + kRecordHeading) - load<int16_t>(ai + kAiHeading));
    const int16_t aimOff = static_cast<int16_t>(aim - static_cast<uint32_t>(load<int16_t>(ai + kAiHeading)));
    if (static_cast<int32_t>(absolute_u16(heldOff)) > static_cast<int32_t>(absolute_u16(aimOff))) {
        store<uint8_t>(record + kRecordHold, 0);
        store<uint32_t>(record + kRecordHeading, aim);
    }
    return static_cast<int32_t>(heading);
}

// The record's heading (+96) during its timed actions (the timer +100 still below `limit`). In state 10 the action
// byte (+204) gives a target heading and a start heading: the active player's word +44 for actions 7, 23..26, 28,
// 30 and 31; fixed eighth-turn headings for actions 1 and 9 (mirrored for the team with byte +14 non-zero, action 1's
// pair chosen by the team's option kind 37), started from the record's word +200; any other action starts from the
// aim record's heading (+60) towards 0. Then, by the sub-state byte +205 (binary angles, 65536 per turn):
//   * action 4 with the timer running: the heading sweeps by 33023 (team 0) or 24576 per `limit` ticks, its sense
//     set by the team and whether the sub-state is 2;
//   * 3 / 4: the heading is (state limit - timer) or (timer - state limit), times 16384, divided by `limit`;
//   * 5 / 6: a fixed heading, 47104 for team 0 or 18432;
//   * 7 / 8: the heading sub_0c0ba760 gives;
//   * otherwise the heading approaches the target by a step of (target - start) / limit.
void player_action_step(uint32_t record, int32_t limit, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 12;  // two saved registers and the return address
    constexpr uint32_t kRecordAction = 204, kRecordSubState = 205;  // u8
    constexpr uint32_t kRecordStart = 200;                          // word
    constexpr uint8_t kStateTimed = 10;
    constexpr uint8_t kActionSweep = 4;
    constexpr uint32_t kCtxState = 8, kStateActive = 176;
    constexpr uint32_t kCtxOptions = 12, kOptionsTeams = 36, kTeamEntrySize = 36, kEntryKind = 8;
    constexpr int8_t kKindWide = 37;
    constexpr uint32_t kPlayerTeam = 14;   // s8: 0 or 1
    constexpr uint32_t kPlayerHeading = 44;
    constexpr uint32_t kSweepTeam0 = 33023, kSweepTeam1 = 24576;
    constexpr uint32_t kFixedTeam0 = 47104, kFixedTeam1 = 18432;
    constexpr uint32_t kSubStateReversed = 2;
    constexpr uint32_t kTimerScaleShift = 14;
    constexpr uint32_t kFollowHeading = 0x0C0BA760;  // player_queue_angle(record) -> heading
    constexpr uint32_t kApproachAngle = 0x0C07A474;  // math_approach_angle16(current, target, step)
    const GuestFrame frame(kFrameBytes);
    auto active_player = [&] {
        const uint32_t state = load<uint32_t>(context.address + kCtxState);
        return load<uint32_t>(context.address + kContextPlayers + 4 * load<uint32_t>(state + kStateActive));
    };
    auto team_zero = [](uint32_t player) { return load<int8_t>(player + kPlayerTeam) == 0; };

    uint32_t target = 0;
    uint32_t start = 0;
    if (load<uint8_t>(record + kRecordState) == kStateTimed) {
        const uint32_t player = active_player();
        switch (load<uint8_t>(record + kRecordAction)) {
            case 24: case 25: case 7: case 30: case 31: case 23: case 26: case 28:
                target = load<uint32_t>(player + kPlayerHeading);
                break;
            case 1: {
                const int32_t team = load<int8_t>(player + kPlayerTeam);
                const uint32_t entry = load<uint32_t>(context.address + kCtxOptions) + kOptionsTeams +
                                       static_cast<uint32_t>(team * static_cast<int32_t>(kTeamEntrySize));
                if (load<int8_t>(entry + kEntryKind) == kKindWide) {
                    target = team_zero(player) ? 12288 : 53248;
                } else {
                    target = team_zero(player) ? 8192 : 57344;
                }
                start = load<uint32_t>(record + kRecordStart);
                break;
            }
            case 9:
                target = team_zero(player) ? 16384 : 49152;
                start = load<uint32_t>(record + kRecordStart);
                break;
            default:
                start = load<uint16_t>(load<uint32_t>(context.address + kContextAim) + kAimHeading);
                break;
        }
    }

    if (load<int16_t>(record + kRecordTimer) > 0 && load<uint8_t>(record + kRecordAction) == kActionSweep) {
        const uint32_t player = active_player();
        const int32_t sweep = static_cast<int32_t>(team_zero(player) ? kSweepTeam0 : kSweepTeam1);
        const int32_t step = game_div(sweep, limit);
        const bool forward = load<uint8_t>(record + kRecordSubState) == kSubStateReversed ? team_zero(player)
                                                                                           : !team_zero(player);
        const uint32_t heading = load<uint32_t>(record + kRecordHeading);
        store<uint32_t>(record + kRecordHeading, forward ? heading + static_cast<uint32_t>(step)
                                                         : heading - static_cast<uint32_t>(step));
        return;
    }
    const uint8_t subState = load<uint8_t>(record + kRecordSubState);
    if (subState == 3 || subState == 4) {
        const uint32_t stateLimit = call_game<uint32_t>(kStateLimit, record);
        const uint32_t timer = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(record + kRecordTimer)));
        const uint32_t span = subState == 3 ? stateLimit - timer : timer - stateLimit;
        store<int32_t>(record + kRecordHeading, game_div(static_cast<int32_t>(span << kTimerScaleShift), limit));
        return;
    }
    if (subState == 5 || subState == 6) {
        store<uint32_t>(record + kRecordHeading, team_zero(active_player()) ? kFixedTeam0 : kFixedTeam1);
        return;
    }
    if (subState == 7 || subState == 8) {
        store<uint32_t>(record + kRecordHeading, call_game<uint32_t>(kFollowHeading, record) & 0xFFFF);
        return;
    }
    const int32_t step = game_div(static_cast<int16_t>(target - start), limit);
    const uint32_t magnitude =
        static_cast<uint16_t>(step >= 0 ? static_cast<uint32_t>(step) : 0u - static_cast<uint32_t>(step));
    store<uint32_t>(record + kRecordHeading,
                    call_game<uint32_t>(kApproachAngle, load<uint32_t>(record + kRecordHeading), target, magnitude));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C078EB4, motion_target_heading, game::player::motion_target_heading)
VS2_GAME_FUNCTION(0x0C0BA2A4, player_action_step, game::player::player_action_step)
