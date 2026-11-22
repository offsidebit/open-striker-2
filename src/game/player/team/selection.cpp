// Choosing between players and guarding the AI state switch.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// Game routines called through the game's calling convention.
constexpr uint32_t kRoleCheck = 0x0C0E4B7C;        // player_role_check_0x11(player) -> 0/1
constexpr uint32_t kPickTargetPoint = 0x0C0E447E;  // player_ai_pick_target_point(player)
constexpr uint32_t kSwitchCheckA = 0x0C0E3968;     // player_pair_check_a(player, other) -> non-zero blocks the switch
constexpr uint32_t kSwitchCheckB = 0x0C0E3D12;     // player_pair_check_b(player, other) -> non-zero blocks the switch
constexpr uint32_t kFindNearest = 0x0C0E1B1A;      // team_find_nearest_excl1(team, excluded, mode, x, z) -> number
constexpr uint32_t kPushListA = 0x0C104CD0;        // player_event_queue2_push(player, code)

constexpr uint32_t kAiHeld = 0xEC;  // u8 in the AI record: 1 while the AI holds the ball

}  // namespace

// Which of two players (by number) is preferred; returns that number. In order:
//  * the same record: `first`;
//  * team-mates: a holder (+0xEC) that is the context's current player ([context+0x10]+0x10) wins;
//  * the role check (player_role_check_0x11) decides when exactly one passes it; the one that fails is preferred;
//  * both holders: the smaller hold count (+0x354) wins, then the smaller distance (+0x220) - `second` on a tie;
//  * otherwise, after picking both target points: the smaller target word (+0x248) wins - on equal words the
//    smaller AI distance (+0x250), `first` on a tie; with different words `second` wins unless `first`'s is smaller.
uint32_t player_pick_preferred(uint32_t first, uint32_t second, ContextPointer context) {
    constexpr uint32_t kContextCurrent = 0x10, kCurrentNumber = 0x10;  // pointer in the context, word in it
    constexpr uint32_t kRecordTeam = 0x0E;   // s8 in the player record
    constexpr uint32_t kAiHoldCount = 0x354;  // word
    constexpr uint32_t kAiReach = 0x220;      // float
    constexpr uint32_t kAiPointWord = 0x248;  // word
    constexpr uint32_t kAiDistance = 0x250;   // float
    constexpr uint32_t kFrameBytes = 32;      // r8-r13, pr and 4 bytes of locals
    const MatchContext ctx(context);
    const uint32_t firstPlayer = ctx.player(static_cast<int32_t>(first));
    const uint32_t secondPlayer = ctx.player(static_cast<int32_t>(second));
    const uint32_t firstAi = load<uint32_t>(firstPlayer + Player::kTeamPointer);
    const uint32_t secondAi = load<uint32_t>(secondPlayer + Player::kTeamPointer);
    if (firstPlayer == secondPlayer) return first;
    const auto current = [&]() { return load<uint32_t>(load<uint32_t>(context.address + kContextCurrent) + kCurrentNumber); };

    if (load<int8_t>(firstPlayer + kRecordTeam) == load<int8_t>(secondPlayer + kRecordTeam)) {
        if (load<uint8_t>(firstAi + kAiHeld) == 1 && current() == first) return first;
        if (load<uint8_t>(secondAi + kAiHeld) == 1 && current() == second) return second;
    }
    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[0], call_game<uint32_t>(kRoleCheck, firstPlayer));
    const uint32_t secondRole = call_game<uint32_t>(kRoleCheck, secondPlayer);
    if (load<uint32_t>(frame[0]) == 0 && secondRole == 1) return first;
    if (load<uint32_t>(frame[0]) == 1 && secondRole == 0) return second;

    if (load<uint8_t>(firstAi + kAiHeld) == 1 && load<uint8_t>(secondAi + kAiHeld) == 1) {
        const auto count = [](uint32_t ai) { return static_cast<int32_t>(load<uint32_t>(ai + kAiHoldCount)); };
        if (count(firstAi) < count(secondAi)) return first;
        if (count(firstAi) > count(secondAi)) return second;
        return load<float>(secondAi + kAiReach) > load<float>(firstAi + kAiReach) ? first : second;
    }
    call_game<void>(kPickTargetPoint, firstPlayer);
    call_game<void>(kPickTargetPoint, secondPlayer);
    const uint32_t firstWord = load<uint32_t>(firstAi + kAiPointWord);
    if (firstWord == load<uint32_t>(secondAi + kAiPointWord)) {
        return load<float>(firstAi + kAiDistance) > load<float>(secondAi + kAiDistance) ? second : first;
    }
    return static_cast<int32_t>(load<uint32_t>(firstAi + kAiPointWord)) >=
                   static_cast<int32_t>(load<uint32_t>(secondAi + kAiPointWord))
               ? second
               : first;
}

