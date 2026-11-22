// Slot steps of a player's state record that chase or follow the ball (entries of the slot-step dispatcher,
// player_dispatch_action). Each takes the state record; what the slots mean in the match is not established, the
// names describe the mechanics.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/context.h"
#include "player/zones/planar.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kActionCodeAtLeast71 = 0x0C09CB84;   // player_target_action_code_ge_71(record) -> int
constexpr uint32_t kSetActionSlot = 0x0C09CB96;         // player_set_action_slot(record, slot)
constexpr uint32_t kUpdateAirborneFlags = 0x0C09CEC8;   // player_update_airborne_flags(record)
constexpr uint32_t kRecordDue = 0x0C09D58E;             // ai_record_due(record) -> int
constexpr uint32_t kDefendStep = 0x0C09E0C8;            // ai_defend_step(record)
constexpr uint32_t kContinueCheck = 0x0C09EA04;         // ai_continue_check(record) -> int
constexpr uint32_t kInterpolateToLimit = 0x0C09EAE4;    // ai_interpolate_to_limit(record) -> word
constexpr uint32_t kUpdateFollow = 0x0C0A0EE4;          // ai_update_follow(record)
constexpr uint32_t kFinishFollow = 0x0C0A1D0E;          // ai_finish_follow(record)
constexpr uint32_t kInSideRectangle = 0x0C0A206C;       // player_in_side_rectangle(x, z) -> u8
constexpr uint32_t kStepFollowBall = 0x0C0A252C;        // ai_step_follow_ball(record, flag) -> int
constexpr uint32_t kTargetWinsRace = 0x0C0A2C86;        // ai_target_wins_race(record, player, flag) -> int
constexpr uint32_t kStepFollowLane = 0x0C0A3588;        // ai_step_follow_lane(record) -> int
constexpr uint32_t kFollowEventOffsetTry = 0x0C0A3648;  // ai_follow_event_offset_try(record) -> int
constexpr uint32_t kIsActiveChaser = 0x0C0A3F50;        // ai_is_active_chaser(record) -> int
constexpr uint32_t kChaseStep = 0x0C0A3FBC;             // ai_chase_step(record)
constexpr uint32_t kOffsetPointByAngle = 0x0C0A46E0;    // math_offset_point_by_angle(record, &x, &z, x, z, distance)
constexpr uint32_t kSetTargetPos = 0x0C0C869C;          // player_set_target_pos(ai, mode, word, x, z)
constexpr uint32_t kPickTargetPoint = 0x0C0E447E;       // player_ai_pick_target_point(player)
constexpr uint32_t kQueueAPeek = 0x0C0719CE;            // match_queue_a_peek(world, index) -> int
constexpr uint32_t kQueueALead = 0x0C071A14;            // match_queue_a_lead(world, index, &x, &z) -> frames or < 0
constexpr uint32_t kGuardStep = 0x0C0A0C7C;             // ai_guard_step(record, mode)
constexpr uint32_t kStoreSpeedLevel = 0x0C0A2008;       // ai_store_speed_level(record)
constexpr uint32_t kFollowQueueBTry = 0x0C0A240C;       // ai_follow_queue_b_try(record) -> int
constexpr uint32_t kNearestOutfieldInHalf = 0x0C0A27E8;  // team_nearest_outfield_in_half(side, &number, x, z)
constexpr uint32_t kFollowPointWithinBudget = 0x0C0A2888;  // ai_follow_point_within_budget(record, 0, frames, x, z)
constexpr uint32_t kClassifyPoint = 0x0C100564;         // player_classify_point(team, x, z) -> flags
constexpr uint32_t kProbeCell = 0x0C100360;             // player_probe_cell(team, mode, x, z) -> cell code
constexpr uint32_t kTeamStatInc02 = 0x0C0E883E;         // team_stat_inc_02(side)
constexpr uint32_t kFollowEventPointStep = 0x0C0A3230;  // ai_follow_event_point_step(record) -> int
constexpr uint32_t kInterceptStep = 0x0C0A10E2;         // ai_intercept_step(record)
constexpr uint32_t kRandFloatAbs = 0x0C10AA1C;          // rand_float_abs() -> [0, 1]

constexpr uint32_t kNone = 0xFFFFFFFE;  // -2

// The state record handed in.
constexpr uint32_t kRecordPlayer = 0;       // word: the player record
constexpr uint32_t kRecordAi = 4;           // word: the player's AI record
constexpr uint32_t kRecordFlag9 = 9;        // u8
constexpr uint32_t kRecordFollowing = 10;   // s8: 1 while the follow of this step holds
constexpr uint32_t kRecordPhase = 11;       // u8: 0 fresh, 7 set up
constexpr uint32_t kRecordFollowBall = 13;  // u8: 1 to follow the ball itself
constexpr uint32_t kRecordMode = 14;        // s8
constexpr uint32_t kRecordFlag16 = 16;      // u8
constexpr uint32_t kRecordWord52 = 52;
constexpr uint32_t kRecordHold = 80;        // s8
constexpr uint32_t kRecordStamp = 140;      // word: compared with the world's stamp
constexpr uint32_t kRecordDueTime = 144;    // word: the frame (world clock) the target is due, 0 for none
constexpr uint32_t kRecordLimit = 148;      // word
constexpr uint32_t kRecordTargetX = 160, kRecordTargetZ = 168;  // floats

// The player record.
constexpr uint32_t kPlayerId = 12;          // s8
constexpr uint32_t kPlayerSide = 14;        // s8: index of the player's team record
constexpr uint32_t kPlayerOtherSide = 15;   // s8: the opposing team's index
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;  // floats: the player's position
constexpr uint32_t kPlayerAi = 3328;        // pointer: the AI record

