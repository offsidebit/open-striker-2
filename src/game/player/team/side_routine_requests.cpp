// Three of the side routines the once-per-frame dispatchers of side_routines.cpp hand a side to: each walks the
// side's players and gives every player's ball AI record (+3328) an action request through ball_set_action_request
// (ai, table, a, b), with the table and parameters chosen per player. What the tables encode is not established.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSetActionRequest = 0x0C0B5A5A;    // ball_set_action_request(ai, table, a, b)
constexpr uint32_t kCollectNeighbours = 0x0C0E1816;   // player_collect_team_neighbours(count, side, 0, x, z)
constexpr uint32_t kRandFloatAbs = 0x0C10AA1C;        // rand_float_abs() -> [0, 1)

// Match context (r14).
constexpr uint32_t kCtxWorld = 4, kCtxState = 8, kCtxOptions = 12, kCtxClock = 52;
constexpr uint32_t kCtxTeams = 76;                    // team record pointers by side
constexpr uint32_t kCtxPlayers = 196;                 // player record pointers by player number

constexpr uint32_t kWorldBall = 14488;                // world: pointer to the ball's current sample (x +8, z +16)
constexpr uint32_t kSampleX = 8, kSampleZ = 16;
constexpr uint32_t kStateHolder = 176;                // match state: the player number holding the play
constexpr uint32_t kClockMode = 8;                    // s16 of the clock record
constexpr uint32_t kOptionsSides = 36, kOptionsSideSize = 36, kOptionsFlag = 24;  // byte per side

// Team record.
constexpr uint32_t kTeamFirst = 4, kTeamLast = 44;    // words: player number range (first also starts a list)
constexpr uint32_t kTeamShortBy = 124;                // s8: players missing from the 11
constexpr uint32_t kTeamFlag = 192;                   // s8
constexpr uint32_t kTeamNeighbours = 240;             // words: player numbers collected by player_collect_team_neighbours

// Player record and ball AI record.
constexpr uint32_t kPlayerSide = 12;                  // s8
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kAiFlags = 180;
constexpr uint32_t kAiMarked = 500;                   // word: a player number

constexpr uint32_t kHoldPending = 0x0C25B77C;         // word
constexpr uint32_t kHolderIndex = 0x0C2E6764;         // word: a player number, -2 for none
constexpr uint32_t kNoHolder = static_cast<uint32_t>(-2);

uint32_t ctx_word(ContextPointer context, uint32_t offset) { return load<uint32_t>(context.address + offset); }

uint32_t team_of(ContextPointer context, uint32_t side) {
    return load<uint32_t>(context.address + kCtxTeams + 4 * (side & 0xFF));
}

uint32_t ai_of_player(ContextPointer context, uint32_t number) {
    return load<uint32_t>(load<uint32_t>(context.address + kCtxPlayers + 4 * number) + kPlayerAi);
}

void request(uint32_t ai, uint32_t table, uint32_t a, uint32_t b) {
    call_game<void>(kSetActionRequest, ai, table, a, b);
}

}  // namespace