// Whether the AI may switch to state `index` (it then returns 1; the caller makes the switch). Only during play
// (state record word 0 clear), for a different state than the current one (+0x3C4), while the state's +0x58 and
// +0x5C agree and the AI holds the ball (+0xEC) or its +0x22C is 1. By current state: 2 needs the AI to be the
// state's selected player (+0xE0 against the AI's number +0x04); 6 needs it to be the team's (+0x330); 3 and 4 need
// the selection and both checks against the state's player +0x50 to pass; 5 needs the first check to pass.
int32_t player_try_switch_state(uint32_t ai, int32_t index, ContextPointer context) {
    constexpr uint32_t kAiState = 0x3C4;        // u8
    constexpr uint32_t kAiNumber = 0x04;        // word
    constexpr uint32_t kAiAlternate = 0x22C;    // s8
    constexpr uint32_t kAiTeamByte = 0x0C;      // s8
    constexpr uint32_t kStatePhase = 0x00;      // word: non-zero outside play
    constexpr uint32_t kStateMarkA = 0x58, kStateMarkB = 0x5C;
    constexpr uint32_t kStateSelected = 0xE0;   // word: player number
    constexpr uint32_t kStatePlayer = 0x50;     // word: player number
    constexpr uint32_t kTeamSelected = 0x330;   // word in the team record
    constexpr uint32_t kFrameBytes = 12;        // r13, pr and 4 bytes of locals
    const MatchContext ctx(context);
    const uint32_t state = ctx.state();
    if (load<uint32_t>(state + kStatePhase) != 0) return 0;
    if (static_cast<uint32_t>(load<uint8_t>(ai + kAiState)) == static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(index)))) {
        return 0;
    }
    if (load<uint32_t>(state + kStateMarkA) != load<uint32_t>(state + kStateMarkB)) return 0;
    if (load<uint8_t>(ai + kAiHeld) != 1 && load<int8_t>(ai + kAiAlternate) != 1) return 0;
    const uint32_t team = ctx.team(load<int8_t>(ai + kAiTeamByte));
    const GuestFrame frame(kFrameBytes);
    const auto state_player = [&](uint32_t record) {
        return ctx.player(static_cast<int32_t>(load<uint32_t>(record + kStatePlayer)));
    };
    switch (load<uint8_t>(ai + kAiState)) {
        case 2:
            return load<uint32_t>(ctx.state() + kStateSelected) == load<uint32_t>(ai + kAiNumber) ? 1 : 0;
        case 6:
            return load<uint32_t>(team + kTeamSelected) == load<uint32_t>(ai + kAiNumber) ? 1 : 0;
        case 3:
        case 4: {
            const uint32_t current = ctx.state();
            store<uint32_t>(frame[0], current);
            if (load<uint32_t>(current + kStateSelected) != load<uint32_t>(ai + kAiNumber)) return 0;
            if (call_game<int32_t>(kSwitchCheckA, load<uint32_t>(ai), state_player(load<uint32_t>(frame[0]))) != 0) {
                return 0;
            }
            if (call_game<int32_t>(kSwitchCheckB, load<uint32_t>(ai), state_player(ctx.state())) != 0) return 0;
            return 1;
        }
        case 5:
            return call_game<int32_t>(kSwitchCheckA, load<uint32_t>(ai), state_player(ctx.state())) != 0 ? 0 : 1;
        default:
            return 0;
    }
}