// The AI record.
constexpr uint32_t kAiTargetWord = 132;
constexpr uint32_t kAiHeight = 544;         // float
constexpr uint32_t kAiArrived = 556;        // s8
constexpr uint32_t kAiPointX = 576, kAiPointZ = 580;  // floats: the AI target point
constexpr uint32_t kAiPointTime = 584;      // word: frames to the point
constexpr uint32_t kAiPointCost = 592;      // float
constexpr uint32_t kAiFlag675 = 675;        // u8
constexpr uint32_t kAiCode = 766;           // u8
constexpr uint32_t kAiStateCode = 964;      // u8: the slot that ran last

// A team record (context +0x4C + 4 * side): its target player.
constexpr uint32_t kTeamTarget = 776;       // word: index into the context's player table

// The world record (context +0x04).
constexpr uint32_t kCtxWorld = 0x04;
constexpr uint32_t kCtxPairRecord = 0x08;
constexpr uint32_t kWorldClock = 4;         // word: frame counter
constexpr uint32_t kWorldBall = 14488;      // pointer: the ball record (x at +8)
constexpr uint32_t kBallX = 8;
constexpr uint32_t kWorldStamp = 14496;
constexpr uint32_t kWorldShot = 14712;      // word: kNone when there is no shot
constexpr uint32_t kWorldShotX = 14720, kWorldShotZ = 14728;  // floats
constexpr uint32_t kPairShooter = 204;      // word of the pair record: a player id or kNone

constexpr uint8_t kPhaseSetUp = 7;
constexpr uint32_t kSlot6 = 6, kSlot7 = 7;

const float kBehindDistance = -0x1.333332p-1f;  // -0.59999996 (0xBF199999)
const float kFarPoint = 0x1.c5eb84p+4f;         // 28.369999 (0x41E2F5C2)
const float kShotNearLine = 0x1.6a3d7p+2f;      // 5.66 (0x40B51EB8)
const float kLowHeight = 0x1.333332p+0f;        // 1.1999999 (0x3F999999)
const float kArrivedDistance = 0x1.e66666p-1f;  // 0.95 (0x3F733333)
constexpr int32_t kLaneLead = 20;               // frames the rival must be later by for the lane step
constexpr int32_t kLateFlagFrames = 26, kLateFrames = 46;

// Used by the slot-3 step only.
constexpr uint32_t kRecordFlag12 = 12;         // s8
constexpr uint32_t kRecordGuardX = 128, kRecordGuardZ = 136;  // floats: a point (tested against the goal mouth)
constexpr uint32_t kRecordTargetY = 164;      // float
constexpr uint32_t kAiFacing = 244;           // s16
constexpr uint32_t kCtxCurrent = 0x10;        // pointer: record with two floats at +68 and +72
constexpr uint32_t kCurrentDriftX = 68, kCurrentDriftZ = 72;
constexpr uint32_t kPairFrames = 72;          // word of the pair record
constexpr uint32_t kWorldShotY = 14724;       // float
constexpr uint32_t kWorldNoRestart = 14680;   // s8: 0 sends the record back to slot 0
constexpr uint32_t kClassBlocked = 0x80;      // player_classify_point: the point is not usable
constexpr uint32_t kSlot0 = 0;
constexpr int32_t kLeadCount = 7;             // queue-A leads tried
constexpr int32_t kTurnFrames = 35;           // frames taken off the budget for a turn of more than an eighth
constexpr uint32_t kEighthTurn = 8192;
constexpr int32_t kLongPairFrames = 40;
const float kLeadHeight = 0x1.d3458cp-4f;     // 0.11408 (0x3DE9A2C6)
const float kQueueBMaxZ = 6.5f;
const float kShotMinY = 0x1.3851eap+1f;       // 2.4399998 (0x401C28F5)
const float kLeadMaxX = 52.5f, kLeadMinX = 0x1.408f5cp+5f;  // 40.07 (0x422047AE)
const float kLeadMaxZ = 0x1.d3333p+4f;        // 29.199997 (0x41E99998)
const float kRunHeight = 2.5f, kGuardHeight = 0x1.d47aep+0f;  // 1.8299999 (0x3FEA3D70)
const float kLineFar = 0x1.9f3332p+5f, kLineNear = 0x1.787aep+5f;  // 51.899998 (0x424F9999), 47.059998 (0x423C3D70)
const float kLineWidth = 0x1.723d7p+2f;       // 5.785 (0x40B91EB8)

