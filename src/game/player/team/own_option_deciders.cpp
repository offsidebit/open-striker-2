// The side deciders team_dispatch_focus_decision and the side-routine latch choose between (action_code.cpp,
// side_routines.cpp): when the ball's last player belongs to the side, outside and inside clock phase 9, and the pair
// request step that is the latch's fall-back. Each collects the side's neighbours around a point and then hands every
// player of the side an action request (a request table in game memory) or a pairing.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kCollectNeighbours = 0x0C0E1816;  // player_collect_team_neighbours(count, side, flag, x, z)
constexpr uint32_t kSetActionRequest = 0x0C0B5A5A;   // ball_set_action_request(ai, table, a, b)
constexpr uint32_t kRequestWithBit = 0x0C0B5A7E;     // player_request_action_with_bit(ai, table, a, b)
constexpr uint32_t kIndexedAction = 0x0C0B7B92;      // ball_request_indexed_action(index, ai)
constexpr uint32_t kNeighboursAction = 0x0C0B9752;   // ball_request_neighbours_action(side)
constexpr uint32_t kSidesStatePair = 0x0C094848;     // match_sides_state_pair() -> non-zero
constexpr uint32_t kPhaseStatCode = 0x0C113164;      // match_phase_stat_code() -> u8 code
constexpr uint32_t kRandomAbs = 0x0C10AA1C;          // rand_float_abs() -> [0, 1)
constexpr uint32_t kRandomAction = 0x0C0B88F0;       // player_request_random_action(ai)
constexpr uint32_t kPairForDuel = 0x0C0B7F66;        // match_pair_for_duel(player, partner)
constexpr uint32_t kPairRestart = 0x0C0B809C;        // player_request_pair_restart(a, b)
constexpr uint32_t kPairLineUp = 0x0C0B8206;         // player_pair_line_up(a, b)
constexpr uint32_t kPairKindsMatch = 0x0C0BB7F8;     // player_pair_kinds_match(player) -> 1 when they match
constexpr uint32_t kPairWithOpponent = 0x0C0BAE9A;   // player_pair_with_opponent(player) -> non-zero

// Request tables.
constexpr uint32_t kLastBallTable = 0x0C1398C0, kDefaultTable = 0x0C139720, kOwnTable = 0x0C138F30;
constexpr uint32_t kIdleTable = 0x0C139A10, kThirdTableA = 0x0C139940, kThirdTableB = 0x0C1399B0;
constexpr uint32_t kHoldTable = 0x0C1397B0, kMarkTable = 0x0C139CF0;
constexpr uint32_t kSlotTables[] = {0x0C139680, 0x0C1396C0, 0x0C139740, 0x0C1396E0, 0x0C1396A0,
                                    0x0C1396E0, 0x0C139880, 0x0C139720, 0x0C139700, 0x0C139720};
constexpr uint32_t kSlotTableOther = 0x0C139700;
constexpr uint32_t kStatThresholds = 0x0C17B620;  // one word per phase stat code
constexpr uint32_t kLastBallFlag = 0x0C2855CC;    // word

// Match context words and records.
constexpr uint32_t kCtxWorld = 4, kCtxControl = 24;
constexpr uint32_t kCtxClockRecord = 52;
constexpr uint32_t kClockElapsed = 48;
constexpr uint32_t kWorldLastPlayer = 14752;  // word: -2 for none
constexpr uint32_t kWorldBall = 14488;        // pointer: the ball object (x +8, z +16)
constexpr uint32_t kControlChoice = 125;      // u8
constexpr uint32_t kStateFocus = 176;
constexpr uint32_t kOptionsMode = 9;          // u8
constexpr uint32_t kOptionsSide = 35;         // u8
constexpr uint32_t kOptionsEntries = 36, kOptionsEntrySize = 36;
constexpr uint32_t kEntryKind = 8;            // s8: 37 is special
constexpr uint32_t kEntryLevel = 14;          // u8
constexpr uint32_t kEntryFlag = 24;           // s8
constexpr uint32_t kActionCode = 204;         // u8 of the context's action record +28

