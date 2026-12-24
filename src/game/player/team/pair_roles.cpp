// Role assignment for two players of a side: the side's marked player (team word +776) and the partner player_choose_partner
// picks for it. Both are evaluated against the match state's owner (+80, presumably the ball holder; called the holder
// below) into their AI bytes +122/+123,
// the better one of the pair is chosen, and event-queue entries give each its state before the side's formation pass
// (team_send_window_runners) runs and the pair is stored for the caller.
#include "abi.h"
#include "guest.h"
#include "player/ai/functions.h"
#include "player/events/functions.h"
#include "player/fields.h"
#include "player/functions.h"
#include "player/motion/functions.h"
#include "player/team/functions.h"
#include "player/zones/functions.h"
#include "player/zones/planar.h"

namespace vs2::game::player {
namespace {

// Game routines called through the game's calling convention.

constexpr uint32_t kCtxPlayers = 196;
constexpr uint32_t kStateMode = 4, kStateHolder = 80, kStateSide = 192;  // words of the match state
constexpr uint32_t kWorldFlag = 14680;  // s8
constexpr uint32_t kTeamMarked = 776;  // word: player index
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kPlayerSide = 12;  // s8
constexpr uint32_t kAiEvaluationA = 122, kAiEvaluationB = 123;  // bytes
constexpr uint32_t kAiReach = 248;  // float
constexpr uint32_t kHolderReach = 252;  // float in the holder's AI record

// State bytes handed to player_event_queue_push(_ex), which sets them on the player; their meaning is not established.
constexpr int32_t kState8 = 8, kState10 = 10, kState11 = 11;

}  // namespace

// A member is eligible when its first evaluation is 0 and either player_pick_preferred names its side
// against the holder's, or the holder's reach exceeds the member's and it has turned (player_turn_delta_abs). In
// match-state mode 1 with the state's side word naming the first member's side, the first member is queued with state
// 8 and the second with state 11 (extra: the first's side) when the first is the better one, else with the state event
// (when eligible), state 10 (extra: the holder's side, when the world flag is 1) or state 8. Otherwise the better
// member gets the state event, state 10 or state 8 the same way, and the other gets the state event (when only it is
// eligible) or state 11 with the better one's side.
void team_assign_pair_roles(uint32_t output, uint32_t side, ContextPointer context) {
    const MatchContext ctx(context);
    const auto player_at = [context](uint32_t index) {
        return load<uint32_t>(context.address + kCtxPlayers + 4 * index);
    };
    uint32_t member[2];                 // the pair
    bool eligible[2] = {false, false};  // whether each may take the ball
    const auto member_side = [&member](uint32_t k) {
        return static_cast<int32_t>(load<int8_t>(member[k] + kPlayerSide));
    };

    const uint32_t worldFlag =
        static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(ctx.world() + kWorldFlag)));
    const uint32_t holder = player_at(load<uint32_t>(ctx.state() + kStateHolder));
    const float holderReach = load<float>(load<uint32_t>(holder + kPlayerAi) + kHolderReach);
    const uint32_t team = ctx.team(static_cast<uint8_t>(side));

    member[0] = player_at(load<uint32_t>(team + kTeamMarked));
    const uint32_t partner = static_cast<uint32_t>(call::player_choose_partner(member[0]));
    member[1] = player_at(partner);

    for (uint32_t k = 0; k < 2; ++k) {
        const uint32_t ai = load<uint32_t>(member[k] + kPlayerAi);
        const uint32_t polar = static_cast<uint32_t>(call::player_pair_check_polar_and_intersection(member[k], holder));
        store<uint8_t>(ai + kAiEvaluationA, static_cast<uint8_t>(polar));
        const uint32_t lerp = static_cast<uint32_t>(call::player_pair_check_lerp_and_intersection(member[k], holder));
        store<uint8_t>(ai + kAiEvaluationB, static_cast<uint8_t>(lerp));
        bool canTake = false;
        if (load<int8_t>(ai + kAiEvaluationA) == 0) {
            const int32_t holderSideNow = load<int8_t>(holder + kPlayerSide);
            const int32_t preferred = static_cast<int32_t>(call::player_pick_preferred(member_side(k), holderSideNow));
            if (preferred == member_side(k)) {
                canTake = true;
            } else if (holderReach > load<float>(ai + kAiReach) &&
                       call::player_turn_delta_abs(member[k]) == 1) {
                canTake = true;
            }
        }
        eligible[k] = canTake;
    }

    const int32_t bestSide = call::player_pick_pair_best(member_side(0), member_side(1));
    const uint32_t best = bestSide == member_side(0) ? 0 : 1;
    const uint32_t other = 1 - best;
    // Re-read at every use: the queue routines may change the record.
    const auto holderSide = [holder] { return static_cast<int32_t>(load<int8_t>(holder + kPlayerSide)); };

    const uint32_t state = ctx.state();
    if (load<uint32_t>(state + kStateMode) == 1 &&
        load<uint32_t>(state + kStateSide) == static_cast<uint32_t>(member_side(0))) {
        call::player_event_queue_push(member_side(0), kState8);
        if (best == 0) {
            call::player_event_queue_push_ex(member_side(1), kState11, member_side(0));
        } else if (eligible[1]) {
            call::player_queue_state_event(member_side(1), worldFlag);
        } else if (worldFlag == 1) {
            call::player_event_queue_push_ex(member_side(1), kState10, holderSide());
        } else {
            call::player_event_queue_push(member_side(1), kState8);
        }
    } else {
        if (eligible[best]) {
            call::player_queue_state_event(member_side(best), worldFlag);
        } else if (worldFlag == 1) {
            call::player_event_queue_push_ex(member_side(best), kState10, holderSide());
        } else {
            call::player_event_queue_push(member_side(best), kState8);
        }
        if (!eligible[best] && eligible[other]) {
            call::player_queue_state_event(member_side(other), worldFlag);
        } else {
            call::player_event_queue_push_ex(member_side(other), kState11, member_side(best));
        }
    }

    call::team_send_window_runners(output,
                    static_cast<int32_t>(static_cast<int8_t>(side)));
    call::player_store_pair(output, member_side(best), member_side(other));
}

