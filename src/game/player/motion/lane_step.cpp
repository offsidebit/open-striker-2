// The slot-12 step of a player's state record. Until a world reset the player holds a line across the pitch (x from
// the team's +76 times 51.2) and moves between five lanes (z = lane * 0.8, lane -2..2): on a side whose options
// byte is set the lane follows the side's action code (ai_slot_action_code) through a hysteresis counter, otherwise
// three opening steps pick a lane at random. A world reset switches the record to its event phases: the situation
// code, the event-point follow step and, once the point is found, a move toward the event's side and a target just
// behind the point. What the line and the phases mean in the match is not established; the names describe the
// mechanics.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSlotActionCode = 0x0C0A4804;     // ai_slot_action_code(code s8) -> int (reads the context)
constexpr uint32_t kSetTargetPos = 0x0C0C869C;       // player_set_target_pos(ai, mode s8, value u16, x, z)
constexpr uint32_t kSteerToPoint = 0x0C0A408E;       // ai_steer_to_point(record, mode, value, x, z)
constexpr uint32_t kRandomAbs = 0x0C10AA1C;          // rand_float_abs() -> float in 0..1
constexpr uint32_t kClearPlayerCard = 0x0C0EAA64;    // hud_clear_player_card()
constexpr uint32_t kUpdateSituation = 0x0C09D400;    // ai_update_situation_code(record)
constexpr uint32_t kFollowEventPoint = 0x0C0A3230;   // ai_follow_event_point_step(record) -> nonzero when found
constexpr uint32_t kQueueLead = 0x0C071A14;          // match_queue_a_lead(world, offset, &x, &z) -> distance
constexpr uint32_t kTeamStatInc = 0x0C0E883E;        // team_stat_inc_02(player index s8)
constexpr uint32_t kClearState = 0x0C09C840;         // player_clear_state_record(record)
constexpr uint32_t kOffsetByAngle = 0x0C0A46E0;      // math_offset_point_by_angle(record, &x, &z, x, z, distance)

// Saved r8..r13, fr14, fr15 and pr, plus 20 bytes of locals (the code word and two out-pairs).
constexpr uint32_t kFrameBytes = 6 * 4 + 2 * 4 + 4 + 20;
constexpr uint32_t kOffsetX = 4, kOffsetZ = 8;       // math_offset_point_by_angle's results
constexpr uint32_t kLeadX = 12, kLeadZ = 16;         // match_queue_a_lead's results

// The state record handed in.
constexpr uint32_t kRecordPlayer = 0;     // word: the player record (position, side)
constexpr uint32_t kRecordAi = 4;         // word: the player's AI record (receives the targets)
constexpr uint32_t kRecordPointSet = 8;   // u8: set to 1 when the offset point is sent
constexpr uint32_t kRecordPointFlag = 9;  // u8: cleared then
constexpr uint32_t kRecordEventMode = 10; // s8: 0 while the lanes are held, 1 after a world reset
constexpr uint32_t kRecordPhase = 11;     // u8: 0 fresh, 2 follow, 7 placed
constexpr uint32_t kRecordMode = 14;      // u8: set to 2 when the lanes are first laid out
constexpr uint32_t kRecordWord28 = 28;    // word: cleared on a world reset
constexpr uint32_t kRecordLane = 32;      // s8: lane -2..2 (sign = side of the pitch)
constexpr uint32_t kRecordDrift = 33;     // s8: hysteresis counter of the lane changes
constexpr uint32_t kRecordLeadSeen = 60;  // s8: the queue lead past the goal line was counted
constexpr uint32_t kRecordWord84 = 84;    // word: set to 1 when the event is on the code's side
constexpr uint32_t kRecordStep = 88;      // u8: opening step counter (the code-driven lanes only test it for zero)
constexpr uint32_t kRecordSettle = 92;    // word: 1 while the move to the event side is pending
constexpr uint32_t kRecordLaidOut = 96;   // word: set to 1 with the lane layout
constexpr uint32_t kRecordWorldTag = 140; // word: the world tag the record was set up under
constexpr uint32_t kRecordPointX = 160, kRecordPointZ = 168;  // floats: the event point
constexpr uint32_t kRecordDelay = 154;    // s8: frames to wait before the offset point
constexpr uint32_t kRecordOffsetArmed = 155;  // s8: the offset point is still to be sent