// Team record.
constexpr uint32_t kTeamFirst = 4, kTeamSecond = 8, kTeamLast = 44;  // player numbers
constexpr uint32_t kTeamReserve = 124;        // s8: 11 minus it is the number of fielded players
constexpr uint32_t kTeamPlayers = 240;        // words: player numbers

// Player and AI records.
constexpr uint32_t kPlayerFlags83 = 83;       // u8
constexpr uint32_t kPlayerOptionsEntry = 15;  // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kAiIndex = 8;              // word
constexpr uint32_t kAiOwnEntry = 12, kAiOtherEntry = 13;  // s8
constexpr uint32_t kAiBusy = 480;             // word
constexpr uint32_t kAiPartner = 500;          // word

constexpr int32_t kNone = -2;

uint32_t ai_of(uint32_t player) { return load<uint32_t>(player + Player::kTeamPointer); }
uint32_t options_entry(uint32_t options, uint32_t index) {
    return options + kOptionsEntries + kOptionsEntrySize * index;
}

}  // namespace

// player_decider_last_ball_player @0C0B99A0: collects seven neighbours of the side around the focus player and gives
// the first seven players of the side the ball action request (22, 3).
void decide_last_ball_player(uint32_t side, ContextPointer context) {
    // r10..r13, pr and one local (the side byte).
    const GuestFrame frame(24);
    const MatchContext ctx(context);
    store<uint8_t>(frame[0], static_cast<uint8_t>(side));
    const uint32_t focus = ctx.player(load<int32_t>(ctx.state() + kStateFocus));
    call_game(kCollectNeighbours, 7, static_cast<int32_t>(load<int8_t>(frame[0])), 1, load<float>(focus + kPlayerX),
              load<float>(focus + kPlayerZ), context);
    const uint32_t sideIndex = load<uint8_t>(frame[0]);
    for (uint32_t index = 0;;) {
        const uint32_t team = ctx.team(static_cast<int32_t>(sideIndex));
        const uint32_t ai = ai_of(ctx.player(load<int32_t>(team + kTeamPlayers + 4 * index)));
        call_game(kSetActionRequest, ai, 0, 22, 3);
        ++index;
        if (static_cast<int32_t>(index) >= 7) break;
        loop_back_edge(0x0C0B99DE);
    }
}

