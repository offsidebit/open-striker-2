// Request steps of team_choose_action_code for the action codes 9, 23, 29, 30 and 31: each asks actions of the
// focus player (the match state's word +176) and of the team mates involved - player_request_action_with_bit on
// their AI records (+0xD00), a pending action for the focus player (player_set_pending_action) and team requests
// (player_set_team_request) at points derived from the players' positions - and marks the AI records' request
// flags (+480).
//
// team_choose_action_code calls them in single-move FPU mode (it has no fschg of its own and is always entered with
// FPSCR.SZ = 0); the originals' float register moves assume it, so the float steps check it.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "math/current_matrix.h"
#include "math/fsca.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRequestWithBit = 0x0C0B5A7E;     // player_request_action_with_bit(ai, actions, code, bit)
constexpr uint32_t kSetPendingAction = 0x0C0B96DC;   // player_set_pending_action(angle, code, x, z)
constexpr uint32_t kSetTeamRequest = 0x0C0B9710;     // player_set_team_request(player, a, code, x, z)
constexpr uint32_t kCollectNeighbours = 0x0C0E1816;  // player_collect_team_neighbours(count, side, mode, x, z)
constexpr uint32_t kPendingMask = 0x0C2E6774;        // u32: request bits of the requests made this frame

// Match state and context.
constexpr uint32_t kCtxOptions = 0x0C, kCtxClock = 0x34;
constexpr uint32_t kStateFocus = 176;   // word: player number of the focus player

// Player record.
constexpr uint32_t kPlayerNumber = 12;   // s8
constexpr uint32_t kPlayerSide = 14;     // s8: team index
constexpr uint32_t kPlayerOtherSide = 15;  // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerAi = 3328;     // word: the AI record

// AI record.
constexpr uint32_t kAiFlags = 480;       // u32: request flags
constexpr uint32_t kAiPartner = 500;     // u32: player number of the partner
constexpr uint32_t kAiSecond = 504;      // u32: player number of a second partner
constexpr uint32_t kAiRequestBit = 508;  // u16: the bit of the last request

// Team record.
constexpr uint32_t kTeamNeighbours = 240;   // words: the list player_collect_team_neighbours fills
constexpr uint32_t kTeamRequestX = 72, kTeamRequestZ = 76;   // floats: offsets of the team request points

constexpr uint32_t kRequestCode = 26;   // the request code these steps pass with their own bits

uint32_t focus_player(const MatchContext& match) {
    return match.player(static_cast<int32_t>(load<uint32_t>(match.state() + kStateFocus)));
}
uint32_t ai_of(uint32_t player) { return load<uint32_t>(player + kPlayerAi); }
uint32_t number_of(uint32_t player) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerNumber)));
}
void set_flags(uint32_t ai, uint32_t bits) { store<uint32_t>(ai + kAiFlags, load<uint32_t>(ai + kAiFlags) | bits); }
void mark_request_pending(uint32_t ai) {
    store<uint32_t>(kPendingMask, load<uint32_t>(kPendingMask) | load<uint16_t>(ai + kAiRequestBit));
}

}  // namespace

