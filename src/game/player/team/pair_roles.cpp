// Role assignment for two players of a side: the side's marked player (team word +776) and the partner sub_0c10415c
// picks for it. Both are evaluated against the match state's owner (+80, presumably the ball holder; called the holder
// below) into their AI bytes +122/+123,
// the better one of the pair is chosen, and event-queue entries give each its state before the side's formation pass
// (sub_0c103704) runs and the pair is stored for the caller.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"
#include "player/zones/planar.h"

namespace vs2::game::player {
namespace {

// Game routines called through the game's calling convention.
constexpr uint32_t kPartnerIndex = 0x0C10415C;   // player_choose_partner(player) -> player index
constexpr uint32_t kEvaluateA = 0x0C0E3968;      // player_pair_check_polar_and_intersection(player, holder) -> byte
constexpr uint32_t kEvaluateB = 0x0C0E3D12;      // player_pair_check_lerp_and_intersection(player, holder) -> byte
constexpr uint32_t kPickPreferred = 0x0C0E40D4;  // player_pick_preferred(side, holder side) -> side
constexpr uint32_t kTurnDeltaAbs = 0x0C0E38D8;   // player_turn_delta_abs(player) -> 1 when turned
constexpr uint32_t kPickPairBest = 0x0C0E41D4;   // player_pick_pair_best(side, side) -> side
constexpr uint32_t kQueuePush = 0x0C10297A;      // player_event_queue_push(side, state)
constexpr uint32_t kQueuePushEx = 0x0C102A20;    // player_event_queue_push_ex(side, state, extra)
constexpr uint32_t kQueueState = 0x0C1040BA;     // player_queue_state_event(side, mode)
constexpr uint32_t kPlanFormation = 0x0C103704;  // team_send_window_runners(output, side)
constexpr uint32_t kStorePair = 0x0C10413A;      // player_store_pair(output, first, second)

// Saved r8..r13, fr15 and pr, plus 48 bytes of locals.
constexpr uint32_t kFrameBytes = 6 * 4 + 4 + 4 + 48;
constexpr uint32_t kLocalFirstSlot = 0;   // word: address of the pair's first entry
constexpr uint32_t kLocalSecondSlot = 4;  // word: address of its second entry
constexpr uint32_t kLocalWorldFlag = 8;   // word
constexpr uint32_t kLocalCursor = 12;     // word: address of the current eligibility word
constexpr uint32_t kLocalSide = 16;       // byte
constexpr uint32_t kLocalOutput = 20;     // word
constexpr uint32_t kLocalEligible = 24;   // two words: 1 when the member may take the ball
constexpr uint32_t kLocalAi = 32;         // two words: the members' AI records
constexpr uint32_t kLocalPair = 40;       // two words: the members (player records)

constexpr uint32_t kCtxPlayers = 196;
constexpr uint32_t kStateMode = 4, kStateHolder = 80, kStateSide = 192;  // words of the match state
constexpr uint32_t kWorldFlag = 14680;  // s8
constexpr uint32_t kTeamMarked = 776;   // word: player index
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kPlayerSide = 12;    // s8
constexpr uint32_t kAiEvaluationA = 122, kAiEvaluationB = 123;  // bytes
constexpr uint32_t kAiReach = 248;      // float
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
    const GuestFrame frame(kFrameBytes);
    const auto member = [&frame](uint32_t k) { return load<uint32_t>(frame[kLocalPair + 4 * k]); };
    const auto member_side = [&member](uint32_t k) {
        return static_cast<int32_t>(load<int8_t>(member(k) + kPlayerSide));
    };
    const auto eligible = [&frame](uint32_t k) { return load<uint32_t>(frame[kLocalEligible + 4 * k]); };