// Used by the slot-1 step only.
constexpr uint32_t kRecordCounted = 60;       // s8: 1 once the team statistic was counted
constexpr uint32_t kRecordInterceptWord = 76;  // word
constexpr uint32_t kRecordDirection = 100;    // s8: sign of the z direction worked toward
constexpr uint32_t kRecordPower = 102;        // u8: the randomised strength chosen
constexpr uint32_t kRecordFlag24 = 24;        // word
constexpr uint32_t kAiDistance = 544;         // float: planar distance to the target
constexpr uint32_t kAiHeadingToTarget = 540;  // word: u16 heading to the target
constexpr uint32_t kAiSpeed = 148;            // float
constexpr uint32_t kTeamHeading = 92;         // s16 of a team record
constexpr uint32_t kWorldEventX = 14692, kWorldEventZ = 14696;  // floats
constexpr uint32_t kWorldValue220 = 220;      // float
constexpr uint32_t kWorldOwnerFrames = 14520;  // word: frames the ball has had its owner
constexpr uint32_t kWorldLastSide = 14516;    // word: the side that last touched the ball
constexpr uint32_t kBallAction = 0x14;        // context word: the ball action record
constexpr uint32_t kBallActionPlayer = 126;   // s8 of the ball action record: a player id or -2
constexpr uint32_t kTeamCountdowns = 0x0C25B74C;  // s16 per side: frames until the statistic is counted again
constexpr uint32_t kCellGoalArea = 4;         // player_probe_cell result that keeps the full strength
constexpr uint32_t kClassFar = 0x40;          // player_classify_point flag
constexpr uint32_t kSlot4 = 4;
constexpr int16_t kCountdownFrames = 20;
constexpr uint32_t kHalfTurn = 16383;
constexpr int32_t kMinOwnerFrames = 4, kMaxOwnerFrames = 120;
const float kWideLead = 52.5f;
const float kSlowSpeed = 11.0f;
const float kCalmValue = 0x1.333332p-1f;      // 0.59999996 (0x3F199999)
const float kHighTarget = 0x1.e66666p+0f;     // 1.9 (0x3FF33333)
const float kMinSpeedForPower = 0x1.233332p+3f;  // 9.099999 (0x41119999)
const float kNearGoalZ = 0x1.419998p+4f;      // 20.099998 (0x41A0CCCC)
const float kSpeedOffset = -0x1.2428f4p+3f;   // -9.129999 (0xC112147A)
const float kAheadDistance = 0x1.333332p-1f;  // 0.59999996 (0x3F199999)
const float kDistanceBase = 0.25f, kDistanceMax = 0x1.ccccccp+0f;  // 1.8 (0x3FE66666)
const float kTwoThirds = 0x1.555554p-1f;      // 0.6666666 (0x3F2AAAAA)

}  // namespace