// ball_rt_struct_copy_request (side): collects 11 - (team +124) neighbours of the ball for the side
// (player_collect_team_neighbours into the team's list +240), then gives each collected player but the one marked by
// the holder (0C2E6764) an action request: the holder's side while a hold is pending (0C25B77C) gets 13/5, the play
// holder (match state +176) gets 0/6 - both from a four-entry table picked by the player's side byte (or 0x0C139C80
// when the AI flags +180 have 36) when the side's option flag is set, else 0x0C139A20 - and everyone else a fixed
// table by list position and clock mode.
void ball_rt_struct_copy_request(uint32_t side, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 68;  // six registers, pr and 40 bytes of locals
    constexpr uint32_t kLocalOptions = 0, kLocalSide = 4, kLocalHolder = 8, kLocalCount = 12, kLocalHolderOffset = 16;
    constexpr uint32_t kLocalWorld = 20, kLocalTable = 24, kTableBytes = 16;
    constexpr uint32_t kFlaggedTable = 0x0C139C80, kPlainTable = 0x0C139A20;
    constexpr uint32_t kHoldTables = 0x0C139FA0, kHolderTables = 0x0C139FB0;
    constexpr uint32_t kFlagsBits = 36;
    constexpr uint32_t kModeTableA = 0x0C139E70, kModeTableB = 0x0C139F30;
    constexpr uint32_t kTableC = 0x0C139A90, kTableD = 0x0C139C40, kTableE = 0x0C139C20;
    constexpr int16_t kClockMode1 = 1;
    constexpr int32_t kTeamSize = 11;

    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[kLocalHolder], load<uint32_t>(kHolderIndex));
    store<uint32_t>(frame[kLocalSide], 4 * (side & 0xFF));
    const uint32_t team = load<uint32_t>(context.address + kCtxTeams + load<uint32_t>(frame[kLocalSide]));
    store<int32_t>(frame[kLocalCount], kTeamSize - load<int8_t>(team + kTeamShortBy));
    store<uint32_t>(frame[kLocalWorld], ctx_word(context, kCtxWorld));
    const uint32_t ball = load<uint32_t>(load<uint32_t>(frame[kLocalWorld]) + kWorldBall);
    store<uint32_t>(frame[kLocalOptions], ball);
    call_game<void>(kCollectNeighbours, load<uint32_t>(frame[kLocalCount]), side, 0u, load<float>(ball + kSampleX),
                    load<float>(ball + kSampleZ));
    store<uint32_t>(frame[kLocalHolderOffset], 4 * load<uint32_t>(frame[kLocalHolder]));
    store<uint32_t>(frame[kLocalOptions], kOptionsSideSize * (side & 0xFF));

    // The entry of the four-entry table copied to the frame for a player's side byte (C's signed remainder by 4).
    const auto side_entry = [&](uint32_t player) {
        const int32_t sideByte = load<int8_t>(player + kPlayerSide);
        const uint32_t index = sideByte >= 0 ? static_cast<uint32_t>(sideByte) & 3
                                             : 0 - ((0 - static_cast<uint32_t>(sideByte)) & 3);
        return load<uint32_t>(frame[kLocalTable] + 4 * index);
    };
    const auto side_flag_set = [&]() {
        return load<uint8_t>(ctx_word(context, kCtxOptions) + kOptionsSides + load<uint32_t>(frame[kLocalOptions]) +
                             kOptionsFlag) != 0;
    };

    for (int32_t i = 0; i < load<int32_t>(frame[kLocalCount]); ++i) {
        loop_back_edge(0x0C0B851C);
        const uint32_t list = load<uint32_t>(context.address + kCtxTeams + load<uint32_t>(frame[kLocalSide]));
        const uint32_t number = load<uint32_t>(list + kTeamNeighbours + 4 * static_cast<uint32_t>(i));
        const uint32_t player = load<uint32_t>(context.address + kCtxPlayers + 4 * number);
        const uint32_t ai = load<uint32_t>(player + kPlayerAi);
        if (load<uint32_t>(frame[kLocalHolder]) != kNoHolder) {
            const uint32_t holder = load<uint32_t>(context.address + kCtxPlayers + load<uint32_t>(frame[kLocalHolderOffset]));
            if (number == load<uint32_t>(load<uint32_t>(holder + kPlayerAi) + kAiMarked)) continue;
        }
        const uint32_t playHolder = ctx_word(context, kCtxState) + kStateHolder;
        if (load<uint32_t>(kHoldPending) != 0 &&
            load<uint32_t>(playHolder) == static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSide)))) {
            if (!side_flag_set()) {
                request(ai, kPlainTable, 13, 5);
            } else {
                copy_struct_words(frame[kLocalTable], kHoldTables, kTableBytes);
                request(ai, (load<uint32_t>(ai + kAiFlags) & kFlagsBits) != 0 ? kFlaggedTable : side_entry(player), 13, 5);
            }
        } else if (load<uint32_t>(ctx_word(context, kCtxState) + kStateHolder) == number) {
            if (!side_flag_set()) {
                request(ai, kPlainTable, 0, 6);
            } else {
                copy_struct_words(frame[kLocalTable], kHolderTables, kTableBytes);
                request(ai, (load<uint32_t>(ai + kAiFlags) & kFlagsBits) != 0 ? kFlaggedTable : side_entry(player), 0, 6);
            }
        } else if (load<int16_t>(ctx_word(context, kCtxClock) + kClockMode) == kClockMode1) {
            switch (i) {
                case 1: case 3: case 6: case 9: case 10: request(ai, kModeTableA, 13, 1); break;
                case 0: case 2: case 4: case 5: case 7: case 8: request(ai, kModeTableB, 13, 1); break;
                default: break;
            }
        } else {
            switch (i) {
                case 2: case 4: request(ai, kTableC, 13, 5); break;
                case 10: case 1: case 5: request(ai, kPlainTable, 13, 5); break;
                case 0: case 6: case 9: request(ai, kTableD, 13, 6); break;
                case 3: case 7: case 8: request(ai, kTableE, 13, 6); break;
                default: break;
            }
        }
    }
}