// The player record (+0) and its AI record (+4).
constexpr uint32_t kPlayerSide = 14;      // s8: index into the context's teams
constexpr uint32_t kPlayerOtherSide = 15;  // s8: a second team index (the stat and the watched player use it)
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;  // floats: position
constexpr uint32_t kAiHeading = 132;      // word: the value handed to player_set_target_pos
constexpr uint32_t kAiSteerValue = 204;   // word: the value handed to ai_steer_to_point
constexpr uint32_t kAiArrived = 556;      // s8: cleared when a new target is set
constexpr uint32_t kAiStepCode = 964;     // u8: set to 7 by every step

// The match context (r14).
constexpr uint32_t kCtxWorld = 4;
constexpr uint32_t kCtxOptions = 12;
constexpr uint32_t kCtxBall = 16;
constexpr uint32_t kCtxFocus = 24;
constexpr uint32_t kCtxClock = 52;
constexpr uint32_t kCtxTeams = 76;
constexpr uint32_t kCtxPlayers = 196;

constexpr uint32_t kWorldResetFlag = 14532;  // s8: a reset is pending
constexpr uint32_t kWorldTag = 14496;        // word: changes with every reset
constexpr uint32_t kOptionsSides = 36, kOptionsSideStride = 36, kOptionsSideLaneByCode = 24;  // s8 per side
constexpr uint32_t kBallVelocityA = 68, kBallVelocityB = 72;  // floats: the ball is moving while either is > 0
constexpr uint32_t kClockPhase = 16;         // s16
constexpr uint32_t kFocusSide = 8;           // u8
constexpr uint32_t kTeamLineX = 76;          // float: the team's line, scaled by kLineScale
constexpr uint32_t kTeamCode = 48;           // s8: handed to ai_slot_action_code
constexpr uint32_t kTeamWatchedIndex = 792;  // word: a player index into the context's players
constexpr uint32_t kPlayerState = 68;        // u16

constexpr uint32_t kSideTimers = 0x0C25B74C; // s16 per side

constexpr float kLineScale = 0x1.999998p+5f;   // 51.2 (0x424CCCCC)
constexpr float kLaneWidth = 0x1.999998p-1f;   // 0.8 (0x3F4CCCCC)
constexpr float kOuterLane = 0x1.999998p+0f;   // 1.6 (0x3FCCCCCC)
constexpr float kRandomLeft = 0.7f;            // 0x3F333333
constexpr float kRandomRight = 0x1.333332p-2f; // 0.3 (0x3E999999)
constexpr float kRandomFlip = 0.5f;
constexpr float kHalfLength = 52.5f;
constexpr float kFarCode = 10.0f;
constexpr float kNearEvent = 1.5f;
constexpr float kOffsetDistance = -0x1.333332p-1f;  // -0.6 (0xBF199999)

constexpr int8_t kPhaseFresh = 0, kPhaseFollow = 2, kPhasePlaced = 7;
constexpr int8_t kMaxLane = 2, kDriftLimit = 30;
constexpr int8_t kTargetMode = 4, kSteerMode = 1;
constexpr int16_t kClockPhaseStopped = 7;
constexpr uint16_t kWatchedState = 454;      // that player's state
constexpr int8_t kResetDelay = 25, kEventDelay = 10;
constexpr int16_t kSideTimerStart = 20;

int8_t lane(uint32_t record) { return load<int8_t>(record + kRecordLane); }
int8_t drift(uint32_t record) { return load<int8_t>(record + kRecordDrift); }
void set_lane(uint32_t record, int32_t value) { store<int8_t>(record + kRecordLane, static_cast<int8_t>(value)); }
void set_drift(uint32_t record, int32_t value) { store<int8_t>(record + kRecordDrift, static_cast<int8_t>(value)); }

uint32_t team_of(ContextPointer context, int32_t side) {
    return load<uint32_t>(context.address + kCtxTeams + 4 * side);
}

// Sends the player to its lane on the team's line.
void target_lane(ContextPointer context, uint32_t player, uint32_t ai, uint32_t record) {
    const float x = load<float>(team_of(context, load<int8_t>(player + kPlayerSide)) + kTeamLineX) * kLineScale;
    const float z = static_cast<float>(lane(record)) * kLaneWidth;
    call_game<void>(kSetTargetPos, ai, int32_t{kTargetMode}, load<uint32_t>(ai + kAiHeading), x, z);
}