// ai_slot4_step(record): the default slot. Once the record is set up (phase 7) and its player is an active chaser
// whose AI point lies far out (|x| > 28.37), it tries to follow the ball (into the side rectangle, unless a team's
// target player wins the race), else to take over the AI point itself, else to block a shot near the goal line;
// a follow that holds then switches to slot 6 when the lane step, the event offset or the arrival says so. Without a
// follow the record defends (phase 7) or chases. The AI record's state code becomes 7 in every case.
void slot4_step(uint32_t record, ContextPointer context) {
    // Saved r8..r13 (24), fr15 and fr12 (8), pr (4), then 28 bytes of locals.
    constexpr uint32_t kFrameBytes = 24 + 8 + 4 + 28;
    constexpr uint32_t kLocalLaneX = 8, kLocalLaneZ = 12;     // math_offset_point_by_angle's results
    constexpr uint32_t kLocalFollowX = 16, kLocalFollowZ = 20;
    const GuestFrame frame(kFrameBytes);
    const uint32_t ctx = context.address;

    auto world = [&] { return context_word(context, kCtxWorld); };
    auto team_target = [&](int8_t side) {
        const uint32_t team = load<uint32_t>(ctx + kCtxTeams + 4 * static_cast<uint32_t>(side));
        return load<uint32_t>(ctx + kCtxPlayers + 4 * load<uint32_t>(team + kTeamTarget));
    };
    auto following = [&] { return load<int8_t>(record + kRecordFollowing) != 0; };

    const uint32_t player = load<uint32_t>(record + kRecordPlayer);
    const uint32_t ai = load<uint32_t>(record + kRecordAi);
    // Whether the step already handed the record to slot 6.
    bool switched = false;
    const uint32_t rival = team_target(load<int8_t>(player + kPlayerOtherSide));
    const uint32_t rivalAi = load<uint32_t>(rival + kPlayerAi);
    call_game<void>(kPickTargetPoint, player);
    call_game<void>(kPickTargetPoint, rival);

    // Either team's target player reaching the point first ends the follow.
    auto race_lost = [&] {
        return call_game<uint32_t>(kTargetWinsRace, record, team_target(load<int8_t>(player + kPlayerSide)), 1u) != 0 ||
               call_game<uint32_t>(kTargetWinsRace, record, team_target(load<int8_t>(player + kPlayerOtherSide)),
                                   1u) != 0;
    };

    // Returns true when the record has been given a new slot and the step is over.
    auto try_follow = [&]() -> bool {
        if (load<int8_t>(record + kRecordPhase) == 0) return false;
        if (call_game<uint32_t>(kIsActiveChaser, record) == 0) return false;
        if (load<uint8_t>(record + kRecordPhase) == kPhaseSetUp && call_game<uint32_t>(kRecordDue, record) == 0) {
            return false;
        }
        store<uint8_t>(record + kRecordPhase, kPhaseSetUp);
        store<uint32_t>(record + kRecordLimit, load<uint32_t>(ai + kAiPointTime));
        if (!(std::fabs(load<float>(ai + kAiPointX)) > kFarPoint)) return false;

        store<uint8_t>(record + kRecordFollowBall, load<int8_t>(record + kRecordHold) != 0 ? 1 : 0);
        if (call_game<uint32_t>(kActionCodeAtLeast71, record) == 0 &&
            std::fabs(load<float>(load<uint32_t>(world() + kWorldBall) + kBallX)) >
                std::fabs(load<float>(player + kPlayerX))) {
            store<uint8_t>(record + kRecordFollowBall, 0);
        }
        if (load<uint8_t>(record + kRecordFollowBall) == 1 && call_game<uint32_t>(kStepFollowBall, record, 1u) != 0 &&
            static_cast<uint8_t>(call_game<uint32_t>(kInSideRectangle, load<float>(record + kRecordTargetX),
                                                     load<float>(record + kRecordTargetZ))) == 1) {
            store<uint8_t>(record + kRecordFollowing, 1);
            store<uint32_t>(record + kRecordLimit, call_game<uint32_t>(kInterpolateToLimit, record));
            if (call_game<uint32_t>(kContinueCheck, record) != 0 && race_lost()) {
                store<uint8_t>(record + kRecordFollowing, 0);
            }
            if (following()) {
                // Follow a point 0.6 behind the target.
                call_game<void>(kOffsetPointByAngle, record, frame[kLocalFollowX], frame[kLocalFollowZ],
                                load<float>(record + kRecordTargetX), load<float>(record + kRecordTargetZ),
                                kBehindDistance);
                call_game<void>(kSetTargetPos, ai, 4u, load<uint32_t>(ai + kAiTargetWord),
                                load<float>(frame[kLocalFollowX]), load<float>(frame[kLocalFollowZ]));
                call_game<void>(kUpdateFollow, record);
                if (load<int8_t>(record + kRecordMode) == 0) store<uint8_t>(ai + kAiFlag675, 1);
                call_game<void>(kUpdateAirborneFlags, record);
                store<uint8_t>(record + kRecordFlag9, 1);
                store<uint8_t>(record + kRecordFlag16, 0);
                switched = true;
            }
        }
        if (following()) return false;

        // Not following the ball: take over the AI point unless a target player gets there first.
        store<uint8_t>(record + kRecordFollowBall, 0);
        bool takeOver = true;
        if (call_game<uint32_t>(kStepFollowBall, record, 0u) == 0) {
            if (race_lost()) {
                takeOver = false;
            } else {
                store<float>(record + kRecordTargetX, load<float>(ai + kAiPointX));
                store<float>(record + kRecordTargetZ, load<float>(ai + kAiPointZ));
                store<uint32_t>(record + kRecordDueTime,
                                load<uint32_t>(ai + kAiPointTime) + load<uint32_t>(world() + kWorldClock));
            }
        }
        if (takeOver) store<uint8_t>(record + kRecordFollowing, 1);
        if (following()) {
            store<uint32_t>(record + kRecordLimit, call_game<uint32_t>(kInterpolateToLimit, record));
            if (call_game<uint32_t>(kContinueCheck, record) != 0 && race_lost()) {
                store<uint8_t>(record + kRecordFollowing, 0);
            }
            if (following()) {
                call_game<void>(kSetTargetPos, ai, 4u, load<uint32_t>(ai + kAiTargetWord),
                                load<float>(ai + kAiPointX), load<float>(ai + kAiPointZ));
                store<uint8_t>(record + kRecordMode, 0);
                call_game<void>(kSetActionSlot, record, kSlot7);
                return true;
            }
        }

        // A shot near the goal line, by nobody in particular or by this player: go to its point.
        const uint32_t worldRecord = world();
        if (load<uint32_t>(worldRecord + kWorldShot) == kNone) return false;
        if (!(kShotNearLine > std::fabs(load<float>(worldRecord + kWorldShotZ)))) return false;
        if (load<uint32_t>(context_word(context, kCtxPairRecord) + kPairShooter) != kNone &&
            load<uint32_t>(context_word(context, kCtxPairRecord) + kPairShooter) !=
                static_cast<uint32_t>(load<int8_t>(player + kPlayerId))) {
            return false;
        }
        store<float>(record + kRecordTargetX, load<float>(world() + kWorldShotX));
        store<float>(record + kRecordTargetZ, load<float>(world() + kWorldShotZ));
        call_game<void>(kFinishFollow, record);
        call_game<void>(kSetActionSlot, record, kSlot7);
        return true;
    };

    if (!try_follow()) {
        if (!following()) {
            if (load<uint8_t>(record + kRecordPhase) == kPhaseSetUp) {
                call_game<void>(kDefendStep, record);
                if (load<int8_t>(record + kRecordMode) == 0) store<uint8_t>(ai + kAiFlag675, 1);
            } else {
                call_game<void>(kChaseStep, record);
            }
        } else {
            constexpr uint8_t kAiCode23 = 23;
            if (load<int8_t>(ai + kAiArrived) != 0 && load<uint8_t>(ai + kAiCode) == kAiCode23) {
                store<uint8_t>(record + kRecordMode, 2);
            }
            if (!switched && call_game<uint32_t>(kIsActiveChaser, record) != 0) {
                // The rival is slower to the point and later by more than kLaneLead frames: try the lane step.
                if (load<float>(rivalAi + kAiPointCost) > load<float>(ai + kAiPointCost) &&
                    static_cast<int32_t>(load<uint32_t>(ai + kAiPointTime) + kLaneLead) <
                        static_cast<int32_t>(load<uint32_t>(rivalAi + kAiPointTime)) &&
                    call_game<uint32_t>(kStepFollowLane, record) == 1) {
                    switched = true;
                } else if (call_game<uint32_t>(kFollowEventOffsetTry, record) != 0) {
                    const int32_t framesLeft = static_cast<int32_t>(load<uint32_t>(record + kRecordDueTime) -
                                                                    load<uint32_t>(world() + kWorldClock));
                    call_game<void>(kOffsetPointByAngle, record, frame[kLocalLaneX], frame[kLocalLaneZ],
                                    load<float>(record + kRecordTargetX), load<float>(record + kRecordTargetZ),
                                    kBehindDistance);
                    call_game<void>(kSetTargetPos, ai, 3u, load<uint32_t>(ai + kAiTargetWord),
                                    load<float>(frame[kLocalLaneX]), load<float>(frame[kLocalLaneZ]));
                    const bool late = load<uint32_t>(record + kRecordDueTime) == 0 || framesLeft > kLateFlagFrames;
                    store<uint8_t>(record + kRecordFlag16, kLowHeight > load<float>(ai + kAiHeight) && late ? 1 : 0);
                    store<uint32_t>(record + kRecordWord52, 1);
                    if (load<uint32_t>(record + kRecordDueTime) == 0 || !(framesLeft > kLateFrames)) switched = true;
                }
                if (!switched) {
                    const float dx = load<float>(player + kPlayerX) - load<float>(record + kRecordTargetX);
                    const float dz = load<float>(player + kPlayerZ) - load<float>(record + kRecordTargetZ);
                    if (kArrivedDistance > planar_distance(dx, dz)) {
                        store<uint8_t>(record + kRecordFlag16, 0);
                        switched = true;
                    }
                }
                if (switched) {
                    call_game<void>(kSetActionSlot, record, kSlot6);
                    store<uint8_t>(record + kRecordFlag9, 1);
                }
            }
            if (load<uint32_t>(world() + kWorldStamp) != load<uint32_t>(record + kRecordStamp)) {
                uint8_t flag9 = 0;
                if (load<int8_t>(record + kRecordHold) == 0) {
                    call_game<void>(kSetActionSlot, record, kSlot7);
                    flag9 = 1;
                }
                store<uint8_t>(record + kRecordFlag9, flag9);
            }
        }
    }
    store<uint8_t>(ai + kAiStateCode, kSlot7);
}

