// Role assignment for two players of a side: the side's marked player (team word +776) and the partner sub_0c10415c
// picks for it. Both are evaluated against the match state's owner (+80, presumably the ball holder; called the holder
// below) into their AI bytes +122/+123,
// the better one of the pair is chosen, and event-queue entries give each its state before the side's formation pass
// (sub_0c103704) runs and the pair is stored for the caller.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// Game routines called through the game's calling convention.
constexpr uint32_t kPartnerIndex = 0x0C10415C;   // player_choose_partner(player) -> player index
constexpr uint32_t kEvaluateA = 0x0C0E3968;      // sub_0c0e3968(player, holder) -> byte
constexpr uint32_t kEvaluateB = 0x0C0E3D12;      // sub_0c0e3d12(player, holder) -> byte
constexpr uint32_t kPickPreferred = 0x0C0E40D4;  // player_pick_preferred(side, holder side) -> side
constexpr uint32_t kTurnDeltaAbs = 0x0C0E38D8;   // player_turn_delta_abs(player) -> 1 when turned
constexpr uint32_t kPickPairBest = 0x0C0E41D4;   // player_pick_pair_best(side, side) -> side
constexpr uint32_t kQueuePush = 0x0C10297A;      // player_event_queue_push(side, state)
constexpr uint32_t kQueuePushEx = 0x0C102A20;    // player_event_queue_push_ex(side, state, extra)
constexpr uint32_t kQueueState = 0x0C1040BA;     // player_queue_state_event(side, mode)
constexpr uint32_t kPlanFormation = 0x0C103704;  // sub_0c103704(output, side)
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
    const auto member_side = [&member](uint32_t k) { return static_cast<int32_t>(load<int8_t>(member(k) + kPlayerSide)); };
    const auto eligible = [&frame](uint32_t k) { return load<uint32_t>(frame[kLocalEligible + 4 * k]); };

    store<uint32_t>(frame[kLocalOutput], output);
    store<uint8_t>(frame[kLocalSide], static_cast<uint8_t>(side));
    store<uint32_t>(frame[kLocalWorldFlag], static_cast<uint32_t>(static_cast<int32_t>(
                                                load<int8_t>(ctx.world() + kWorldFlag))));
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
        if (canTake) store<uint32_t>(load<uint32_t>(frame[kLocalCursor]), 1);
        else store<uint32_t>(frame[kLocalEligible + 4 * k], 0);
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

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C1030B0, team_assign_pair_roles, game::player::team_assign_pair_roles)