// Codes 30 and 31: when sub_0c0bb574(side, code) allows it, the focus player and his partner (AI word +500) get
// the code's request tables (0C138FB0 / 0C138FE0 for 30, 0C139040 / 0C139070 for 31) with bit 7; the point 3/7 of
// the way from the partner to the focus player, moved half a unit back along the direction from the focus player
// to the partner, becomes the focus player's pending action (with that direction as its angle), and the point
// moved half a unit the other way (the direction turned by 32767) the partner's team request. Returns 1 when the
// requests were made, else 0.
int32_t try_request_action_30_31(uint32_t code, ContextPointer context) {
    constexpr uint32_t kAllowed = 0x0C0BB574;   // sub_0c0bb574(side, code) -> non-zero when allowed
    constexpr uint32_t kFirstCode = 30, kSecondCode = 31;
    constexpr uint32_t kBit = 7, kRequestFlags = 354;
    constexpr int32_t kHalfTurn = 32767;   // added to the angle as the original does (not 32768)
    constexpr float kFocusWeight = 3.0f, kPartnerWeight = 4.0f, kWeightSum = 7.0f;
    constexpr float kBackOff = -0.5f;
    // Six saved registers, four saved floats, pr and 20 bytes of locals.
    constexpr uint32_t kFrameBytes = 64;
    math::require_single_moves("player_try_request_action_30_31 entered with FPSCR.SZ=1");

    const GuestFrame frame(kFrameBytes);
    const MatchContext match(context);
    const uint32_t focus = focus_player(match);
    const uint32_t focusAi = ai_of(focus);
    uint32_t focusTable, partnerTable;
    if (code == kFirstCode) {
        focusTable = 0x0C138FB0, partnerTable = 0x0C138FE0;
    } else if (code == kSecondCode) {
        focusTable = 0x0C139040, partnerTable = 0x0C139070;
    } else {
        return 0;
    }
    const uint32_t side = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(focus + kPlayerSide)));
    if (call_game<uint32_t>(kAllowed, side, code) == 0) return 0;

    const uint32_t partner = match.player(static_cast<int32_t>(load<uint32_t>(focusAi + kAiPartner)));
    const uint32_t partnerAi = ai_of(partner);
    call_game(kRequestWithBit, focusAi, focusTable, kRequestCode, kBit);
    call_game(kRequestWithBit, partnerAi, partnerTable, kRequestCode, kBit);

    const float partnerX = load<float>(partner + kPlayerX), focusX = load<float>(focus + kPlayerX);
    const float x = (kFocusWeight * focusX + partnerX * kPartnerWeight) / kWeightSum;
    const float focusZ = load<float>(focus + kPlayerZ), partnerZ = load<float>(partner + kPlayerZ);
    const float z = (kFocusWeight * focusZ + partnerZ * kPartnerWeight) / kWeightSum;
    const int32_t angle = static_cast<int16_t>(context_angle(context, partnerX - focusX, partnerZ - focusZ));

    g_cpu.fpul = static_cast<uint32_t>(angle);
    const math::SineCosine toPartner = math::fsca_sin_cos(static_cast<uint32_t>(angle));
    call_game(kSetPendingAction, static_cast<uint32_t>(angle), 0u, x + toPartner.sin * kBackOff,
              z + toPartner.cos * kBackOff);

    const uint32_t turned = static_cast<uint32_t>(angle + kHalfTurn);
    g_cpu.fpul = turned;
    const math::SineCosine away = math::fsca_sin_cos(turned);
    call_game(kSetTeamRequest, partner, turned, 0u, x + away.sin * kBackOff, z + away.cos * kBackOff);

    set_flags(focusAi, kRequestFlags);
    set_flags(partnerAi, kRequestFlags);
    store<uint32_t>(partnerAi + kAiPartner, number_of(focus));
    mark_request_pending(partnerAi);
    return 1;
}

// Code 29: five neighbours of the focus player are collected (player_collect_team_neighbours, his side); the focus
// player, the second and the fifth neighbour get the tables 0C139470, 0C1390A0 and - 0C139380 when the side's
// option byte +8 is 37, else 0C1390F0 - with bit 6. The focus player's pending action 3 is set 10 units past him
// in z; the two neighbours get team requests at that z, their x shifted by 1.2 times the side team's request
// offset +72 (second) or +76 (fifth), and the three AI records are linked: the partner of the focus player and of
// the second neighbour is the fifth, whose partners are the focus player and the second. Returns 1, or 0 for
// another code.
int32_t try_request_action_29(uint32_t code, ContextPointer context) {
    constexpr uint32_t kCode = 29;
    constexpr uint32_t kBit = 6, kFocusFlags = 6, kSecondFlags = 6, kFifthFlags = 262;
    constexpr uint32_t kFocusTable = 0x0C139470, kSecondTable = 0x0C1390A0;
    constexpr uint32_t kFifthTable = 0x0C1390F0, kFifthTableForTeam37 = 0x0C139380;
    constexpr uint32_t kOptionSides = 36, kOptionSideSize = 36, kOptionSideTeam = 8;
    constexpr int8_t kTeam37 = 37;
    constexpr uint32_t kNeighbourCount = 5, kCollectMode = 1;   // the mode's meaning is not known
    constexpr uint32_t kSecondNeighbour = 4, kFifthNeighbour = 16;   // byte offsets in the neighbour list
    constexpr uint32_t kPendingCode = 3, kTeamRequestCode = 5;
    constexpr float kAhead = 10.0f;
    constexpr float kOffsetScale = 0x1.333332p+0f;   // 1.2 as the game stores it (0x3F999999)
    // Six saved registers, three saved floats, pr and 16 bytes of locals.
    constexpr uint32_t kFrameBytes = 56;
    math::require_single_moves("player_try_request_action_29 entered with FPSCR.SZ=1");

    const GuestFrame frame(kFrameBytes);
    const MatchContext match(context);
    const uint32_t focus = focus_player(match);
    const uint32_t focusAi = ai_of(focus);
    const int32_t side = load<int8_t>(focus + kPlayerSide);
    float x = load<float>(focus + kPlayerX);
    const float z = load<float>(focus + kPlayerZ) + kAhead;
    if (code != kCode) return 0;
    const uint32_t sideIndex = static_cast<uint8_t>(side);
    const uint32_t options = load<uint32_t>(context.address + kCtxOptions);
    const bool team37 =
        load<int8_t>(options + kOptionSides + kOptionSideSize * sideIndex + kOptionSideTeam) == kTeam37;
    const uint32_t fifthTable = team37 ? kFifthTableForTeam37 : kFifthTable;

    call_game(kCollectNeighbours, kNeighbourCount, static_cast<uint32_t>(side), kCollectMode,
              load<float>(focus + kPlayerX), load<float>(focus + kPlayerZ));
    const uint32_t list = match.team(static_cast<int32_t>(sideIndex)) + kTeamNeighbours;
    const uint32_t second = match.player(static_cast<int32_t>(load<uint32_t>(list + kSecondNeighbour)));
    const uint32_t secondAi = ai_of(second);
    const uint32_t fifth = match.player(static_cast<int32_t>(load<uint32_t>(list + kFifthNeighbour)));
    const uint32_t fifthAi = ai_of(fifth);
    call_game(kRequestWithBit, focusAi, kFocusTable, kRequestCode, kBit);
    call_game(kRequestWithBit, secondAi, kSecondTable, kRequestCode, kBit);
    call_game(kRequestWithBit, fifthAi, fifthTable, kRequestCode, kBit);
    call_game(kSetPendingAction, 0u, kPendingCode, x, z);

    set_flags(focusAi, kFocusFlags);
    store<uint32_t>(focusAi + kAiPartner, number_of(fifth));
    store<uint32_t>(secondAi + kAiPartner, number_of(fifth));
    const auto side_team = [&] { return match.team(load<int8_t>(focus + kPlayerSide)); };
    call_game(kSetTeamRequest, second, 0u, kTeamRequestCode,
              kOffsetScale * load<float>(side_team() + kTeamRequestX) + x, z);
    set_flags(secondAi, kSecondFlags);
    x = kOffsetScale * load<float>(side_team() + kTeamRequestZ) + x;
    call_game(kSetTeamRequest, fifth, 0u, kTeamRequestCode, x, z);
    set_flags(fifthAi, kFifthFlags);
    store<uint32_t>(fifthAi + kAiPartner, number_of(focus));
    store<uint32_t>(fifthAi + kAiSecond, number_of(second));
    return 1;
}