// The variant of team_assign_pair_roles for the attacking phase. The world flag is worked out first: in match states 6
// and 7 the ball's kind (+125) 10 clears it and 4 sets it, otherwise (and in other states) it is the world flag byte
// being 1. The aim point is the ball's (+88/+92) in state 6 with the flag clear, else the holder's AI target point
// (player_ai_pick_target_point). The marked player and its partner are evaluated against the holder as in
// team_assign_pair_roles (no "state 8" queueing here): the better one gets the state event (when eligible or in
// match mode 1) or state 10 with the holder's side, the other the state event (in mode 1, or when only it is eligible)
// or state 11 with the better one's side. When no window runner was sent (team_send_window_runners), the team-mate
// nearest the lane from the world reference point to the aim point (margin: a fifth of their distance, at least 2)
// is evaluated too and, when free and preferred over the holder, gets the state event. The pair is stored last.
void team_assign_pair_roles_lane(uint32_t output, uint32_t side, ContextPointer context) {
    constexpr uint32_t kCtxBall = 20;  // pointer: the ball record
    constexpr uint32_t kBallKind = 125;  // u8
    constexpr uint32_t kBallAimX = 88, kBallAimZ = 92;  // floats
    constexpr uint32_t kStateCode = 4, kStateAttackMode = 216;  // words of the match state
    constexpr uint32_t kWorldReference = 14488;  // pointer: record with x +8, z +16
    constexpr uint32_t kReferenceX = 8, kReferenceZ = 16;
    constexpr uint32_t kAiTargetX = 576, kAiTargetZ = 580;  // floats
    constexpr uint32_t kAiBusy = 120;  // s8
    constexpr float kMarginDivisor = 5.0f, kMinimumMargin = 2.0f;
    constexpr int32_t kNone = -2;

    const SavedCalleeSavedFloats savedFloats;
    uint32_t member[2];                 // the pair
    bool eligible[2] = {false, false};  // whether each may take the ball
    const MatchContext ctx(context);
    const auto member_side = [&member](uint32_t k) {
        return static_cast<int32_t>(load<int8_t>(member[k] + kPlayerSide));
    };
    const int32_t sideByte = static_cast<int8_t>(side);
    const auto ballKind = [&] { return load<uint8_t>(load<uint32_t>(context.address + kCtxBall) + kBallKind); };
    const auto worldFlagSet = [&] { return load<int8_t>(ctx.world() + kWorldFlag) == 1; };
    // Evaluates a player against the holder into its AI bytes +122/+123.
    const auto evaluate = [](uint32_t player, uint32_t ai, uint32_t holder) {
        const uint32_t polar = static_cast<uint32_t>(call::player_pair_check_polar_and_intersection(player, holder));
        store<uint8_t>(ai + kAiEvaluationA, static_cast<uint8_t>(polar));
        const uint32_t lerp = static_cast<uint32_t>(call::player_pair_check_lerp_and_intersection(player, holder));
        store<uint8_t>(ai + kAiEvaluationB, static_cast<uint8_t>(lerp));
    };

    const uint32_t team = ctx.team(static_cast<uint8_t>(side));
    const uint32_t holder = ctx.player(load<int32_t>(ctx.state() + kStateHolder));
    const float holderReach = load<float>(load<uint32_t>(holder + kPlayerAi) + kHolderReach);

    bool flag;   // the world flag
    const uint32_t stateCode = load<uint32_t>(ctx.state() + kStateCode);
    if (stateCode == 6 || stateCode == 7) {
        flag = ballKind() == 10 ? false : ballKind() == 4 ? true : worldFlagSet();
    } else {
        flag = worldFlagSet();
    }
    const uint32_t worldFlag = flag ? 1 : 0;

    float aimX, aimZ;
    if (load<uint32_t>(ctx.state() + kStateCode) == 6 && !flag) {
        const uint32_t ball = load<uint32_t>(context.address + kCtxBall);
        aimX = load<float>(ball + kBallAimX);
        aimZ = load<float>(ball + kBallAimZ);
    } else {
        const uint32_t holderAi = load<uint32_t>(holder + kPlayerAi);
        call::player_ai_pick_target_point(holder);
        aimX = load<float>(holderAi + kAiTargetX);
        aimZ = load<float>(holderAi + kAiTargetZ);
    }

    const int32_t holderSide = load<int8_t>(holder + kPlayerSide);
    member[0] = ctx.player(load<int32_t>(team + kTeamMarked));
    member[1] = ctx.player(static_cast<int32_t>(call::player_choose_partner(member[0])));

    for (uint32_t k = 0; k < 2; ++k) {
        const uint32_t ai = load<uint32_t>(member[k] + kPlayerAi);
        evaluate(member[k], ai, holder);
        bool canTake = false;
        if (load<int8_t>(ai + kAiEvaluationA) == 0) {
            const int32_t holderSideNow = load<int8_t>(holder + kPlayerSide);
            const int32_t preferred = static_cast<int32_t>(call::player_pick_preferred(member_side(k), holderSideNow));
            if (preferred == member_side(k)) {
                canTake = true;
            } else if (holderReach > load<float>(ai + kAiReach) &&
                       call::player_turn_delta_abs(member[k]) == 1) {
                canTake = true;
            }
        }
        eligible[k] = canTake;
    }

    const int32_t bestSide = call::player_pick_pair_best(member_side(0), member_side(1));
    const uint32_t best = bestSide == member_side(0) ? 0 : 1;
    const uint32_t other = 1 - best;
    const auto attackMode = [&] { return load<uint32_t>(ctx.state() + kStateAttackMode); };

    if (eligible[best] || attackMode() == 1) {
        call::player_queue_state_event(member_side(best), worldFlag);
    } else {
        call::player_event_queue_push_ex(member_side(best), kState10, holderSide);
    }
    if (attackMode() == 1 || (!eligible[best] && eligible[other])) {
        call::player_queue_state_event(member_side(other), worldFlag);
    } else {
        call::player_event_queue_push_ex(member_side(other), kState11, member_side(best));
    }

    if (call::team_send_window_runners(output, sideByte) == 0) {
        const uint32_t reference = load<uint32_t>(ctx.world() + kWorldReference);
        const float distance =
            planar_distance(load<float>(reference + kReferenceX) - aimX, load<float>(reference + kReferenceZ) - aimZ);
        float margin = distance / kMarginDivisor;
        if (kMinimumMargin > margin) margin = kMinimumMargin;
        const uint32_t from = load<uint32_t>(ctx.world() + kWorldReference);
        const int32_t runner = call::player_nearest_in_lane(sideByte, 1, load<float>(from + kReferenceX),
                                                  load<float>(from + kReferenceZ), aimX, aimZ, 0.0f, margin);
        if (runner != kNone && load<int8_t>(load<uint32_t>(ctx.player(runner) + kPlayerAi) + kAiBusy) == 0) {
            const uint32_t runnerPlayer = ctx.player(runner);
            const uint32_t runnerAi = load<uint32_t>(runnerPlayer + kPlayerAi);
            evaluate(runnerPlayer, runnerAi, holder);
            const auto runnerSide = [runnerPlayer] {
                return static_cast<int32_t>(load<int8_t>(runnerPlayer + kPlayerSide));
            };
            if (load<int8_t>(runnerAi + kAiEvaluationA) == 0 &&
                call::player_pick_pair_best(runnerSide(), holderSide) == runnerSide()) {
                call::player_queue_state_event(runnerSide(), worldFlag);
            }
        }
    }
    call::player_store_pair(output, member_side(best), member_side(other));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C1030B0, team_assign_pair_roles, game::player::team_assign_pair_roles)
VS2_GAME_FUNCTION(0x0C10334A, team_assign_pair_roles_lane, game::player::team_assign_pair_roles_lane)