    store<uint32_t>(frame[kLocalOutput], output);
    store<uint8_t>(frame[kLocalSide], static_cast<uint8_t>(side));
    store<uint32_t>(frame[kLocalWorldFlag],
                    static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(ctx.world() + kWorldFlag))));
    const uint32_t holder = player_at(load<uint32_t>(ctx.state() + kStateHolder));
    const float holderReach = load<float>(load<uint32_t>(holder + kPlayerAi) + kHolderReach);
    const uint32_t team = ctx.team(load<uint8_t>(frame[kLocalSide]));

    store<uint32_t>(frame[kLocalFirstSlot], frame[kLocalPair]);
    store<uint32_t>(frame[kLocalPair], player_at(load<uint32_t>(team + kTeamMarked)));
    store<uint32_t>(frame[kLocalSecondSlot], frame[kLocalPair + 4]);
    {
        // The second entry's address is pushed across the call and the partner is stored through it.
        const PushedWords saved{frame[kLocalPair + 4]};
        const uint32_t partner = call_game<uint32_t>(kPartnerIndex, member(0));
        store<uint32_t>(load<uint32_t>(saved[0]), player_at(partner));
    }

    store<uint32_t>(frame[kLocalCursor], frame[kLocalEligible]);
    for (uint32_t k = 0; k < 2; ++k) {
        store<uint32_t>(frame[kLocalAi + 4 * k], load<uint32_t>(member(k) + kPlayerAi));
        // Each evaluation's destination is pushed across the call and stored through after it.
        {
            const PushedWords saved{load<uint32_t>(frame[kLocalAi + 4 * k]) + kAiEvaluationA};
            const uint32_t value = call_game<uint32_t>(kEvaluateA, member(k), holder);
            store<uint8_t>(load<uint32_t>(saved[0]), static_cast<uint8_t>(value));
        }
        {
            const PushedWords saved{load<uint32_t>(frame[kLocalAi + 4 * k]) + kAiEvaluationB};
            const uint32_t value = call_game<uint32_t>(kEvaluateB, member(k), holder);
            store<uint8_t>(load<uint32_t>(saved[0]), static_cast<uint8_t>(value));
        }
        bool canTake = false;
        if (load<int8_t>(load<uint32_t>(frame[kLocalAi + 4 * k]) + kAiEvaluationA) == 0) {
            const int32_t holderSideNow = load<int8_t>(holder + kPlayerSide);
            const int32_t preferred = call_game<int32_t>(kPickPreferred, member_side(k), holderSideNow);
            if (preferred == member_side(k)) {
                canTake = true;
            } else if (holderReach > load<float>(load<uint32_t>(frame[kLocalAi + 4 * k]) + kAiReach) &&
                       call_game<int32_t>(kTurnDeltaAbs, member(k)) == 1) {
                canTake = true;
            }
        }
        if (canTake)
            store<uint32_t>(load<uint32_t>(frame[kLocalCursor]), 1);
        else
            store<uint32_t>(frame[kLocalEligible + 4 * k], 0);
        store<uint32_t>(frame[kLocalCursor], load<uint32_t>(frame[kLocalCursor]) + 4);
    }

    const int32_t bestSide = call_game<int32_t>(kPickPairBest, member_side(0), member_side(1));
    const uint32_t best = bestSide == member_side(0) ? 0 : 1;
    const uint32_t other = 1 - best;
    // Both are re-read at every use: the queue routines may change the records.
    const auto worldFlag = [&frame] { return load<uint32_t>(frame[kLocalWorldFlag]); };
    const auto holderSide = [holder] { return static_cast<int32_t>(load<int8_t>(holder + kPlayerSide)); };

    const uint32_t state = ctx.state();
    if (load<uint32_t>(state + kStateMode) == 1 &&
        load<uint32_t>(state + kStateSide) == static_cast<uint32_t>(member_side(0))) {
        call_game<void>(kQueuePush, member_side(0), kState8);
        if (best == 0) {
            call_game<void>(kQueuePushEx, member_side(1), kState11, member_side(0));
        } else if (eligible(1) == 1) {
            call_game<void>(kQueueState, member_side(1), worldFlag());
        } else if (worldFlag() == 1) {
            call_game<void>(kQueuePushEx, member_side(1), kState10, holderSide());
        } else {
            call_game<void>(kQueuePush, member_side(1), kState8);
        }
    } else {
        if (eligible(best) == 1) {
            call_game<void>(kQueueState, member_side(best), worldFlag());
        } else if (worldFlag() == 1) {
            call_game<void>(kQueuePushEx, member_side(best), kState10, holderSide());
        } else {
            call_game<void>(kQueuePush, member_side(best), kState8);
        }
        if (eligible(best) == 0 && eligible(other) == 1) {
            call_game<void>(kQueueState, member_side(other), worldFlag());
        } else {
            call_game<void>(kQueuePushEx, member_side(other), kState11, member_side(best));
        }
    }

    call_game<void>(kPlanFormation, load<uint32_t>(frame[kLocalOutput]),
                    static_cast<int32_t>(load<int8_t>(frame[kLocalSide])));
    call_game<void>(kStorePair, load<uint32_t>(frame[kLocalOutput]), member_side(best), member_side(other));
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
    constexpr uint32_t kPickTargetPoint = 0x0C0E447E;  // player_ai_pick_target_point(player): fills the AI's +0x240
    constexpr uint32_t kWindowRunners = 0x0C103704;    // team_send_window_runners(output, side) -> 1 when sent
    constexpr uint32_t kNearestInLane = 0x0C0E1936;    // player_nearest_in_lane(side, 1, x0, z0, x1, z1, 0, margin)
    constexpr uint32_t kFrameBytes = 96;  // r8-r13, fr13-fr15, pr and 56 bytes of locals
    // Word 0 holds the team, then the clearing cursor into the eligibility words, the pair's address, the world
    // reference and the lane runner's AI record; word 4 is the setting cursor.
    constexpr uint32_t kLocalScratch = 0, kLocalCursorSet = 4;
    constexpr uint32_t kLocalWorldFlag = 8, kLocalSide = 12, kLocalHolderSide = 16, kLocalOutput = 20;
    constexpr uint32_t kLocalEligible = 32, kLocalAi = 40, kLocalPair = 48;  // two words each
    constexpr uint32_t kCtxBall = 20;                      // pointer: the ball record
    constexpr uint32_t kBallKind = 125;                    // u8
    constexpr uint32_t kBallAimX = 88, kBallAimZ = 92;     // floats
    constexpr uint32_t kStateCode = 4, kStateAttackMode = 216;  // words of the match state
    constexpr uint32_t kWorldReference = 14488;            // pointer: record with x +8, z +16
    constexpr uint32_t kReferenceX = 8, kReferenceZ = 16;
    constexpr uint32_t kAiTargetX = 576, kAiTargetZ = 580;  // floats
    constexpr uint32_t kAiBusy = 120;                       // s8
    constexpr float kMarginDivisor = 5.0f, kMinimumMargin = 2.0f;
    constexpr int32_t kNone = -2;

    const SavedCalleeSavedFloats savedFloats;
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const auto member = [&frame](uint32_t k) { return load<uint32_t>(frame[kLocalPair + 4 * k]); };
    const auto member_side = [&member](uint32_t k) {
        return static_cast<int32_t>(load<int8_t>(member(k) + kPlayerSide));
    };
    const auto eligible = [&frame](uint32_t k) { return load<uint32_t>(frame[kLocalEligible + 4 * k]); };
    const auto worldFlag = [&frame] { return load<uint32_t>(frame[kLocalWorldFlag]); };
    const auto holderSide = [&frame] { return load<int32_t>(frame[kLocalHolderSide]); };
    const auto sideByte = [&frame] { return static_cast<int32_t>(load<int8_t>(frame[kLocalSide])); };
    const auto ballKind = [&] { return load<uint8_t>(load<uint32_t>(context.address + kCtxBall) + kBallKind); };
    const auto worldFlagSet = [&] { return load<int8_t>(ctx.world() + kWorldFlag) == 1; };
    // Evaluates a player against the holder into its AI bytes +122/+123; each destination is pushed across the call.
    const auto evaluate = [](uint32_t player, uint32_t ai, uint32_t holder) {
        {
            const PushedWords saved{ai + kAiEvaluationA};
            const uint32_t value = call_game<uint32_t>(kEvaluateA, player, holder);
            store<uint8_t>(load<uint32_t>(saved[0]), static_cast<uint8_t>(value));
        }
        const PushedWords saved{ai + kAiEvaluationB};
        const uint32_t value = call_game<uint32_t>(kEvaluateB, player, holder);
        store<uint8_t>(load<uint32_t>(saved[0]), static_cast<uint8_t>(value));
    };

    store<uint32_t>(frame[kLocalOutput], output);
    store<uint8_t>(frame[kLocalSide], static_cast<uint8_t>(side));
    const uint32_t team = ctx.team(load<uint8_t>(frame[kLocalSide]));
    store<uint32_t>(frame[kLocalScratch], team);
    const uint32_t holder = ctx.player(load<int32_t>(ctx.state() + kStateHolder));
    const float holderReach = load<float>(load<uint32_t>(holder + kPlayerAi) + kHolderReach);

    bool flag;
    const uint32_t stateCode = load<uint32_t>(ctx.state() + kStateCode);
    if (stateCode == 6 || stateCode == 7) {
        flag = ballKind() == 10 ? false : ballKind() == 4 ? true : worldFlagSet();
    } else {
        flag = worldFlagSet();
    }
    store<uint32_t>(frame[kLocalWorldFlag], flag ? 1 : 0);

    float aimX, aimZ;
    if (load<uint32_t>(ctx.state() + kStateCode) == 6 && load<uint32_t>(frame[kLocalWorldFlag]) == 0) {
        const uint32_t ball = load<uint32_t>(context.address + kCtxBall);
        aimX = load<float>(ball + kBallAimX);
        aimZ = load<float>(ball + kBallAimZ);
    } else {
        const uint32_t holderAi = load<uint32_t>(holder + kPlayerAi);
        call_game(kPickTargetPoint, holder);
        aimX = load<float>(holderAi + kAiTargetX);
        aimZ = load<float>(holderAi + kAiTargetZ);
    }

    store<int32_t>(frame[kLocalHolderSide], load<int8_t>(holder + kPlayerSide));
    store<uint32_t>(frame[kLocalCursorSet], frame[kLocalPair]);
    const uint32_t savedTeam = load<uint32_t>(frame[kLocalScratch]);
    store<uint32_t>(frame[kLocalPair], ctx.player(load<int32_t>(savedTeam + kTeamMarked)));
    const uint32_t first = load<uint32_t>(load<uint32_t>(frame[kLocalCursorSet]));
    const uint32_t partner = call_game<uint32_t>(kPartnerIndex, first);
    store<uint32_t>(frame[kLocalPair + 4], ctx.player(static_cast<int32_t>(partner)));

    store<uint32_t>(frame[kLocalScratch], frame[kLocalEligible]);
    store<uint32_t>(frame[kLocalCursorSet], frame[kLocalEligible]);
    for (uint32_t k = 0; k < 2; ++k) {
        store<uint32_t>(frame[kLocalAi + 4 * k], load<uint32_t>(member(k) + kPlayerAi));
        evaluate(member(k), load<uint32_t>(frame[kLocalAi + 4 * k]), holder);
        bool canTake = false;
        if (load<int8_t>(load<uint32_t>(frame[kLocalAi + 4 * k]) + kAiEvaluationA) == 0) {
            const int32_t holderSideNow = load<int8_t>(holder + kPlayerSide);
            const int32_t preferred = call_game<int32_t>(kPickPreferred, member_side(k), holderSideNow);
            if (preferred == member_side(k)) {
                canTake = true;
            } else if (holderReach > load<float>(load<uint32_t>(frame[kLocalAi + 4 * k]) + kAiReach) &&
                       call_game<int32_t>(kTurnDeltaAbs, member(k)) == 1) {
                canTake = true;
            }
        }
        if (canTake)
            store<uint32_t>(load<uint32_t>(frame[kLocalCursorSet]), 1);
        else
            store<uint32_t>(load<uint32_t>(frame[kLocalScratch]), 0);
        store<uint32_t>(frame[kLocalScratch], load<uint32_t>(frame[kLocalScratch]) + 4);
        store<uint32_t>(frame[kLocalCursorSet], load<uint32_t>(frame[kLocalCursorSet]) + 4);
    }

    store<uint32_t>(frame[kLocalScratch], frame[kLocalPair]);
    const int32_t bestSide = call_game<int32_t>(kPickPairBest, member_side(0), member_side(1));
    const uint32_t best = bestSide == member_side(0) ? 0 : 1;
    const uint32_t other = 1 - best;
    const auto attackMode = [&] { return load<uint32_t>(ctx.state() + kStateAttackMode); };

    if (eligible(best) == 1 || attackMode() == 1) {
        call_game<void>(kQueueState, member_side(best), worldFlag());
    } else {
        call_game<void>(kQueuePushEx, member_side(best), kState10, holderSide());
    }
    if (attackMode() == 1 || (eligible(best) == 0 && eligible(other) == 1)) {
        call_game<void>(kQueueState, member_side(other), worldFlag());
    } else {
        call_game<void>(kQueuePushEx, member_side(other), kState11, member_side(best));
    }

    if (call_game<int32_t>(kWindowRunners, load<uint32_t>(frame[kLocalOutput]), sideByte()) == 0) {
        const uint32_t reference = load<uint32_t>(ctx.world() + kWorldReference);
        const float distance =
            planar_distance(load<float>(reference + kReferenceX) - aimX, load<float>(reference + kReferenceZ) - aimZ);
        float margin = distance / kMarginDivisor;
        if (kMinimumMargin > margin) margin = kMinimumMargin;
        const uint32_t from = load<uint32_t>(ctx.world() + kWorldReference);
        store<uint32_t>(frame[kLocalScratch], from);
        const int32_t runner = call_game<int32_t>(kNearestInLane, sideByte(), 1, load<float>(from + kReferenceX),
                                                  load<float>(from + kReferenceZ), aimX, aimZ, 0.0f, margin);
        if (runner != kNone && load<int8_t>(load<uint32_t>(ctx.player(runner) + kPlayerAi) + kAiBusy) == 0) {
            const uint32_t runnerPlayer = ctx.player(runner);
            store<uint32_t>(frame[kLocalScratch], load<uint32_t>(runnerPlayer + kPlayerAi));
            evaluate(runnerPlayer, load<uint32_t>(frame[kLocalScratch]), holder);
            const auto runnerSide = [runnerPlayer] {
                return static_cast<int32_t>(load<int8_t>(runnerPlayer + kPlayerSide));
            };
            if (load<int8_t>(load<uint32_t>(frame[kLocalScratch]) + kAiEvaluationA) == 0 &&
                call_game<int32_t>(kPickPairBest, runnerSide(), holderSide()) == runnerSide()) {
                call_game<void>(kQueueState, runnerSide(), worldFlag());
            }
        }
    }
    call_game<void>(kStorePair, load<uint32_t>(frame[kLocalOutput]), member_side(best), member_side(other));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C1030B0, team_assign_pair_roles, game::player::team_assign_pair_roles)
VS2_GAME_FUNCTION(0x0C10334A, team_assign_pair_roles_lane, game::player::team_assign_pair_roles_lane)