// player_own_option_decider @0C0B788C: outside clock phase 9. A level from the options mode, the focus player's
// entries' level difference and the elapsed time against the phase stat thresholds (5 for mode 2 and for a small
// deficit in mode 1; 0 when ahead; 0-3 when level or one behind, 1-4 two behind, by how many of the thresholds >> 3,
// >> 2, >> 1 the clock has passed) picks the slots of the side's fielded players: from the third level on a player
// without an AI index gets the hold request, the others a slot drawn at random (level / 2 plus a roll below level +
// 4, redrawn while taken, at most (11 - i) / 2 times) whose table gives the request. Then, unless the action code is
// 1 or the mode 2, the neighbours action runs when the sides' state pair asks for it, or while behind before frame
// 1200.
void own_option_decider(uint32_t side, ContextPointer context) {
    // r8..r13, fr15, pr and 72 bytes of locals.
    const GuestFrame frame(104);
    constexpr uint32_t kTries = 0, kTryLimit = 4, kBase = 8, kSide = 12, kCount = 16, kTeamOffset = 20;
    constexpr uint32_t kOptions = 24, kTaken = 28, kSlots = 11;
    const MatchContext ctx(context);
    store<uint8_t>(frame[kSide], static_cast<uint8_t>(side));
    const uint32_t focus = ctx.player(load<int32_t>(ctx.state() + kStateFocus));
    const uint32_t focusAi = ai_of(focus);
    const uint32_t options = context_word(context, kCtxOptions);
    store<uint32_t>(frame[kOptions], options);
    const int32_t lead =
        static_cast<int32_t>(load<uint8_t>(options_entry(options, signed_index(load<int8_t>(focusAi + kAiOtherEntry))) +
                                           kEntryLevel)) -
        static_cast<int32_t>(load<uint8_t>(options_entry(options, signed_index(load<int8_t>(focusAi + kAiOwnEntry))) +
                                           kEntryLevel));
    const uint32_t sideTeam = ctx.team(load<uint8_t>(frame[kSide]));
    store<int32_t>(frame[kCount], -static_cast<int32_t>(load<int8_t>(sideTeam + kTeamReserve)) + 11);
    for (uint32_t word = frame[kTaken]; word < frame[kTaken] + 4 * kSlots; word += 4) {
        loop_back_edge(0x0C0B7912);
        store<uint32_t>(word, 0);
    }

    const auto elapsed = [&] { return load<uint32_t>(context_word(context, kCtxClockRecord) + kClockElapsed); };
    int32_t level;
    const uint8_t mode = load<uint8_t>(context_word(context, kCtxOptions) + kOptionsMode);
    if (mode == 2) {
        level = 5;
    } else if (load<uint8_t>(context_word(context, kCtxOptions) + kOptionsMode) == 1 && lead >= -2 && !(lead > 0)) {
        level = 5;
    } else {
        const uint32_t code = call_game<uint32_t>(kPhaseStatCode, context) & 0xFF;
        const uint32_t threshold = load<uint32_t>(kStatThresholds + 4 * code);
        const uint32_t eighth = threshold >> 3, quarter = threshold >> 2, half = threshold >> 1;
        if (lead >= 1) {
            level = 0;
        } else if (lead == 0 || lead == -1) {
            if (!(elapsed() >= eighth))
                level = 3;
            else if (!(elapsed() >= quarter))
                level = 2;
            else if (!(elapsed() >= half))
                level = 1;
            else
                level = 0;
        } else if (lead != -2) {
            level = 5;
        } else if (!(elapsed() >= eighth)) {
            level = 4;
        } else if (!(elapsed() >= quarter)) {
            level = 3;
        } else if (!(elapsed() >= half)) {
            level = 2;
        } else {
            level = 1;
        }
    }

    call_game(kCollectNeighbours, load<int32_t>(frame[kCount]), static_cast<int32_t>(load<int8_t>(frame[kSide])), 0,
              load<float>(focus + kPlayerX), load<float>(focus + kPlayerZ), context);
    store<int32_t>(frame[kBase], level / 2);
    const float span = static_cast<float>(level + 4);
    store<uint32_t>(frame[kTeamOffset], 4 * static_cast<uint32_t>(load<uint8_t>(frame[kSide])));
    const auto roll = [&] {
        const float value = call_game<float>(kRandomAbs, context) * span;
        return load<int32_t>(frame[kBase]) + static_cast<int32_t>(op_ftrc(value));
    };

    for (int32_t i = 0; i < load<int32_t>(frame[kCount]); ++i) {
        loop_back_edge(0x0C0B79F4);
        const uint32_t team = load<uint32_t>(context.address + kCtxTeams + load<uint32_t>(frame[kTeamOffset]));
        const uint32_t ai = ai_of(ctx.player(load<int32_t>(team + kTeamPlayers + 4 * static_cast<uint32_t>(i))));
        if (load<uint32_t>(ai + kAiIndex) == 0 && level >= 3) {
            call_game(kSetActionRequest, ai, kHoldTable, 0, 6);
            continue;
        }
        int32_t slot = roll();
        store<int32_t>(frame[kTries], 0);
        const int32_t tries = (11 - i) / 2;
        store<int32_t>(frame[kTryLimit], tries);
        if (tries > 0) {
            for (;;) {
                if (load<int32_t>(frame[kTaken] + 4 * static_cast<uint32_t>(slot)) != 1) break;
                slot = roll();
                store<int32_t>(frame[kTries], load<int32_t>(frame[kTries]) + 1);
                if (load<int32_t>(frame[kTries]) >= load<int32_t>(frame[kTryLimit])) break;
                loop_back_edge(0x0C0B7A56);
            }
        }
        store<int32_t>(frame[kTaken] + 4 * static_cast<uint32_t>(slot), 1);
        store<uint32_t>(frame[kTryLimit], 0x0C1396E0);
        store<uint32_t>(frame[kTries], 0x0C139700);
        const uint32_t table = slot >= 0 && slot <= 9 ? kSlotTables[slot] : kSlotTableOther;
        call_game(kSetActionRequest, ai, table, 0, 6);
    }

    if (load<uint8_t>(context_word(context, 28) + kActionCode) == 1) return;
    if (load<uint8_t>(context_word(context, kCtxOptions) + kOptionsMode) == 2) return;
    if (call_game<uint32_t>(kSidesStatePair, context) == 0) {
        if (lead >= 0) return;
        if (load<int32_t>(context_word(context, kCtxClockRecord) + kClockElapsed) >= 1200) return;
    }
    call_game(kNeighboursAction, static_cast<int32_t>(load<int8_t>(frame[kSide])), context);
}

