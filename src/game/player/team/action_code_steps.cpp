// Helpers of team_choose_action_code (action_code.cpp): the fallback code and its random pick, the checks that allow
// the codes 8, 23 and 30/31 for the focus player and his partners, and the two steps that choose those partners
// (the AI words +500 and +504) among the team's nearest players (player_collect_team_neighbours).
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRandomAbs = 0x0C10AA1C;          // rand_float_abs() -> [0, 1)
constexpr uint32_t kCollectNeighbours = 0x0C0E1816;  // player_collect_team_neighbours(count, side, flag, x, z)
constexpr uint32_t kStep3031 = 0x0C0BB574;           // team_action_30_31_step(side, code) -> 1 when allowed
constexpr uint32_t kCodeAllowed = 0x0C0BB70C;        // team_action_code_allowed(code) -> 1 when allowed
constexpr uint32_t kRandPick = 0x0C0B9C2C;           // team_rand_pick_step() -> code
constexpr uint32_t kCollectRequest = 0x0C0BAC00;     // team_action_collect_request(player, side)
constexpr uint32_t kRequest23 = 0x0C0BACF8;          // team_action_request_23_step(code)

// Match context and the records it points to.
constexpr uint32_t kCtxWorld = 4, kCtxState = 8, kCtxOptions = 12, kCtxControl = 20, kCtxClock = 52;
constexpr uint32_t kCtxTeams = 76, kCtxPlayers = 196;
constexpr uint32_t kStateFocus = 176;          // word: player number of the focus player
constexpr uint32_t kClockCounter = 44;         // word: its parity picks between codes
constexpr uint32_t kOptionsMode = 9;           // u8
constexpr uint32_t kOptionsEntries = 36, kOptionsEntryBytes = 36, kEntryKind = 8;   // s8 kind per side
constexpr uint32_t kControlBallSide = 280;     // s8: -2 for none
constexpr uint32_t kWorldBallSide = 14508;     // word
constexpr uint32_t kTeamByte1 = 1;             // s8 of the team record
constexpr uint32_t kTeamRow = 72;              // float of the team record
constexpr uint32_t kTeamNeighbours = 240;      // words: player numbers filled by player_collect_team_neighbours

// Player and AI records.
constexpr uint32_t kPlayerNumber = 12;         // s8
constexpr uint32_t kPlayerReady = 13;          // u8
constexpr uint32_t kPlayerSide = 14;           // s8
constexpr uint32_t kPlayerLine = 17;           // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kAiPartner = 500, kAiSecond = 504;   // words: player numbers

constexpr int32_t kPlayerCount = 22;
const float kMinSquared = 0x1.ad7f28p-24f;     // 1e-7 (0x33D6BF94)

uint32_t player_of(ContextPointer context, int32_t number) {
    return load<uint32_t>(context.address + kCtxPlayers + 4 * static_cast<uint32_t>(number));
}
uint32_t focus_player(ContextPointer context) {
    const int32_t number = load<int32_t>(load<uint32_t>(context.address + kCtxState) + kStateFocus);
    return player_of(context, number);
}
uint32_t team_of(ContextPointer context, uint32_t side) {
    return load<uint32_t>(context.address + kCtxTeams + 4 * (side & 0xFF));
}
// The parity test of the originals (`cmp/pz`, then `and #1` on the value or on its negation - non-zero exactly when
// the value is odd).
bool odd(int32_t value) { return (value & 1) != 0; }
bool clock_odd(ContextPointer context) {
    return odd(load<int32_t>(load<uint32_t>(context.address + kCtxClock) + kClockCounter));
}
// The distance of the original's guarded square root: 0 below the squared length 1e-7.
float guarded_length(float dx, float dz) {
    const float squared = dx * dx + dz * dz;   // fmac: dx * dx added to dz * dz
    return kMinSquared > squared ? 0.0f : std::sqrt(squared);
}

}  // namespace

// The random pick of the fallback code: a roll of 0..5 gives 11, 13, 16 or 7 for 1..4, else 25 or 24 by the parity
// of the clock word +44.
int32_t team_rand_pick_step(ContextPointer context) {
    constexpr float kRollScale = 6.0f;
    const GuestFrame frame(4);   // pr
    const int32_t roll = static_cast<int32_t>(op_ftrc(call_game<float>(kRandomAbs) * kRollScale));
    switch (roll) {
    case 1: return 11;
    case 2: return 13;
    case 3: return 16;
    case 4: return 7;
    default: return clock_odd(context) ? 25 : 24;
    }
}