// ai_slot1_step(record): on its first run (phase not yet 7) it probes the cell of the world's event point, counts a
// team statistic once (when no shooter is set and, with a ball-action player, a queue-A lead lies beyond |x| 52.5),
// and follows the event point: aiming 0.6 behind the target, it stores the distance and heading to it, flags +24
// for a slow, well-aligned approach and, once the ball has had its owner for 4 frames and the player is fast enough
// (near the goal or in cell 4), picks a randomised strength (+102) from the owner time, the speed, the distance of a
// point 0.6 ahead and whether that lies beyond the target. Without an event point it takes slot 7 (its side last
// touched the ball) or guards and takes slot 4. Afterwards it intercepts (+10 set) or guards. The AI record's state
// code becomes 7.
void slot1_step(uint32_t record, ContextPointer context) {
    // Saved r9..r13 (20), fr12..fr15 (16), pr (4), then 36 bytes of locals.
    constexpr uint32_t kFrameBytes = 20 + 16 + 4 + 36;
    constexpr uint32_t kLocalTargetZ = 0, kLocalTargetX = 4;  // math_offset_point_by_angle's results (behind)
    constexpr uint32_t kLocalAheadX = 16, kLocalAheadZ = 20;  // math_offset_point_by_angle's results (ahead)
    constexpr uint32_t kLocalLeadX = 24, kLocalLeadZ = 28;    // match_queue_a_lead's point
    const GuestFrame frame(kFrameBytes);
    const uint32_t ctx = context.address;

    auto world = [&] { return context_word(context, kCtxWorld); };
    auto random = [&] { return call_game<float>(kRandFloatAbs); };
    const uint32_t player = load<uint32_t>(record + kRecordPlayer);
    const uint32_t ai = load<uint32_t>(record + kRecordAi);
    auto side = [&] { return static_cast<uint32_t>(load<int8_t>(player + kPlayerSide)); };
    auto team = [&] { return load<uint32_t>(ctx + kCtxTeams + 4 * side()); };

    // Picks the randomised strength stored at +102 (the caller has checked the owner time and speed).
    auto choose_power = [&](uint32_t cell) {
        const uint32_t worldRecord = world();
        const int32_t ownerFrames = static_cast<int32_t>(load<uint32_t>(worldRecord + kWorldOwnerFrames));
        const int32_t frames = ownerFrames < 0 ? 0 : ownerFrames > kMaxOwnerFrames ? kMaxOwnerFrames : ownerFrames;
        // Clamps as the game's macro does: the bounds tested first, the value recomputed for the result.
        auto clamp = [](auto value, float low, float high) {
            if (low > value()) return low;
            if (value() > high) return high;
            return value();
        };
        float spread = clamp([&] { return (120.0f - static_cast<float>(frames)) / 30.0f; }, 1.0f, 4.0f);
        const float speedPart =
            clamp([&] { return (load<float>(ai + kAiSpeed) + kSpeedOffset) / (1.0f + 1.0f); }, 1.0f, 12.0f);
        float range = speedPart / (1.0f + 1.0f);

        const uint32_t ball = load<uint32_t>(worldRecord + kWorldBall);
        const uint32_t pointClass =
            call_game<uint32_t>(kClassifyPoint, team(), load<float>(ball + 8), load<float>(ball + 16));
        call_game<void>(kOffsetPointByAngle, record, frame[kLocalAheadX], frame[kLocalAheadZ],
                        load<float>(player + kPlayerX), load<float>(player + kPlayerZ), kAheadDistance);
        const float distance = planar_distance(load<float>(frame[kLocalAheadX]) - load<float>(record + kRecordTargetX),
                                               load<float>(frame[kLocalAheadZ]) - load<float>(record + kRecordTargetZ));
        float closeness = clamp([&] { return distance + kDistanceBase; }, kDistanceBase, kDistanceMax);
        closeness = closeness * closeness;

        // Each candidate value draws a new random number, as the game's clamp macro evaluates its argument again.
        const float spreadHigh = range + 1.0f;
        auto spread_draw = [&] { return random() * (spread + 1.0f) + spread; };
        if (1.0f > spreadHigh) {
            if (spreadHigh > spread_draw()) {
                spread = spreadHigh;
            } else if (spread_draw() > 1.0f) {
                spread = 1.0f;
            } else {
                spread = spread_draw();
            }
        } else {
            if (1.0f > spread_draw()) {
                spread = 1.0f;
            } else if (spread_draw() > spreadHigh) {
                spread = spreadHigh;
            } else {
                spread = spread_draw();
            }
        }
        if (static_cast<uint8_t>(cell) != kCellGoalArea) range = range * kTwoThirds;
        auto range_draw = [&] { return random() * (range + 1.0f) + range; };
        float extra;
        if (0.0f > range_draw()) {
            extra = 0.0f;
        } else if (range_draw() > 12.0f) {
            extra = 12.0f;
        } else {
            extra = range_draw();
        }

        // Beyond the target in the record's direction: full strength, else half; a far point halves it again.
        const int8_t direction = load<int8_t>(record + kRecordDirection);
        const bool far = (pointClass & kClassFar) != 0;
        bool beyond = false;
        if (direction > 0 && load<float>(player + kPlayerZ) > load<float>(record + kRecordTargetZ)) {
            beyond = true;
        } else if (direction < 0 && load<float>(record + kRecordTargetZ) > load<float>(player + kPlayerZ)) {
            beyond = true;
        }
        const float factor = beyond ? (far ? 0.5f : 1.0f) : (far ? 0.25f : 0.5f);
        store<uint8_t>(record + kRecordPower, static_cast<uint8_t>(op_ftrc((spread + extra) * factor * closeness)));
    };

    if (load<uint8_t>(record + kRecordPhase) != kPhaseSetUp) {
        const uint32_t worldRecord = world();
        const uint32_t cell = call_game<uint32_t>(kProbeCell, team(), 3u, load<float>(worldRecord + kWorldEventX),
                                                  load<float>(worldRecord + kWorldEventZ));
        store<uint8_t>(record + kRecordPhase, kPhaseSetUp);
        store<uint8_t>(record + kRecordPower, 0);
        if (load<int8_t>(record + kRecordCounted) == 0 && load<int16_t>(kTeamCountdowns + 2 * side()) == 0 &&
            load<uint32_t>(context_word(context, kCtxPairRecord) + kPairShooter) == kNone) {
            bool count = true;
            if (load<int8_t>(context_word(context, kBallAction) + kBallActionPlayer) != -2) {
                const int32_t frames = call_game<int32_t>(kQueueALead, world(), 0u, frame[kLocalLeadX],
                                                          frame[kLocalLeadZ]);
                count = frames > 0 && std::fabs(load<float>(frame[kLocalLeadX])) > kWideLead;
            }
            if (count) {
                call_game<void>(kTeamStatInc02, static_cast<uint32_t>(load<int8_t>(player + kPlayerOtherSide)));
                store<uint8_t>(record + kRecordCounted, 1);
                store<int16_t>(kTeamCountdowns + 2 * side(), kCountdownFrames);
            }
        }
        if (call_game<uint32_t>(kFollowEventPointStep, record) == 0) {
            if (load<uint32_t>(world() + kWorldLastSide) == side()) {
                call_game<void>(kSetActionSlot, record, kSlot7);
            } else {
                call_game<void>(kGuardStep, record, 2u);
                call_game<void>(kSetActionSlot, record, kSlot4);
            }
        } else {
            store<float>(frame[kLocalTargetX], 0.0f);
            store<float>(frame[kLocalTargetZ], 0.0f);
            call_game<void>(kOffsetPointByAngle, record, frame[kLocalTargetX], frame[kLocalTargetZ],
                            load<float>(record + kRecordTargetX), load<float>(record + kRecordTargetZ),
                            kBehindDistance);
            call_game<void>(kSetTargetPos, ai, 4u, load<uint32_t>(ai + kAiTargetWord),
                            load<float>(frame[kLocalTargetX]), load<float>(frame[kLocalTargetZ]));
            const float targetX = load<float>(frame[kLocalTargetX]);
            const float targetZ = load<float>(frame[kLocalTargetZ]);
            store<float>(ai + kAiDistance, planar_distance(load<float>(player + kPlayerX) - targetX,
                                                           load<float>(player + kPlayerZ) - targetZ));
            const int32_t heading =
                context_angle(context, load<float>(frame[kLocalTargetX]) - load<float>(player + kPlayerX),
                              load<float>(frame[kLocalTargetZ]) - load<float>(player + kPlayerZ));
            store<uint32_t>(ai + kAiHeadingToTarget, static_cast<uint16_t>(static_cast<int16_t>(heading)));
            store<uint8_t>(record + kRecordFollowing, 1);
            store<uint8_t>(record + kRecordMode, 2);
            store<uint8_t>(record + kRecordFlag16, 0);
            const int16_t offset = static_cast<int16_t>(load<int16_t>(ai + kAiHeadingToTarget) -
                                                        load<int16_t>(team() + kTeamHeading));
            const uint32_t offsetSize = static_cast<uint32_t>(offset >= 0 ? offset : -offset) & 0xFFFF;
            if (offsetSize < kHalfTurn && kSlowSpeed > load<float>(ai + kAiSpeed) &&
                kCalmValue > load<float>(world() + kWorldValue220) &&
                load<float>(record + kRecordTargetY) > kHighTarget) {
                store<uint32_t>(record + kRecordFlag24, 1);
            }
            const uint32_t worldRecord2 = world();
            if (static_cast<int32_t>(load<uint32_t>(worldRecord2 + kWorldOwnerFrames)) >= kMinOwnerFrames &&
                load<float>(ai + kAiSpeed) > kMinSpeedForPower &&
                (static_cast<uint8_t>(cell) == kCellGoalArea ||
                 kNearGoalZ > std::fabs(load<float>(load<uint32_t>(worldRecord2 + kWorldBall) + 16)))) {
                choose_power(cell);
            }
        }
    }
    if (load<int8_t>(record + kRecordFollowing) != 0) {
        if (load<uint32_t>(record + kRecordInterceptWord) != 0) store<uint32_t>(record + kRecordWord52, 1);
        call_game<void>(kInterceptStep, record);
    } else {
        call_game<void>(kGuardStep, record, 2u);
    }
    store<uint8_t>(ai + kAiStateCode, kSlot7);
}