void steer_to_player(uint32_t record, uint32_t player, uint32_t ai) {
    call_game<void>(kSteerToPoint, record, int32_t{kSteerMode}, load<uint32_t>(ai + kAiSteerValue),
                    load<float>(player + kPlayerX), load<float>(player + kPlayerZ));
}

// The ball is at rest (neither velocity term positive) while the clock is in its stopped phase.
bool ball_waiting(ContextPointer context) {
    const uint32_t ball = load<uint32_t>(context.address + kCtxBall);
    if (load<float>(ball + kBallVelocityA) > 0.0f) return false;
    if (load<float>(ball + kBallVelocityB) > 0.0f) return false;
    return load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockPhase) == kClockPhaseStopped;
}

// Lays the lanes out once: the lane from the player's distance from the centre line (|z| under 0.8, 1.6, beyond),
// signed by its side of the pitch.
void lay_out_lane(uint32_t record, uint32_t player) {
    const float distance = std::fabs(load<float>(player + kPlayerZ));
    if (kLaneWidth > distance)
        set_lane(record, 0);
    else if (kOuterLane > distance)
        set_lane(record, 1);
    else
        set_lane(record, kMaxLane);
    if (0.0f > load<float>(player + kPlayerZ)) set_lane(record, -lane(record));
    store<uint8_t>(record + kRecordMode, 2);
    store<uint32_t>(record + kRecordLaidOut, 1);
}

// Moves the lane one step toward the side the action code asks for once the drift counter passes 30 (or at once
// for a code of 2). Returns whether the lane step fired.
bool drift_lane(uint32_t record, int32_t code) {
    if (code > 0) {
        set_drift(record, drift(record) + 1);
        if (drift(record) > kDriftLimit || code > 1) {
            set_drift(record, 0);
            if (lane(record) < kMaxLane) set_lane(record, lane(record) + 1);
            return true;
        }
    } else if (code < 0) {
        set_drift(record, drift(record) - 1);
        if (drift(record) < -kDriftLimit || code < -1) {
            set_drift(record, 0);
            if (lane(record) > -kMaxLane) set_lane(record, lane(record) - 1);
            return true;
        }
    }
    return false;
}

// The lanes on a side whose options byte is set: the side's action code drives them.
void step_by_code(ContextPointer context, uint32_t record, uint32_t player, uint32_t ai) {
    const uint32_t team = team_of(context, load<int8_t>(player + kPlayerSide));
    // The lanes move against the code's sign (the original negates it, wrapping).
    const uint32_t raw = call_game<uint32_t>(kSlotActionCode, int32_t{load<int8_t>(team + kTeamCode)});
    const int32_t code = static_cast<int32_t>(0u - raw);
    if (load<int8_t>(record + kRecordStep) == 0) {
        if (drift_lane(record, code)) target_lane(context, player, ai, record);
        if (ball_waiting(context)) return;
        set_drift(record, 0);
        store<uint8_t>(record + kRecordStep, load<uint8_t>(record + kRecordStep) + 1);
        return;
    }
    // Later frames steer and only bias the counter toward the code's side.
    steer_to_player(record, player, ai);
    if (code > 0) {
        if (drift(record) < 0) set_drift(record, 0);
        set_drift(record, drift(record) + 1);
    } else if (code < 0) {
        if (drift(record) > 0) set_drift(record, 0);
        set_drift(record, drift(record) - 1);
    }
}

// The lanes on a side without the options byte: three opening steps (a random lane move, a steer unless the ball
// waits, a random drift preset), then nothing.
void step_opening(ContextPointer context, uint32_t record, uint32_t player, uint32_t ai) {
    switch (load<uint8_t>(record + kRecordStep)) {
        case 0: {
            const float roll = call_game<float>(kRandomAbs);
            bool moved = false;
            if (roll > kRandomLeft) {
                set_lane(record, lane(record) - 1);
                moved = true;
            } else if (kRandomRight > roll) {
                set_lane(record, lane(record) + 1);
                moved = true;
            }
            if (moved) target_lane(context, player, ai, record);
            break;
        }
        case 1:
            if (!ball_waiting(context)) steer_to_player(record, player, ai);
            break;
        case 2:
            if (call_game<float>(kRandomAbs) > kRandomFlip) {
                if (lane(record) < 0)
                    set_drift(record, kDriftLimit);
                else if (lane(record) > 0)
                    set_drift(record, -kDriftLimit);
            }
            break;
        default: return;
    }
    store<uint8_t>(record + kRecordStep, load<uint8_t>(record + kRecordStep) + 1);
}