// The fallback action code: a roll of 0..7 and - with a second roll below 0.25 - code 30 when
// team_action_30_31_step allows it for the focus player's side; else by the first roll 11, 13, 16, 7 for 1..4, 23
// when allowed for 5 (else the random pick), 29 on an odd clock word for 6 (else the random pick), 25 or 24 by the
// clock word's parity otherwise.
int32_t team_fallback_action_code(ContextPointer context) {
    constexpr float kRollScale = 8.0f, kChance3031 = 0.25f;
    const GuestFrame frame(16);   // r13, pr and 8 bytes of locals
    store<int32_t>(frame[0], static_cast<int32_t>(op_ftrc(call_game<float>(kRandomAbs) * kRollScale)));
    const int32_t side = load<int8_t>(focus_player(context) + kPlayerSide);
    store<int32_t>(frame[4], side);
    if (kChance3031 > call_game<float>(kRandomAbs) && call_game<int32_t>(kStep3031, side, 30) != 0) return 30;
    switch (load<int32_t>(frame[0])) {
    case 1: return 11;
    case 2: return 13;
    case 3: return 16;
    case 4: return 7;
    case 5: return call_game<int32_t>(kCodeAllowed, 23) != 0 ? 23 : call_game<int32_t>(kRandPick);
    case 6: return clock_odd(context) ? 29 : call_game<int32_t>(kRandPick);
    default: return clock_odd(context) ? 25 : 24;
    }
}

// Codes 30 and 31 for side `side`: with a valid focus player (0..21) his partner (AI word +500) is first chosen
// (team_action_collect_request); code 30 needs the control record's ball side (+280) set and equal to the world's
// (+14508). The partner must be a valid player; the team's nearest player to the point 3/7 of the way from the
// partner to the focus player must be 0.5 or more away from it, the partner another player than the focus player's
// number, ready (+13), and the options mode not 2. Then by the line gap of the two (+17; the original's negative
// branch computes -partner - own): code 30 is refused at gap 2 and code 31 allowed only at gap 0; other codes pass.
int32_t team_action_30_31_step(uint32_t side, uint32_t code, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 40;   // r10-r13, fr14, fr15, pr and 12 bytes of locals
    constexpr float kFocusWeight = 3.0f, kPartnerWeight = 4.0f, kWeightSum = 7.0f, kMinGap = 0.5f;
    const GuestFrame frame(kFrameBytes);
    store<uint8_t>(frame[0], static_cast<uint8_t>(side));
    store<int8_t>(frame[8], load<int8_t>(team_of(context, load<uint8_t>(frame[0])) + kTeamByte1));
    const int32_t focus = load<int32_t>(load<uint32_t>(context.address + kCtxState) + kStateFocus);
    if (focus < 0 || focus >= kPlayerCount) return 0;
    const uint32_t player = player_of(context, focus);
    store<uint32_t>(frame[4], load<uint32_t>(player + kPlayerAi));
    call_game(kCollectRequest, player, static_cast<int32_t>(load<int8_t>(frame[0])));
    if (code == 30) {
        const uint32_t control = load<uint32_t>(context.address + kCtxControl);
        if (load<int8_t>(control + kControlBallSide) == -2) return 0;
        const int32_t ballSide = load<int8_t>(load<uint32_t>(context.address + kCtxControl) + kControlBallSide);
        if (ballSide != load<int32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldBallSide)) return 0;
    }
    const int32_t partner = load<int32_t>(load<uint32_t>(frame[4]) + kAiPartner);
    if (partner < 0 || partner >= kPlayerCount) return 0;
    const uint32_t players = context.address + kCtxPlayers;
    store<uint32_t>(frame[4], players);
    store<uint32_t>(frame[0], 4 * static_cast<uint32_t>(partner));
    const uint32_t mate = load<uint32_t>(players + 4 * static_cast<uint32_t>(partner));
    const float x = (kFocusWeight * load<float>(player + kPlayerX) + load<float>(mate + kPlayerX) * kPartnerWeight) /
                    kWeightSum;
    const float z = (kFocusWeight * load<float>(player + kPlayerZ) + load<float>(mate + kPlayerZ) * kPartnerWeight) /
                    kWeightSum;
    const int32_t nearest =
        call_game<int32_t>(kCollectNeighbours, 1u, static_cast<int32_t>(load<int8_t>(frame[8])), 1u, x, z);
    const uint32_t near = load<uint32_t>(load<uint32_t>(frame[4]) + 4 * static_cast<uint32_t>(nearest));
    const float gap = guarded_length(load<float>(near + kPlayerX) - x, load<float>(near + kPlayerZ) - z);
    if (kMinGap > gap) return 0;
    if (load<int8_t>(player + kPlayerNumber) == partner) return 0;
    if (load<int8_t>(mate + kPlayerReady) == 0) return 0;
    if (load<uint8_t>(load<uint32_t>(context.address + kCtxOptions) + kOptionsMode) == 2) return 0;
    const uint32_t other = load<uint32_t>(players + load<uint32_t>(frame[0]));
    const int32_t own = load<int8_t>(player + kPlayerLine), theirs = load<int8_t>(other + kPlayerLine);
    const int32_t lineGap = own - theirs >= 0 ? own - theirs : -theirs - own;
    if (code == 30 && lineGap == 2) return 0;
    if (code == 31) return lineGap == 0 ? 1 : 0;
    return 1;
}

