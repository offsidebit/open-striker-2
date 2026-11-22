// Ball action requests that carry a request bit.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/fsca.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSetActionRequest = 0x0C0B5A5A;  // ball_set_action_request(owner, a, b, c)

}  // namespace

// Records an action request through ball_set_action_request and tags it: the next free request bit (a single bit
// kept in a global, moved up by one on every use) is stored into the owner's halfword +508 and ORed into the pending
// request mask.
void player_request_action_with_bit(uint32_t owner, uint32_t second, uint32_t third, uint32_t fourth) {
    constexpr uint32_t kOwnerRequestBit = 508;
    constexpr uint32_t kNextBit = 0x0C2E675C, kPendingMask = 0x0C2E6770;
    constexpr uint32_t kFrameBytes = 8;  // saved return address and one local word
    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[0], owner);
    call_game<void>(kSetActionRequest, owner, second, third, fourth);
    const uint32_t bit = load<uint32_t>(kNextBit);
    store<uint16_t>(load<uint32_t>(frame[0]) + kOwnerRequestBit, static_cast<uint16_t>(bit));
    store<uint32_t>(kPendingMask, load<uint32_t>(kPendingMask) | load<uint32_t>(kNextBit));
    store<uint32_t>(kNextBit, load<uint32_t>(kNextBit) << 1);
}

// Requests the canned ball action for a code 11..22: the action table of the code (twelve tables at 0x0C138B00 and
// up) is passed on with player_request_action_with_bit for the team record of the active player (named by the match
// state's word +176), a pending action 30 is set at a point 10 units behind the player's position (+1136/+1144), the
// team word +480 gets bit 1, and code 14 additionally runs sub_0c0b97aa for the player's slot. Returns 1, or 0 for a
// code outside 11..22.
int32_t player_request_table_action(uint32_t code, ContextPointer context) {
    constexpr uint32_t kCtxState = 8, kStateActive = 176, kPlayerTeam = 3328, kPlayerSlot = 14;
    constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144, kTeamFlags = 480;
    constexpr uint32_t kSetPendingAction = 0x0C0B96DC, kRequestWithBit = 0x0C0B5A7E, kSlotAction = 0x0C0B97AA;
    constexpr uint32_t kFirstCode = 11, kCodeCount = 12, kSlotCode = 14, kBitSelector = 31, kPendingCode = 30;
    constexpr uint32_t kTeamBit = 2, kFrameBytes = 16;
    constexpr uint32_t kTables[kCodeCount] = {0x0C138B00, 0x0C138B30, 0x0C138B90, 0x0C138C20, 0x0C138C80, 0x0C139130,
                                              0x0C138DB0, 0x0C138E20, 0x0C138D80, 0x0C138E60, 0x0C139220, 0x0C139250};
    const float kBehind = float_from_bits(0x41200000);  // 10.0
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[0], code);
    const uint32_t state = load<uint32_t>(context.address + kCtxState);
    const uint32_t player = ctx.player(static_cast<int32_t>(load<uint32_t>(state + kStateActive)));
    const uint32_t team = load<uint32_t>(player + kPlayerTeam);
    if (code - kFirstCode >= kCodeCount) return 0;
    call_game<void>(kRequestWithBit, team, kTables[code - kFirstCode], kBitSelector, 0u);
    call_game<void>(kSetPendingAction, 0u, kPendingCode, load<float>(player + kPlayerX),
                    load<float>(player + kPlayerZ) + kBehind);
    store<uint32_t>(team + kTeamFlags, load<uint32_t>(team + kTeamFlags) | kTeamBit);
    if (load<uint32_t>(frame[0]) == kSlotCode) {
        call_game<void>(kSlotAction, static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSlot))));
    }
    return 1;
}