// A world reset switches the record to event mode: the new world tag, phase 0, and the player cards cleared. When
// the focus is on another side and the player the other team's +792 names is in state 454, the offset point waits
// 25 frames.
void enter_event_mode_on_reset(ContextPointer context, uint32_t record, uint32_t player) {
    if (load<int8_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldResetFlag) == 0) return;
    store<uint32_t>(record + kRecordWorldTag, load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldTag));
    store<uint32_t>(record + kRecordWord28, 0);
    store<uint8_t>(record + kRecordEventMode, 1);
    store<uint8_t>(record + kRecordPhase, kPhaseFresh);
    store<uint8_t>(record + kRecordStep, 0);
    call_game<void>(kClearPlayerCard);
    const int32_t focusSide = load<uint8_t>(load<uint32_t>(context.address + kCtxFocus) + kFocusSide);
    if (focusSide == load<int8_t>(player + kPlayerSide)) return;
    const uint32_t team = team_of(context, load<int8_t>(player + kPlayerOtherSide));
    const uint32_t index = load<uint32_t>(team + kTeamWatchedIndex);
    const uint32_t other = load<uint32_t>(context.address + kCtxPlayers + 4 * index);
    if (load<uint16_t>(other + kPlayerState) == kWatchedState) store<uint8_t>(record + kRecordDelay, kResetDelay);
}

// The follow phase found the event point: counts a queue lead past the goal line once per side (team stat +2 and a
// 20-frame side timer), then sends the player toward the event's side and places the record (phase 7).
void place_at_event(ContextPointer context, const GuestFrame& frame, uint32_t record, uint32_t player, uint32_t ai) {
    const int32_t counter = drift(record);
    if (load<int8_t>(record + kRecordLeadSeen) == 0 &&
        load<int16_t>(kSideTimers + 2 * load<int8_t>(player + kPlayerSide)) == 0) {
        const int32_t distance = call_game<int32_t>(kQueueLead, load<uint32_t>(context.address + kCtxWorld), int32_t{0},
                                                    frame[kLeadX], frame[kLeadZ]);
        if (distance > 0 && std::fabs(load<float>(frame[kLeadX])) > kHalfLength) {
            call_game<void>(kTeamStatInc, int32_t{load<int8_t>(player + kPlayerOtherSide)});
            store<uint8_t>(record + kRecordLeadSeen, 1);
            store<int16_t>(kSideTimers + 2 * load<int8_t>(player + kPlayerSide), kSideTimerStart);
        }
    }
    // +1 when the event lies on the side the drift counter points to, -1 otherwise (zero counts as the far side
    // when the event is ahead and as this side when it is behind, as the original's two tests give).
    const float dz = load<float>(record + kRecordPointZ) - load<float>(player + kPlayerZ);
    int32_t direction;
    if (dz > 0.0f)
        direction = counter > 0 ? 1 : -1;
    else
        direction = counter >= 0 ? -1 : 1;

    if (std::fabs(static_cast<float>(counter)) > kFarCode) {
        if (direction > 0) {
            store<uint8_t>(record + kRecordDelay, 0);
            store<uint32_t>(record + kRecordWord84, 1);
        } else {
            const int32_t delay = load<int8_t>(record + kRecordDelay) + kEventDelay;
            store<int8_t>(record + kRecordDelay, static_cast<int8_t>(delay));
            store<uint32_t>(record + kRecordSettle, 1);
            const float sign = static_cast<float>(counter > 0 ? 1 : -1);
            const float z = kLaneWidth * sign + load<float>(player + kPlayerZ);
            call_game<void>(kSetTargetPos, ai, int32_t{kTargetMode}, load<uint32_t>(ai + kAiHeading),
                            load<float>(player + kPlayerX), z);
            store<uint8_t>(ai + kAiArrived, 0);
        }
    } else if (kNearEvent > std::fabs(dz)) {
        store<uint8_t>(record + kRecordDelay, 0);
    }
    store<uint8_t>(record + kRecordOffsetArmed, 1);
    store<uint8_t>(record + kRecordPhase, kPhasePlaced);
}