// Whether `code` is allowed for the focus player after team_action_request_23_step(code) chose his partners (AI
// words +500, +504). Code 8: the partner must be a valid player other than the focus player's number, both ready
// (+13), the focus player at least 36.07 from the middle line (|x|) and not beyond z 20.1. Other codes: the second
// partner must be valid and the focus player's number (as an unsigned byte) and both partners all different, both
// partners ready.
int32_t team_action_code_allowed(uint32_t code, ContextPointer context) {
    const float kMinSideX = 0x1.208f5cp+5f;   // 36.07 (0x421047AE)
    const float kMaxZ = 0x1.419998p+4f;       // 20.1 (0x41A0CCCC)
    const GuestFrame frame(24);   // r13, r12, pr and 12 bytes of locals
    store<uint32_t>(frame[0], code);
    const uint32_t player = focus_player(context);
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    call_game(kRequest23, code);
    const int32_t partner = load<int32_t>(ai + kAiPartner);
    if (partner < 0 || partner >= kPlayerCount) return 0;
    const uint32_t mate = player_of(context, partner);
    if (load<uint32_t>(frame[0]) == 8) {
        const int32_t number = load<int8_t>(player + kPlayerNumber);
        if (number == partner || number >= kPlayerCount) return 0;
        if (load<int8_t>(mate + kPlayerReady) == 0 || load<int8_t>(player + kPlayerReady) == 0) return 0;
        if (kMinSideX > std::fabs(load<float>(player + kPlayerX))) return 0;
        return load<float>(player + kPlayerZ) > kMaxZ ? 0 : 1;
    }
    const int32_t second = load<int32_t>(ai + kAiSecond);
    if (second < 0 || second >= kPlayerCount) return 0;
    const uint32_t secondMate = player_of(context, second);
    store<uint32_t>(frame[4], secondMate);
    store<int8_t>(frame[0], load<int8_t>(player + kPlayerNumber));
    const int32_t number = load<uint8_t>(frame[0]);
    store<int32_t>(frame[8], number);
    if (partner == number || second == number || second == partner) return 0;
    if (load<int8_t>(mate + kPlayerReady) == 0) return 0;
    return load<int8_t>(load<uint32_t>(frame[4]) + kPlayerReady) != 0 ? 1 : 0;
}

// Chooses the focus player's partner for codes 30/31 (AI word +500 of `player`, on side `side`): -2, or - when the
// side's options entry kind is not 37 - the control record's ball side (+280). With kind 37 the team's six nearest
// players to him (player_collect_team_neighbours, list words 1..6 from the last) are scanned: one on the same line
// (+17) between 8 and 32 away becomes the partner (the last such one scanned, i.e. the nearest).
void team_action_collect_request(uint32_t player, uint32_t side, ContextPointer context) {
    constexpr int32_t kKindPairing = 37;
    constexpr float kMinDistance = 8.0f, kMaxDistance = 32.0f;
    constexpr uint32_t kLoopHead = 0x0C0BAC5A;
    const GuestFrame frame(20);   // r10-r13 and pr
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    store<int32_t>(ai + kAiPartner, -2);
    const auto entryKind = [&] {
        return load<int8_t>(load<uint32_t>(context.address + kCtxOptions) + kOptionsEntries +
                            kOptionsEntryBytes * (side & 0xFF) + kEntryKind);
    };
    if (entryKind() != kKindPairing) {
        store<int32_t>(ai + kAiPartner,
                       load<int8_t>(load<uint32_t>(context.address + kCtxControl) + kControlBallSide));
        return;
    }
    call_game(kCollectNeighbours, 7u, side, 1u, load<float>(player + kPlayerX), load<float>(player + kPlayerZ));
    for (uint32_t offset = 24;;) {
        const int32_t number = load<int32_t>(team_of(context, side) + kTeamNeighbours + offset);
        const uint32_t other = player_of(context, number);
        const float distance = guarded_length(load<float>(player + kPlayerX) - load<float>(other + kPlayerX),
                                              load<float>(player + kPlayerZ) - load<float>(other + kPlayerZ));
        if (entryKind() == kKindPairing && load<int8_t>(other + kPlayerLine) == load<int8_t>(player + kPlayerLine) &&
            distance > kMinDistance && kMaxDistance > distance)
            store<int32_t>(ai + kAiPartner, load<int8_t>(other + kPlayerNumber));
        offset -= 4;
        if (offset < 4) break;
        loop_back_edge(kLoopHead);
    }
}