// ai_slot3_step(record): once the record is set up (phase 7) and its player an active chaser, it follows a queue-B
// point, or the first of the queue-A leads (up to 7) reachable in its frames (35 fewer after a turn of more than an
// eighth), or blocks a shot near the goal line. A queue-A lead outside 40.07 <= |x| <= 52.5, |z| <= 29.2 or in a
// blocked class is dropped, and so is one that the nearest outfield player of either half, for any lead up to the
// chosen one, reaches first. A follow that holds aims 0.6 behind the point (slot 6 when the AI record is lower than
// 2.5); without one the record chases, or (set up) guards or chases depending on the current record and the
// player's height. The AI record's state code becomes 7.
void slot3_step(uint32_t record, ContextPointer context) {
    // Saved r8..r13 (24), fr15 (4), pr (4), then 32 bytes of locals.
    constexpr uint32_t kFrameBytes = 24 + 4 + 4 + 32;
    constexpr uint32_t kLocalLeadX = 0, kLocalLeadZ = 4;  // match_queue_a_lead's point
    constexpr uint32_t kLocalNearest = 8;                // team_nearest_outfield_in_half's player number
    constexpr uint32_t kLocalFollowX = 16, kLocalFollowZ = 20;
    const GuestFrame frame(kFrameBytes);
    const uint32_t ctx = context.address;

    auto world = [&] { return context_word(context, kCtxWorld); };
    auto following = [&] { return load<int8_t>(record + kRecordFollowing) != 0; };
    auto lead_x = [&] { return load<float>(frame[kLocalLeadX]); };
    auto lead_z = [&] { return load<float>(frame[kLocalLeadZ]); };

    const uint32_t player = load<uint32_t>(record + kRecordPlayer);
    const uint32_t ai = load<uint32_t>(record + kRecordAi);

    // Returns true when the record has been given a new slot and the step is over.
    auto try_follow = [&]() -> bool {
        if (load<int8_t>(record + kRecordPhase) == 0) return false;
        if (call_game<uint32_t>(kIsActiveChaser, record) == 0) return false;
        if (load<uint8_t>(record + kRecordPhase) == kPhaseSetUp && call_game<uint32_t>(kRecordDue, record) == 0) {
            return false;
        }
        store<uint8_t>(record + kRecordPhase, kPhaseSetUp);
        store<uint32_t>(record + kRecordLimit, 0);
        if (call_game<uint32_t>(kFollowQueueBTry, record) != 0) {
            store<uint8_t>(record + kRecordFollowing, 1);
            store<uint8_t>(record + kRecordFollowBall, 1);
            if (std::fabs(load<float>(record + kRecordTargetZ)) > kQueueBMaxZ) {
                store<uint8_t>(record + kRecordFollowing, 0);
            }
        } else {
            int32_t lead = 0;
            while (lead < kLeadCount && !following()) {
                const int32_t frames = call_game<int32_t>(kQueueALead, world(), lead, frame[kLocalLeadX],
                                                          frame[kLocalLeadZ]);
                if (frames < 0) break;
                const int32_t heading = context_angle(context, lead_x() - load<float>(player + kPlayerX),
                                                      lead_z() - load<float>(player + kPlayerZ));
                const int16_t turn =
                    static_cast<int16_t>(static_cast<int16_t>(heading) - load<int16_t>(ai + kAiFacing));
                const uint32_t turnSize = static_cast<uint32_t>(turn >= 0 ? turn : -turn) & 0xFFFF;
                const int32_t budget = turnSize > kEighthTurn ? frames - kTurnFrames : frames;
                if (call_game<uint32_t>(kFollowPointWithinBudget, record, 0u, budget, lead_x(), lead_z()) != 0) {
                    store<uint32_t>(record + kRecordDueTime, frames + load<uint32_t>(world() + kWorldClock));
                    store<uint32_t>(record + kRecordLimit, load<uint32_t>(record + kRecordDueTime));
                    store<float>(record + kRecordTargetX, lead_x());
                    store<float>(record + kRecordTargetY, kLeadHeight);
                    store<float>(record + kRecordTargetZ, lead_z());
                    store<uint8_t>(record + kRecordFollowing, 1);
                    store<uint8_t>(record + kRecordFollowBall, 0);
                }
                ++lead;
            }
            if (!following()) {
                store<uint32_t>(record + kRecordLimit, call_game<uint32_t>(kQueueAPeek, world(), 0u));
                if (static_cast<int32_t>(load<uint32_t>(record + kRecordLimit)) < 0) {
                    store<uint32_t>(record + kRecordLimit, 0);
                }
                // A shot near the goal line and above 2.44: go to its point.
                const uint32_t worldRecord = world();
                if (load<uint32_t>(worldRecord + kWorldShot) != kNone &&
                    kShotNearLine > std::fabs(load<float>(worldRecord + kWorldShotZ)) &&
                    load<float>(world() + kWorldShotY) > kShotMinY) {
                    store<float>(record + kRecordTargetX, load<float>(world() + kWorldShotX));
                    store<float>(record + kRecordTargetZ, load<float>(world() + kWorldShotZ));
                    call_game<void>(kFinishFollow, record);
                    call_game<void>(kSetActionSlot, record, kSlot7);
                    return true;
                }
            }
            if (!following()) return false;
            if (std::fabs(load<float>(record + kRecordTargetX)) > kLeadMaxX ||
                kLeadMinX > std::fabs(load<float>(record + kRecordTargetX))) {
                store<uint8_t>(record + kRecordFollowing, 0);
            }
            if (std::fabs(load<float>(record + kRecordTargetZ)) > kLeadMaxZ) {
                store<uint8_t>(record + kRecordFollowing, 0);
            }
            const uint32_t team =
                load<uint32_t>(ctx + kCtxTeams + 4 * static_cast<uint32_t>(load<int8_t>(player + kPlayerSide)));
            const uint32_t pointClass = call_game<uint32_t>(kClassifyPoint, team, load<float>(record + kRecordTargetX),
                                                            load<float>(record + kRecordTargetZ));
            if (pointClass & kClassBlocked) store<uint8_t>(record + kRecordFollowing, 0);
            if (!following()) return false;

            // Every lead up to the chosen one, latest first: the nearest outfield player of each half (each new one
            // only) must not get there first.
            uint32_t seen[2] = {0, 0};
            for (int32_t earlier = lead; earlier >= 0 && following(); --earlier) {
                call_game<int32_t>(kQueueALead, world(), earlier, frame[kLocalLeadX], frame[kLocalLeadZ]);
                for (uint32_t half = 0; half < 2 && following(); ++half) {
                    call_game<void>(kNearestOutfieldInHalf, half, frame[kLocalNearest], lead_x(), lead_z());
                    if (load<uint32_t>(frame[kLocalNearest]) == seen[half]) continue;
                    seen[half] = load<uint32_t>(frame[kLocalNearest]);
                    const uint32_t nearest =
                        load<uint32_t>(ctx + kCtxPlayers + 4 * load<uint32_t>(frame[kLocalNearest]));
                    if (call_game<uint32_t>(kTargetWinsRace, record, nearest, 0u) != 0) {
                        store<uint8_t>(record + kRecordFollowing, 0);
                    }
                }
            }
        }
        if (!following()) return false;

        const bool inRectangle =
            load<int8_t>(record + kRecordHold) != 0 &&
            static_cast<uint8_t>(call_game<uint32_t>(kInSideRectangle, load<float>(record + kRecordTargetX),
                                                     load<float>(record + kRecordTargetZ))) == 1;
        store<uint8_t>(record + kRecordFollowBall, inRectangle ? 1 : 0);
        if (load<int8_t>(record + kRecordFollowBall) == 0) {
            call_game<void>(kFinishFollow, record);
            call_game<void>(kSetActionSlot, record, kSlot7);
            return true;
        }
        call_game<void>(kOffsetPointByAngle, record, frame[kLocalFollowX], frame[kLocalFollowZ],
                        load<float>(record + kRecordTargetX), load<float>(record + kRecordTargetZ), kBehindDistance);
        call_game<void>(kSetTargetPos, ai, 4u, load<uint32_t>(ai + kAiTargetWord), load<float>(frame[kLocalFollowX]),
                        load<float>(frame[kLocalFollowZ]));
        call_game<void>(kStoreSpeedLevel, record);
        call_game<void>(kUpdateFollow, record);
        store<uint8_t>(record + kRecordFlag16, 0);
        return false;
    };

    if (!try_follow()) {
        if (following()) {
            if (kRunHeight > load<float>(ai + kAiHeight)) {
                call_game<void>(kSetActionSlot, record, kSlot6);
                store<uint8_t>(record + kRecordFlag9, 1);
            }
        } else {
            if (load<uint8_t>(record + kRecordPhase) != kPhaseSetUp) {
                call_game<void>(kChaseStep, record);
            } else {
                const uint32_t current = context_word(context, kCtxCurrent);
                bool chase = false;
                if ((load<float>(current + kCurrentDriftX) > 0.0f || load<float>(current + kCurrentDriftZ) > 0.0f) &&
                    kGuardHeight > load<float>(ai + kAiHeight)) {
                    chase = load<int8_t>(record + kRecordFlag12) == 0 ||
                            static_cast<int32_t>(load<uint32_t>(context_word(context, kCtxPairRecord) + kPairFrames)) >
                                kLongPairFrames;
                }
                if (chase) {
                    call_game<void>(kChaseStep, record);
                    store<uint8_t>(record + kRecordMode, 2);
                } else {
                    call_game<void>(kGuardStep, record, 2u);
                    if (load<uint8_t>(record + kRecordMode) == 2 && load<int8_t>(ai + kAiArrived) != 0) {
                        const float guardX = std::fabs(load<float>(record + kRecordGuardX));
                        if (kLineFar > guardX && guardX > kLineNear &&
                            kLineWidth > std::fabs(load<float>(record + kRecordGuardZ))) {
                            store<uint8_t>(record + kRecordMode, 1);
                        }
                    }
                }
            }
            if (load<int8_t>(record + kRecordMode) == 0) store<uint8_t>(ai + kAiFlag675, 1);
        }
        if (load<int8_t>(world() + kWorldNoRestart) == 0) call_game<void>(kSetActionSlot, record, kSlot0);
    }
    store<uint8_t>(ai + kAiStateCode, kSlot7);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C09D7D0, ai_slot1_step, game::player::slot1_step)
VS2_GAME_FUNCTION(0x0C09E574, ai_slot3_step, game::player::slot3_step)
VS2_GAME_FUNCTION(0x0C09EB44, ai_slot4_step, game::player::slot4_step)