// Looks for a team-mate near (x, z) to hand over to: asks team_find_nearest_excl1 (mode 1) up to twice, excluding
// the previous answer, and returns the first candidate whose AI value +0x94 exceeds the player's when its +0xD6 is
// clear (-2 when none qualifies). The search stops at once on the player itself or the context's excluded number
// ([context+0x14]+0x7E).
int32_t player_find_slot_by_probe(uint32_t player, float x, float z, ContextPointer context) {
    constexpr uint32_t kRecordTeam = 0x0E, kRecordNumber = 0x0C;  // s8 in the player record
    constexpr uint32_t kContextMatch = 0x14, kMatchExcluded = 0x7E;  // pointer in the context, s8 in it
    constexpr uint32_t kAiValue = 0x94;   // float
    constexpr uint32_t kAiBlocked = 0xD6;  // s8
    constexpr uint32_t kNoneWord = 0xFFFFFFFE;
    constexpr int32_t kAttempts = 2;
    constexpr uint32_t kMode = 1;
    constexpr uint32_t kFrameBytes = 36;  // r8-r13, fr14, fr15 and pr
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const uint32_t ai = load<uint32_t>(player + Player::kTeamPointer);
    uint32_t excluded = kNoneWord;
    for (int32_t attempt = 0; attempt < kAttempts; ++attempt) {
        const uint32_t candidate = call_game<uint32_t>(
            kFindNearest, static_cast<int32_t>(load<int8_t>(player + kRecordTeam)), excluded, kMode, x, z);
        if (candidate == static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kRecordNumber)))) break;
        const uint32_t match = load<uint32_t>(context.address + kContextMatch);
        if (candidate == static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(match + kMatchExcluded)))) break;
        const uint32_t candidateAi = load<uint32_t>(ctx.player(static_cast<int32_t>(candidate)) + Player::kTeamPointer);
        if (load<float>(candidateAi + kAiValue) > load<float>(ai + kAiValue)) {
            return load<int8_t>(candidateAi + kAiBlocked) != 0 ? static_cast<int32_t>(kNoneWord)
                                                               : static_cast<int32_t>(candidate);
        }
        excluded = candidate;
    }
    return static_cast<int32_t>(kNoneWord);
}

// Queues event 6 on list A for the state's player +0x3C when the state's player +0x50 is not the first player
// (+0x04) of the team with index `teamIndex`.
void player_queue_event6_if_changed(uint32_t teamIndex, ContextPointer context) {
    constexpr uint32_t kStatePlayer = 0x50, kStateEventPlayer = 0x3C;
    constexpr uint32_t kTeamFirstPlayer = 0x04;
    constexpr uint32_t kEventCode = 6;
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(static_cast<int32_t>(teamIndex & 0xFF));
    if (load<uint32_t>(ctx.state() + kStatePlayer) == load<uint32_t>(team + kTeamFirstPlayer)) return;
    call_game<void>(kPushListA, load<uint32_t>(ctx.state() + kStateEventPlayer), kEventCode);  // a tail jump
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E40D4, player_pick_preferred, game::player::player_pick_preferred)
VS2_GAME_FUNCTION(0x0C0E4A44, player_try_switch_state, game::player::player_try_switch_state)
VS2_GAME_FUNCTION(0x0C105BD6, player_find_slot_by_probe, game::player::player_find_slot_by_probe)
VS2_GAME_FUNCTION(0x0C1055E2, player_queue_event6_if_changed, game::player::player_queue_event6_if_changed)