// player_own_option_decider_phase9 @0C0B7C16: in clock phase 9 the side's first player gets the last-ball request
// (the side's own options side, unless the flag 0C2855CC is 1) or the default one while the ball has a last player
// - then choice 1 or 2 of the control record gives mode 2 -, else the own request when the control's choice is the
// side + 1 (mode 1 when the side's entry flag is set) or the idle request. The other players without a busy AI
// record get, by the mode, the indexed action (no choice, or mode 2), the idle request (mode 0) or by their number
// mod 3 the request (0, 24, 3) or one of the third tables (mode 1).
void own_option_decider_phase9(uint32_t side, ContextPointer context) {
    // r8..r13 and pr.
    const GuestFrame frame(28);
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(static_cast<int32_t>(side & 0xFF));
    const uint8_t choice = load<uint8_t>(context_word(context, kCtxControl) + kControlChoice);
    const uint32_t firstAi = ai_of(ctx.player(load<int32_t>(team + kTeamFirst)));
    int32_t mode = 0;
    if (load<int32_t>(context_word(context, kCtxWorld) + kWorldLastPlayer) != kNone) {
        const bool ownSide = load<uint8_t>(context_word(context, kCtxOptions) + kOptionsSide) == (side & 0xFF);
        if (ownSide && load<uint32_t>(kLastBallFlag) != 1)
            call_game(kSetActionRequest, firstAi, kLastBallTable, 0, 6);
        else
            call_game(kSetActionRequest, firstAi, kDefaultTable, 0, 6);
        if (choice == 1 || choice == 2) mode = 2;
    } else if ((side & 0xFF) + 1 == choice) {
        call_game(kSetActionRequest, firstAi, kOwnTable, 0, 6);
        if (load<int8_t>(options_entry(context_word(context, kCtxOptions), side & 0xFF) + kEntryFlag) != 0) mode = 1;
    } else {
        call_game(kSetActionRequest, firstAi, kIdleTable, 0, 6);
        mode = 0;
    }

    for (int32_t number = load<int32_t>(team + kTeamSecond); number <= load<int32_t>(team + kTeamLast); ++number) {
        loop_back_edge(0x0C0B7CF8);
        const uint32_t ai = ai_of(ctx.player(number));
        if (load<uint32_t>(ai + kAiBusy) != 0) continue;
        const uint8_t pick = static_cast<uint8_t>(mode);
        if (choice != 0 && pick == 1) {
            const int32_t third = game_mod(number, 3);
            if (third == 0)
                call_game(kRequestWithBit, ai, 0, 24, 3);
            else if (third == 1)
                call_game(kRequestWithBit, ai, kThirdTableA, 0, 5);
            else
                call_game(kRequestWithBit, ai, kThirdTableB, 0, 5);
        } else if (choice != 0 && pick == 0) {
            call_game(kSetActionRequest, ai, kIdleTable, 0, 6);
        } else {
            call_game(kIndexedAction, load<uint32_t>(ai + kAiIndex), ai);
        }
    }
}