// Sets up the restart of two players meeting at the pitch edge. The player with the larger x (+1136, the first one
// on a tie) gets its team record the action table 0x0C1396E0 and the other 0x0C139D50, both with the parameters 14 and
// 6; when the larger player's point moved 5 units (+1136/+1144) is already beyond 52.5 units of x, the tables
// 0x0C139DE0 and 0x0C139D10 are requested with parameter 0 and nothing else changes. Otherwise the larger player's
// team records the shifted point (+512/+516, 0 at +520, flags 290 in +480) and the other team a point placed 0.45 and
// -0.75 units along and across the direction of the angle kept in +520 (+512/+516 and the angle plus 16384 at +520,
// flags 354 in +480) together with the larger player's side byte (+12) in +500.
void player_request_pair_restart(uint32_t first_index, uint32_t second_index, ContextPointer context) {
    constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144, kPlayerTeam = 3328, kPlayerSide = 12;
    constexpr uint32_t kTeamPointX = 512, kTeamPointZ = 516, kTeamAngle = 520, kTeamFlags = 480, kTeamSide = 500;
    constexpr uint32_t kRequest = 0x0C0B5A5A;
    constexpr uint32_t kTableEdgeA = 0x0C139DE0, kTableEdgeB = 0x0C139D10, kTableInA = 0x0C1396E0,
                       kTableInB = 0x0C139D50;
    constexpr uint32_t kParamEdge = 0, kParamIn = 14, kParamCount = 6;
    constexpr uint32_t kFlagsFirst = 290, kFlagsSecond = 354, kAngleTurn = 16384;
    constexpr uint32_t kFrameBytes = 40;  // six saved registers and 16 bytes of locals
    const float kMargin = float_from_bits(0x40A00000);   // 5.0
    const float kEdge = float_from_bits(0x42520000);     // 52.5
    const float kAlong = float_from_bits(0x3EE66666);    // 0.45
    const float kAcross = float_from_bits(0xBF400000);   // -0.75
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    uint32_t larger = ctx.player(static_cast<int32_t>(first_index));
    uint32_t smaller = ctx.player(static_cast<int32_t>(second_index));
    if (load<float>(smaller + kPlayerX) > load<float>(larger + kPlayerX)) {
        const uint32_t swap = larger;
        larger = smaller;
        smaller = swap;
    }
    const uint32_t larger_team = load<uint32_t>(larger + kPlayerTeam);
    const uint32_t smaller_team = load<uint32_t>(smaller + kPlayerTeam);
    float x = load<float>(larger + kPlayerX) + kMargin;
    float z = load<float>(larger + kPlayerZ) + kMargin;
    if (std::fabs(x) > kEdge) {
        call_game<void>(kRequest, larger_team, kTableEdgeA, kParamEdge, kParamCount);
        call_game<void>(kRequest, smaller_team, kTableEdgeB, kParamEdge, kParamCount);
        return;
    }
    call_game<void>(kRequest, larger_team, kTableInA, kParamIn, kParamCount);
    call_game<void>(kRequest, smaller_team, kTableInB, kParamIn, kParamCount);
    store<float>(larger_team + kTeamPointX, x);
    store<float>(larger_team + kTeamPointZ, z);
    store<uint32_t>(larger_team + kTeamAngle, 0);
    store<uint32_t>(larger_team + kTeamFlags, load<uint32_t>(larger_team + kTeamFlags) | kFlagsFirst);
    const uint32_t angle = load<uint32_t>(larger_team + kTeamAngle);
    const math::SineCosine along = math::fsca_sin_cos(angle);
    store<float>(frame[8], along.sin);
    store<float>(frame[12], along.cos);
    store<float>(frame[8], load<float>(frame[8]) * kAlong);
    store<float>(frame[12], load<float>(frame[12]) * kAlong);
    const math::SineCosine across = math::fsca_sin_cos(angle);
    store<float>(frame[0], across.sin);
    store<float>(frame[4], across.cos);
    store<float>(frame[0], load<float>(frame[0]) * kAcross);
    store<float>(frame[4], load<float>(frame[4]) * kAcross);
    const float first_x = x + load<float>(frame[12]) + load<float>(frame[0]);
    store<float>(smaller_team + kTeamPointX, first_x);
    const float first_z = z - load<float>(frame[8]) + load<float>(frame[4]);
    x += kAcross;
    z += kAlong;
    store<float>(smaller_team + kTeamPointZ, first_z);
    store<float>(smaller_team + kTeamPointX, x);
    store<float>(smaller_team + kTeamPointZ, z);
    store<uint32_t>(smaller_team + kTeamAngle, kAngleTurn + angle);
    store<uint32_t>(smaller_team + kTeamFlags, load<uint32_t>(smaller_team + kTeamFlags) | kFlagsSecond);
    store<uint32_t>(smaller_team + kTeamSide,
                    static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(larger + kPlayerSide))));
}