// Once placed: waits for the pending move (until the AI record reports arrival), then the delay, then sends the
// player 0.6 behind the event point along its heading. A changed world tag drops the record.
void step_placed(const GuestFrame& frame, ContextPointer context, uint32_t record, uint32_t ai) {
    if (load<uint32_t>(record + kRecordSettle) != 0) {
        if (load<int8_t>(ai + kAiArrived) != 0) store<uint32_t>(record + kRecordSettle, 0);
    } else if (load<int8_t>(record + kRecordDelay) != 0) {
        store<int8_t>(record + kRecordDelay, static_cast<int8_t>(load<int8_t>(record + kRecordDelay) - 1));
    } else if (load<int8_t>(record + kRecordOffsetArmed) != 0) {
        call_game<void>(kOffsetByAngle, record, frame[kOffsetX], frame[kOffsetZ], load<float>(record + kRecordPointX),
                        load<float>(record + kRecordPointZ), kOffsetDistance);
        call_game<void>(kSetTargetPos, ai, int32_t{kTargetMode}, load<uint32_t>(ai + kAiHeading),
                        load<float>(frame[kOffsetX]), load<float>(frame[kOffsetZ]));
        // The armed flag is never cleared here: the point is sent again every frame until the record is dropped.
        store<uint8_t>(record + kRecordPointSet, 1);
        store<uint8_t>(record + kRecordPointFlag, 0);
    }
    if (load<uint32_t>(record + kRecordWorldTag) !=
        load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldTag)) {
        call_game<void>(kClearState, record);
    }
}

}  // namespace

// ai_slot12_step @0C0A0716 (dispatcher entry 12; the dispatcher ignores the result). In lane mode: lays the lanes
// out on the first frame, runs the code-driven or the opening lane steps and watches for a world reset, which
// switches to event mode in the same frame. In event mode: advances the phases (fresh -> situation code, follow ->
// event point, placed -> offset point). Always marks the AI record's step code 7.
void slot12_step(uint32_t record, ContextPointer context) {
    const uint32_t player = load<uint32_t>(record + kRecordPlayer);
    const uint32_t ai = load<uint32_t>(record + kRecordAi);
    const GuestFrame frame(kFrameBytes);

    if (load<int8_t>(record + kRecordEventMode) == 0) {
        if (load<uint8_t>(record + kRecordPhase) != kPhasePlaced) {
            store<uint8_t>(record + kRecordPhase, kPhasePlaced);
            lay_out_lane(record, player);
        }
        const uint32_t options = load<uint32_t>(context.address + kCtxOptions);
        const int32_t side = load<int8_t>(player + kPlayerSide);
        if (load<int8_t>(options + kOptionsSides + kOptionsSideStride * side + kOptionsSideLaneByCode) != 0) {
            step_by_code(context, record, player, ai);
        } else {
            step_opening(context, record, player, ai);
        }
        enter_event_mode_on_reset(context, record, player);
    }

    if (load<int8_t>(record + kRecordEventMode) != 0) {
        if (load<uint8_t>(record + kRecordPhase) != kPhasePlaced) {
            if (load<int8_t>(record + kRecordPhase) == kPhaseFresh) call_game<void>(kUpdateSituation, record);
            if (load<uint8_t>(record + kRecordPhase) == kPhaseFollow) {
                if (call_game<int32_t>(kFollowEventPoint, record) != 0) {
                    place_at_event(context, frame, record, player, ai);
                } else {
                    call_game<void>(kClearState, record);
                }
            } else if (load<int8_t>(record + kRecordPhase) != kPhaseFresh) {
                call_game<void>(kClearState, record);
            }
        }
        if (load<uint8_t>(record + kRecordPhase) == kPhasePlaced) step_placed(frame, context, record, ai);
    }
    store<uint8_t>(ai + kAiStepCode, 7);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A0716, ai_slot12_step, game::player::slot12_step)