// player_pair_request_step @0C0B8A00: collects the side's fielded players around the ball, then for each of them (by
// position i in the team list): number 0 gets a random action; matching kinds paired with an opponent go to the duel
// pairing with the AI partner; otherwise i = 2 pairs likewise when neither options entry is of kind 37 and the
// pairing succeeds, i = 4 and 6 remember the player, i = 5 restarts and i = 7 lines up the remembered player with
// this one, and the rest get the marking request when their flags +83 have bit 2 - a random action in every other
// case.
void pair_request_step(uint32_t side, ContextPointer context) {
    // r8..r13, pr and 16 bytes of locals.
    const GuestFrame frame(44);
    const MatchContext ctx(context);
    store<uint32_t>(frame[4], 4 * (side & 0xFF));
    const int32_t count = -static_cast<int32_t>(load<int8_t>(ctx.team(static_cast<int32_t>(side & 0xFF)) +
                                                              kTeamReserve)) + 11;
    const uint32_t world = context_word(context, kCtxWorld);
    store<uint32_t>(frame[12], world);
    const uint32_t ball = load<uint32_t>(world + kWorldBall);
    store<uint32_t>(frame[0], ball);
    call_game(kCollectNeighbours, count, side, 0, load<float>(ball + 8), load<float>(ball + 16), context);
    store<uint32_t>(frame[0], kOptionsEntrySize * (side & 0xFF));

    int32_t remembered = kNone;
    for (int32_t i = 0; i < count; ++i) {
        loop_back_edge(0x0C0B8A5A);
        const uint32_t team = load<uint32_t>(context.address + kCtxTeams + load<uint32_t>(frame[4]));
        const int32_t number = load<int32_t>(team + kTeamPlayers + 4 * static_cast<uint32_t>(i));
        const uint32_t player = ctx.player(number);
        const uint32_t ai = ai_of(player);
        const auto randomAction = [&] { call_game(kRandomAction, ai, context); };
        const auto duel = [&] { call_game(kPairForDuel, number, load<uint32_t>(ai + kAiPartner), context); };
        if (number == 0) {
            randomAction();
            continue;
        }
        if (call_game<int32_t>(kPairKindsMatch, player, context) == 1 &&
            call_game<uint32_t>(kPairWithOpponent, player, context) != 0) {
            duel();
            continue;
        }
        if (i == 2) {
            const uint32_t options = context_word(context, kCtxOptions);
            store<uint32_t>(frame[8], options);
            const uint32_t entries = options + kOptionsEntries;
            if (load<int8_t>(entries + load<uint32_t>(frame[0]) + kEntryKind) == 37 ||
                load<int8_t>(entries + kOptionsEntrySize * signed_index(load<int8_t>(player + kPlayerOptionsEntry)) +
                             kEntryKind) == 37 ||
                call_game<uint32_t>(kPairWithOpponent, player, context) == 0)
                randomAction();
            else
                duel();
        } else if (i == 4 || i == 6) {
            remembered = number;
        } else if (i == 5 || i == 7) {
            if (remembered == kNone)
                randomAction();
            else if (number == kNone)
                call_game(kRandomAction, load<uint32_t>(static_cast<uint32_t>(remembered) + Player::kTeamPointer),
                          context);
            else if (i == 5)
                call_game(kPairRestart, remembered, number, context);
            else
                call_game(kPairLineUp, remembered, number, context);
        } else if ((load<uint8_t>(player + kPlayerFlags83) & 4) == 0) {
            randomAction();
        } else {
            call_game(kSetActionRequest, ai, kMarkTable, 0, 6);
        }
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B99A0, player_decider_last_ball_player, game::player::decide_last_ball_player)
VS2_GAME_FUNCTION(0x0C0B788C, player_own_option_decider, game::player::own_option_decider)
VS2_GAME_FUNCTION(0x0C0B7C16, player_own_option_decider_phase9, game::player::own_option_decider_phase9)
VS2_GAME_FUNCTION(0x0C0B8A00, player_pair_request_step, game::player::pair_request_step)