// Code 23: when sub_0c0bacf8 has run and sub_0c0bb70c allows the code, the focus player's two partners (AI words
// +500 and +504) and he define a point - 0.3 times the sum of their x, the focus player's z. The focus player gets
// the table 0C138C50 (no bit) and the pending action 100 at that x moved by 1.8 (-1.8 for a side other than 0),
// with the angle 0x4000 for side 0, else 0xC000; the partners become linked to him and
// get team requests (sub_0c0b5aa8, code 23) at the point moved by -1.6 times the side team's +72 in x and by -2 /
// +2 in z. Returns 1 when the requests were made, else 0.
int32_t try_request_action_23(uint32_t code, ContextPointer context) {
    constexpr uint32_t kCode = 23;
    constexpr uint32_t kPrepare = 0x0C0BACF8;    // sub_0c0bacf8(code)
    constexpr uint32_t kAllowed = 0x0C0BB70C;    // sub_0c0bb70c(code) -> non-zero when allowed
    constexpr uint32_t kMateRequest = 0x0C0B5AA8;   // sub_0c0b5aa8(code, player, x, z): a team request for a mate
    constexpr uint32_t kFocusTable = 0x0C138C50;
    constexpr uint32_t kFocusFlags = 290, kPendingCode = 100;
    constexpr uint32_t kAngleSide0 = 16384, kAngleOtherSide = 49152;
    constexpr uint32_t kNeighbourCount = 1, kCollectMode = 1;
    constexpr float kCentreScale = 0x1.333332p-2f;     // 0.3 as the game stores it (0x3E999999)
    constexpr float kShiftSide0 = 0x1.ccccccp+0f;      // 1.8 (0x3FE66666)
    constexpr float kShiftOtherSide = -0x1.ccccccp+0f;
    constexpr float kMateShiftScale = 0x1.999998p+0f;  // 1.6 (0x3FCCCCCC)
    constexpr float kFirstMateZ = -2.0f, kSecondMateZ = 2.0f;
    // Five saved registers, three saved floats, pr and 8 bytes of locals.
    constexpr uint32_t kFrameBytes = 44;
    math::require_single_moves("player_try_request_action_23 entered with FPSCR.SZ=1");

    const GuestFrame frame(kFrameBytes);
    const MatchContext match(context);
    const uint32_t focus = focus_player(match);
    const uint32_t focusAi = ai_of(focus);
    if (code != kCode) return 0;
    call_game(kPrepare, code);
    if (call_game<uint32_t>(kAllowed, code) == 0) return 0;

    const uint32_t first = match.player(static_cast<int32_t>(load<uint32_t>(focusAi + kAiPartner)));
    const uint32_t second = match.player(static_cast<int32_t>(load<uint32_t>(focusAi + kAiSecond)));
    const bool side0 = static_cast<uint8_t>(load<int8_t>(focus + kPlayerSide)) == 0;
    const uint32_t angle = side0 ? kAngleSide0 : kAngleOtherSide;
    float x = ((load<float>(first + kPlayerX) + load<float>(second + kPlayerX)) + load<float>(focus + kPlayerX)) *
              kCentreScale;
    const float z = load<float>(focus + kPlayerZ);
    const float pendingX = x + (side0 ? kShiftSide0 : kShiftOtherSide);

    // The original then reads the position of the nearest player this returns and compares his distance from the
    // point with 0.8, but nothing uses the outcome; the reads are kept.
    const int32_t nearest = call_game<int32_t>(
        kCollectNeighbours, kNeighbourCount,
        static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(focus + kPlayerOtherSide))), kCollectMode, pendingX, z);
    const uint32_t nearestPlayer = match.player(nearest);
    (void)load<float>(nearestPlayer + kPlayerX);
    (void)load<float>(nearestPlayer + kPlayerZ);
    call_game(kRequestWithBit, focusAi, kFocusTable, kRequestCode, 0u);
    call_game(kSetPendingAction, angle, kPendingCode, pendingX, load<float>(focus + kPlayerZ));

    set_flags(focusAi, kFocusFlags);
    mark_request_pending(focusAi);
    store<uint32_t>(ai_of(first) + kAiPartner, load<uint32_t>(match.state() + kStateFocus));
    store<uint32_t>(ai_of(second) + kAiPartner, load<uint32_t>(match.state() + kStateFocus));
    const uint32_t sideTeam = match.team(load<int8_t>(focus + kPlayerSide));
    x = x + -(load<float>(sideTeam + kTeamRequestX) * kMateShiftScale);
    call_game(kMateRequest, kCode, first, x, z + kFirstMateZ);
    call_game(kMateRequest, kCode, second, x, z + kSecondMateZ);
    return 1;
}