// Requests the canned ball action for a code 24..28 (0 for any other code, with no effect): the code's action table is
// passed on with player_request_action_with_bit (parameters 0 and 6) for the +0xD00 record of the active player (named
// by the match state's word +176). With option byte +9 equal to 2, codes 24 and 25 use the table 0x0C1395E0 instead
// when the active player's side entry of the options (36-byte entries from +36) has byte +8 equal to 16 and a
// non-zero byte +24, and the player's byte +12 is 7 modulo 11. A pending action 180 at (0, 0) follows; then
// player_collect_team_neighbours fills the player list of the player's team (+240) from the player's position, 3 entries on odd match
// ticks and 4 on even ones, and every listed player after the first gets the ball request (0, 30, 3) on its +0xD00
// record. Returns 1.
int32_t player_request_action_with_mates(uint32_t code, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 24;  // four saved registers, fr15 and the return address
    constexpr uint32_t kCtxState = 8, kStateActive = 176, kCtxMatchRecord = 52, kMatchTicks = 32;
    constexpr uint32_t kCtxOptions = 12, kOptionsMode = 9, kOptionsSides = 36, kSideEntrySize = 36;
    constexpr uint32_t kSideKind = 8, kSideEnabled = 24;
    constexpr uint8_t kSpecialOptionsMode = 2;
    constexpr int8_t kSpecialKind = 16;
    constexpr int32_t kNumberCycle = 11, kSpecialNumber = 7;
    constexpr uint32_t kPlayerTeam = 3328, kPlayerNumber = 12, kPlayerSide = 14, kPlayerX = 1136, kPlayerZ = 1144;
    constexpr uint32_t kTeamNeighbours = 240;  // words in the team record: player indices
    constexpr uint32_t kSetPendingAction = 0x0C0B96DC, kRequestWithBit = 0x0C0B5A7E;
    constexpr uint32_t kCollectNeighbours = 0x0C0E1816;  // player_collect_team_neighbours(count, side, flag, x, z)
    constexpr uint32_t kCode24 = 24, kCode25 = 25, kCode26 = 26, kCode27 = 27, kCode28 = 28;
    constexpr uint32_t kTable24 = 0x0C138A60, kTable25And27 = 0x0C138AB0, kTable26 = 0x0C139590, kTable28 = 0x0C139E00;
    constexpr uint32_t kTableSpecial = 0x0C1395E0;
    constexpr uint32_t kRequestFirst = 0, kRequestSecond = 6;
    constexpr uint32_t kPendingCode = 180;
    constexpr uint32_t kMateRequestA = 0, kMateRequestB = 30, kMateRequestC = 3;
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const uint32_t state = load<uint32_t>(context.address + kCtxState);
    const uint32_t player = ctx.player(static_cast<int32_t>(load<uint32_t>(state + kStateActive)));
    const uint32_t team = load<uint32_t>(player + kPlayerTeam);
    const int32_t ticks = load<int32_t>(load<uint32_t>(context.address + kCtxMatchRecord) + kMatchTicks);
    const int32_t listed = ticks % 2 != 0 ? 3 : 4;

    uint32_t table;
    switch (code) {
        case kCode24: table = kTable24; break;
        case kCode25:
        case kCode27: table = kTable25And27; break;
        case kCode26: table = kTable26; break;
        case kCode28: table = kTable28; break;
        default: return 0;
    }
    const uint32_t options = load<uint32_t>(context.address + kCtxOptions);
    if (load<uint8_t>(options + kOptionsMode) == kSpecialOptionsMode && (code == kCode24 || code == kCode25)) {
        // The side entry is located again for its second byte, as the original does.
        auto side_entry = [&] {
            const int32_t side = load<int8_t>(player + kPlayerSide);
            return options + kOptionsSides + static_cast<uint32_t>(side * static_cast<int32_t>(kSideEntrySize));
        };
        if (load<int8_t>(side_entry() + kSideKind) == kSpecialKind && load<int8_t>(side_entry() + kSideEnabled) != 0 &&
            game_mod(load<int8_t>(player + kPlayerNumber), kNumberCycle) == kSpecialNumber) {
            table = kTableSpecial;
        }
    }
    call_game<void>(kRequestWithBit, team, table, kRequestFirst, kRequestSecond);
    call_game<void>(kSetPendingAction, 0u, kPendingCode, 0.0f, 0.0f);
    call_game<void>(kCollectNeighbours, static_cast<uint32_t>(listed),
                    static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSide))), 1u,
                    load<float>(player + kPlayerX), load<float>(player + kPlayerZ));
    for (int32_t i = 1; i < listed; ++i) {
        const uint32_t ownTeam = ctx.team(load<int8_t>(player + kPlayerSide));
        const uint32_t mate = ctx.player(static_cast<int32_t>(load<uint32_t>(ownTeam + kTeamNeighbours + 4 * i)));
        call_game<void>(kSetActionRequest, load<uint32_t>(mate + kPlayerTeam), kMateRequestA, kMateRequestB,
                        kMateRequestC);
    }
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B5A7E, player_request_action_with_bit, game::player::player_request_action_with_bit)
VS2_GAME_FUNCTION(0x0C0B5B98, player_request_table_action, game::player::player_request_table_action)
VS2_GAME_FUNCTION(0x0C0B809C, player_request_pair_restart, game::player::player_request_pair_restart)
VS2_GAME_FUNCTION(0x0C0B5C7A, player_request_action_with_mates, game::player::player_request_action_with_mates)