// Chooses the focus player's partners for code `code` (AI words +500 and +504, both first cleared). Code 8: among
// the team's four nearest players to the point (team float +72 times 53.5, 5.76), the last one scanned that is not
// the focus player, is more than 4 closer to the middle line (|x|) than he is, below z 9.1 and more than 10 from that
// point becomes the partner (stored as its list number). Other codes: among the team's six nearest players to him,
// one more than 8 closer to the middle line becomes the partner when more than 1.5 ahead (z) and the second
// partner when more than 1.5 behind (their numbers +12).
void team_action_request_23_step(uint32_t code, ContextPointer context) {
    const float kPointZ = 0x1.70a3d6p+2f;     // 5.76 (0x40B851EB)
    const float kMaxZ = 0x1.233332p+3f;       // 9.1 (0x41119999)
    constexpr float kRowScale = 53.5f, kCloserBy8 = 4.0f, kMinDistance = 10.0f;
    constexpr float kCloserOther = 8.0f, kAhead = 1.5f;
    constexpr uint32_t kLoop8 = 0x0C0BAD64, kLoopOther = 0x0C0BAE2C;
    const GuestFrame frame(28);   // r10-r13, fr14, fr15 and pr
    const uint32_t player = focus_player(context);
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const int32_t side = load<int8_t>(player + kPlayerSide);
    store<int32_t>(ai + kAiPartner, 0);
    store<int32_t>(ai + kAiSecond, 0);
    const auto neighbour = [&](uint32_t offset) {
        return load<int32_t>(team_of(context, static_cast<uint32_t>(side)) + kTeamNeighbours + offset);
    };
    // How much closer to the middle line (|x|) `other` is than the focus player.
    const auto closer = [&](uint32_t other) {
        return std::fabs(load<float>(player + kPlayerX)) - std::fabs(load<float>(other + kPlayerX));
    };
    if (code == 8) {
        const float x = load<float>(team_of(context, static_cast<uint32_t>(side)) + kTeamRow) * kRowScale;
        const float z = kPointZ;
        call_game(kCollectNeighbours, 7u, side, 1u, x, z);
        for (uint32_t offset = 24; offset >= 12; offset -= 4) {
            loop_back_edge(kLoop8);
            const int32_t number = neighbour(offset);
            const uint32_t other = player_of(context, number);
            const float distance = guarded_length(load<float>(other + kPlayerX) - x, load<float>(other + kPlayerZ) - z);
            if (load<int8_t>(player + kPlayerNumber) == number) continue;
            if (closer(other) > kCloserBy8 && kMaxZ > load<float>(other + kPlayerZ) && distance > kMinDistance)
                store<int32_t>(ai + kAiPartner, number);
        }
        return;
    }
    call_game(kCollectNeighbours, 7u, side, 1u, load<float>(player + kPlayerX), load<float>(player + kPlayerZ));
    for (uint32_t offset = 24; offset >= 4; offset -= 4) {
        loop_back_edge(kLoopOther);
        const int32_t number = neighbour(offset);
        const uint32_t other = player_of(context, number);
        if (load<int8_t>(player + kPlayerNumber) == number) continue;
        if (!(closer(other) > kCloserOther)) continue;
        if (load<float>(other + kPlayerZ) - load<float>(player + kPlayerZ) > kAhead)
            store<int32_t>(ai + kAiPartner, load<int8_t>(other + kPlayerNumber));
        if (kAhead > load<float>(other + kPlayerZ) - load<float>(player + kPlayerZ))
            store<int32_t>(ai + kAiSecond, load<int8_t>(other + kPlayerNumber));
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B9C2C, team_rand_pick_step, game::player::team_rand_pick_step)
VS2_GAME_FUNCTION(0x0C0B9CB2, team_fallback_action_code, game::player::team_fallback_action_code)
VS2_GAME_FUNCTION(0x0C0BB574, team_action_30_31_step, game::player::team_action_30_31_step)
VS2_GAME_FUNCTION(0x0C0BB70C, team_action_code_allowed, game::player::team_action_code_allowed)
VS2_GAME_FUNCTION(0x0C0BAC00, team_action_collect_request, game::player::team_action_collect_request)
VS2_GAME_FUNCTION(0x0C0BACF8, team_action_request_23_step, game::player::team_action_request_23_step)