// ball_set_action_request_block (side): every player of the side's number range (team +4 .. +44) gets a request:
// while a hold is pending (0C25B77C) 0x0C139F00 16/1 when the team flag +192 is 1, else 0x0C139ED0 15/1; otherwise
// 0x0C139EA0 15/1 when the flag is 1, else 0x0C139E70 13/1.
void ball_set_action_request_block(uint32_t side, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 28;  // six registers and pr
    constexpr uint32_t kHoldFlagTable = 0x0C139F00, kHoldTable = 0x0C139ED0;
    constexpr uint32_t kFlagTable = 0x0C139EA0, kPlainTable = 0x0C139E70;
    const GuestFrame frame(kFrameBytes);
    const uint32_t team = team_of(context, side);
    for (int32_t number = load<int32_t>(team + kTeamFirst); !(number > load<int32_t>(team + kTeamLast)); ++number) {
        loop_back_edge(0x0C0B876C);
        const uint32_t ai = ai_of_player(context, static_cast<uint32_t>(number));
        const bool flag = load<int8_t>(team_of(context, side) + kTeamFlag) == 1;
        if (load<uint32_t>(kHoldPending) != 0) {
            if (flag) request(ai, kHoldFlagTable, 16, 1);
            else request(ai, kHoldTable, 15, 1);
        } else {
            if (flag) request(ai, kFlagTable, 15, 1);
            else request(ai, kPlainTable, 13, 1);
        }
    }
}

// ball_rand_action_request (side): each of the 11 players listed at team +4 gets a request chosen by a random
// 0..10 (rand_float_abs * 11, truncated): 0..2 0x0C1396C0 0/6, 3..6 0x0C1396E0 0/6, 7..8 0x0C139CF0 15/5 when the
// team flag +192 is 1 (else 13/5), and 9..10 0x0C139740 0/6.
void ball_rand_action_request(uint32_t side, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 32;  // six registers, fr15 and pr
    constexpr uint32_t kListBytes = 44;
    constexpr uint32_t kTableLow = 0x0C1396C0, kTableMid = 0x0C1396E0, kTableFlag = 0x0C139CF0, kTableHigh = 0x0C139740;
    const float kPicks = 11.0f;  // 0x41300000
    const GuestFrame frame(kFrameBytes);
    for (uint32_t offset = 0;;) {
        const uint32_t number = load<uint32_t>(team_of(context, side) + kTeamFirst + offset);
        const uint32_t ai = ai_of_player(context, number);
        const float roll = call_game<float>(kRandFloatAbs) * kPicks;
        g_cpu.fpul = op_ftrc(roll);
        switch (static_cast<int32_t>(g_cpu.fpul)) {
            case 0: case 1: case 2: request(ai, kTableLow, 0, 6); break;
            case 3: case 4: case 5: case 6: request(ai, kTableMid, 0, 6); break;
            case 7: case 8:
                request(ai, kTableFlag, load<int8_t>(team_of(context, side) + kTeamFlag) == 1 ? 15 : 13, 5);
                break;
            default: request(ai, kTableHigh, 0, 6); break;
        }
        offset += 4;
        if (offset >= kListBytes) break;
        loop_back_edge(0x0C0B8814);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B8484, ball_rt_struct_copy_request, game::player::ball_rt_struct_copy_request)
VS2_GAME_FUNCTION(0x0C0B8728, ball_set_action_request_block, game::player::ball_set_action_request_block)
VS2_GAME_FUNCTION(0x0C0B87F4, ball_rand_action_request, game::player::ball_rand_action_request)