// Action code 9 (entry 9 of team_choose_action_code's handler table, called as (side, player, ai)): one request for
// the AI record `ai` - the table 0C1396E0 when the side team's byte +957 is 2 or more; else 0C1397B0 (no bit,
// marked pending at once) when the focus player is the entry the side team names through its byte +347; else
// 0C139720 before frame 1800 of the match clock (+48) and 0C1396E0 from then on, both with bit 6 - after which the
// request is marked pending and the neighbour requests follow (ai_request_neighbour_actions, a tail call).
void request_code_9_actions(uint32_t side, uint32_t /*player*/, uint32_t ai, ContextPointer context) {
    constexpr uint32_t kNeighbourRequests = 0x0C0B6B0A;   // ai_request_neighbour_actions()
    constexpr uint32_t kTeamLevel = 957;                   // s8
    constexpr uint32_t kTeamNamedIndex = 347;              // s8 index into the words from +4
    constexpr uint32_t kTeamNamed = 4;
    constexpr uint32_t kClockFrames = 48;
    constexpr int32_t kHighLevel = 2, kLateFrames = 1800;
    constexpr uint32_t kNamedTable = 0x0C1397B0, kEarlyTable = 0x0C139720, kLateTable = 0x0C1396E0;
    constexpr uint32_t kBit = 6;
    const MatchContext match(context);
    const uint32_t sideIndex = side & 0xFF;
    {
        const GuestFrame frame(12);   // saved r12, r13 and pr
        uint32_t table = kLateTable;
        if (load<int8_t>(match.team(static_cast<int32_t>(sideIndex)) + kTeamLevel) < kHighLevel) {
            const uint32_t team = match.team(static_cast<int32_t>(sideIndex));
            const uint32_t named = team + kTeamNamed + 4 * static_cast<uint32_t>(load<int8_t>(team + kTeamNamedIndex));
            if (load<uint32_t>(match.state() + kStateFocus) == load<uint32_t>(named)) {
                call_game(kRequestWithBit, ai, kNamedTable, 0u, 0u);
                mark_request_pending(ai);
                table = 0;
            } else if (static_cast<int32_t>(load<uint32_t>(load<uint32_t>(context.address + kCtxClock) +
                                                           kClockFrames)) < kLateFrames) {
                table = kEarlyTable;
            }
        }
        if (table != 0) call_game(kRequestWithBit, ai, table, 0u, kBit);
        mark_request_pending(ai);
    }
    tail_call_game(kNeighbourRequests);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B5E24, player_try_request_action_30_31, game::player::try_request_action_30_31)
VS2_GAME_FUNCTION(0x0C0B6004, player_try_request_action_29, game::player::try_request_action_29)
VS2_GAME_FUNCTION(0x0C0B6196, player_try_request_action_23, game::player::try_request_action_23)
VS2_GAME_FUNCTION(0x0C0B6C62, team_request_code_9_actions, game::player::request_code_9_actions)
