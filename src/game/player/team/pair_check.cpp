// Small checks and request pickers of the player and ball code.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kCheckMatchOwner = 0x0C0E4BD8;   // player_check_match_owner() -> 1 when it holds
constexpr uint32_t kSetActionRequest = 0x0C0B5A5A;  // ball_set_action_request(owner, table, a, b)
constexpr uint32_t kPlayerPositionX = 1136, kPlayerPositionZ = 1144;
constexpr uint32_t kPlayerTeamRecord = 3328;

}  // namespace

// True (1) when none of the 22 players blocks the restart. With the match-owner check holding, the world must have
// no pending word (+14524) and a count (+15492) below 10 first. Then every player whose team record's slot (+628) is
// active (+19) blocks when the slot kind (+24) is 1 together with the team byte +741 being 1, or when the slot's type
// (+16) is 14.
int32_t player_check_no_blocking_holder(ContextPointer context) {
    constexpr uint32_t kWorldPending = 14524, kWorldCount = 15492;
    constexpr int32_t kCountLimit = 10;
    constexpr uint32_t kTeamSlot = 628, kSlotActive = 19, kSlotKind = 24, kSlotType = 16, kTeamFlag = 741;
    constexpr uint8_t kKindHolder = 1, kTypeHolder = 14;
    constexpr int32_t kPlayers = 22;
    const GuestFrame frame(4);
    const MatchContext ctx(context);
    if (call_game<int32_t>(kCheckMatchOwner) != 0) {
        if (load<uint32_t>(ctx.world() + kWorldPending) != 0) return 0;
        if (load<int32_t>(ctx.world() + kWorldCount) >= kCountLimit) return 0;
    }
    for (int32_t index = 0; index < kPlayers; ++index) {
        const uint32_t team = load<uint32_t>(ctx.player(index) + kPlayerTeamRecord);
        const uint32_t slot = load<uint32_t>(team + kTeamSlot);
        if (load<int8_t>(slot + kSlotActive) == 0) continue;
        if (load<uint8_t>(slot + kSlotKind) == kKindHolder && load<int8_t>(team + kTeamFlag) == 1) return 0;
        if (load<uint8_t>(slot + kSlotType) == kTypeHolder) return 0;
    }
    return 1;
}

// Requests one of six canned ball actions at random (a table address of the per-case data is passed on to
// ball_set_action_request with parameters 0 and 6): the match mode byte (+9 of the options record) being 2 rolls
// 0..5 over six cases, any other mode rolls 0..4 over five. A roll outside the range keeps the last table.
void player_request_random_action(uint32_t owner, ContextPointer context) {
    constexpr uint32_t kCtxOptionsWord = 12, kOptionsMode = 9;
    constexpr uint32_t kTableA = 0x0C139720, kTableB = 0x0C139DE0, kTableC = 0x0C1396E0, kTableD = 0x0C139DC0;
    constexpr uint32_t kTableE = 0x0C139700, kTableF = 0x0C1396C0;
    constexpr uint8_t kModeSix = 2;
    constexpr uint32_t kFrameBytes = 16;
    constexpr uint32_t kSixCases = 0x40C00000, kFiveCases = 0x40A00000;  // 6.0f, 5.0f
    uint32_t table;
    {
        const GuestFrame frame(kFrameBytes);
        const uint32_t options = load<uint32_t>(context.address + kCtxOptionsWord);
        if (load<uint8_t>(options + kOptionsMode) == kModeSix) {
            const float roll = call_game<float>(refs::kRandomAbs) * float_from_bits(kSixCases);
            switch (static_cast<int32_t>(op_ftrc(roll))) {
                case 0: table = kTableC; break;
                case 1: table = kTableD; break;
                case 2: table = kTableB; break;
                case 3:
                case 4: table = kTableE; break;
                default: table = kTableA; break;
            }
        } else {
            const float roll = call_game<float>(refs::kRandomAbs) * float_from_bits(kFiveCases);
            switch (static_cast<int32_t>(op_ftrc(roll))) {
                case 0: table = kTableC; break;
                case 1: table = kTableD; break;
                case 2: table = kTableB; break;
                case 3: table = kTableF; break;
                case 4: table = kTableA; break;
                default: table = kTableB; break;
            }
        }
    }
    tail_call_game<void>(kSetActionRequest, owner, table, 0u, 6u);
}

// True (1) when the distance between two players is not blocked by the situation of the match. The distance is
// measured on the floor plane (+1136/+1144) and compared with a limit chosen by the kind byte (+204) of the record
// behind context word +28: kinds 30/31 use 3.8 or 3.6 units depending on whether the first player's side byte
// matches the side word of the slot player's team (+500) or of the match state (+176), 7 and the other kinds need
// more than 5 units (7 not while the second player's team is in state 11, the others not while bit 6 of the team
// word +480 is set), 8 measures against a point behind a position scaled from the first player's slot record and
// needs more than 2.5 (or 8 for a player not on the state's side), and 10 needs more than 4. A rejection gives 0;
// afterwards the special mode 14 of the match clock record (+52, halfword +16) overrides it with 1 when one of the two
// players is on the side kept in a global and both have a zero id (+68).
int32_t player_pair_distance_check(uint32_t first, uint32_t second, ContextPointer context) {
    constexpr uint32_t kCtxKindRecord = 28, kKindByte = 204;
    constexpr uint32_t kCtxState = 8, kStateSlot = 176, kCtxClock = 52, kClockMode = 16;
    constexpr uint32_t kPlayerSide = 12, kPlayerSlotIndex = 14, kPlayerId = 68;
    constexpr uint32_t kTeamSideWord = 500, kTeamState = 484, kTeamFlags = 480, kTeamFlagBit = 0x40;
    constexpr uint32_t kSlotRecords = 76, kSlotScale = 72;
    constexpr uint32_t kSelectedSide = 0x0C2E6764;
    constexpr int32_t kModeRestart = 14, kTeamStateBusy = 11;
    const float kTiny = float_from_bits(0x33D6BF94);
    const float kFive = float_from_bits(0x40A00000);
    const float kNear = float_from_bits(0x40733333), kNearer = float_from_bits(0x40666666);
    const float kAnchorBack = float_from_bits(0x40B851EB), kSlotUnit = 53.5f;
    const float kSlotNear = float_from_bits(0x40200000), kSlotFar = float_from_bits(0x41000000);
    const float kFour = float_from_bits(0x40800000);
    const MatchContext ctx(context);
    int32_t result = 1;
    const uint32_t kind = load<uint8_t>(load<uint32_t>(context.address + kCtxKindRecord) + kKindByte);
    const float dx = load<float>(second + kPlayerPositionX) - load<float>(first + kPlayerPositionX);
    const float dz = load<float>(second + kPlayerPositionZ) - load<float>(first + kPlayerPositionZ);
    const float squared = dx * dx + dz * dz;
    float distance = kTiny > squared ? 0.0f : std::sqrt(squared);
    const uint32_t second_team = load<uint32_t>(second + kPlayerTeamRecord);
    const uint32_t state = load<uint32_t>(context.address + kCtxState);
    const auto side_of_first = [&] { return static_cast<int32_t>(load<int8_t>(first + kPlayerSide)); };
    bool reject = false;
    if (kind == 30 || kind == 31) {
        const uint32_t slot_player = ctx.player(static_cast<int32_t>(load<uint32_t>(state + kStateSlot)));
        const uint32_t slot_team = load<uint32_t>(slot_player + kPlayerTeamRecord);
        if (side_of_first() == load<int32_t>(slot_team + kTeamSideWord) && distance > kNear) {
            reject = true;
        } else if (side_of_first() == load<int32_t>(state + kStateSlot) && distance > kNearer) {
            reject = true;
        }
    } else if (kind == 7) {
        reject = distance > kFive && load<int32_t>(second_team + kTeamState) != kTeamStateBusy;
    } else if (kind == 8) {
        const uint32_t slot =
            load<uint32_t>(context.address + kSlotRecords +
                           4 * static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(first + kPlayerSlotIndex))));
        const float anchor = load<float>(slot + kSlotScale) * kSlotUnit;
        const float ox = load<float>(first + kPlayerPositionX) - anchor;
        const float oz = load<float>(first + kPlayerPositionZ) - kAnchorBack;
        const float anchored = oz * oz;
        const float squared_anchor = ox * ox + anchored;
        distance = kTiny > squared_anchor ? 0.0f : std::sqrt(squared_anchor);
        const float limit = side_of_first() == load<int32_t>(state + kStateSlot) ? kSlotNear : kSlotFar;
        reject = distance > limit;
    } else if (kind == 10) {
        reject = distance > kFour;
    } else {
        reject = (load<uint32_t>(second_team + kTeamFlags) & kTeamFlagBit) != 0 || distance > kFive;
    }
    if (reject) result = 0;

    if (load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockMode) == kModeRestart) {
        const int32_t selected = static_cast<int32_t>(load<uint32_t>(kSelectedSide));
        if (side_of_first() == selected || static_cast<int32_t>(load<int8_t>(second + kPlayerSide)) == selected) {
            if (load<int16_t>(first + kPlayerId) == 0 && load<int16_t>(second + kPlayerId) == 0) result = 1;
        }
    }
    return result;
}

// Pairs the player with a player of the other team through the partner words (+500) of their +0xD00 records, and
// returns 1 when it did. The player's partner is first cleared (-2) and its number kept in a global; nothing more
// happens (0) unless the record of that number still has no partner. When player_pair_kinds_match holds, the own
// team's option entry decides: kind 37 pairs with the other team's player 9, kind 8 with its player 2. Otherwise -
// with neither team's byte +956 positive, option byte +9 not 2, the two teams' option bytes +14 at most 3 apart and
// neither team's byte +957 set - player_collect_team_neighbours lists the five players of the other team nearest to the player and the
// first of them (that team's word +256) becomes the partner, unless it is -2. The partner's record then names the
// player as its partner too.
int32_t player_pair_with_opponent(uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 28;  // four saved registers, pr, MACL and one local word
    constexpr uint32_t kPlayerNumber = 12, kPlayerOwnTeam = 14, kPlayerOtherTeam = 15;  // s8
    constexpr uint32_t kPartner = 500;      // word of the +0xD00 record: a player number, -2 for none
    constexpr int32_t kNoPartner = -2;
    constexpr uint32_t kPairingNumber = 0x0C2E6764;  // word: the number of the player being paired
    constexpr uint32_t kCtxOptions = 12, kOptionsMode = 9, kOptionsTeams = 36, kTeamEntrySize = 36;
    constexpr uint32_t kEntryKind = 8, kEntryLevel = 14;
    constexpr int8_t kKindNinth = 37, kKindSecond = 8;
    constexpr int32_t kTeamSize = 11, kNinth = 9, kSecond = 2;
    constexpr uint8_t kNoPairingMode = 2;
    constexpr int32_t kMaxLevelGap = 3;
    constexpr uint32_t kTeamBusyA = 956, kTeamBusyB = 957;  // s8 of a team record
    constexpr uint32_t kTeamNearest = 256;                   // word of a team record: first listed player
    constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
    constexpr int32_t kListed = 5;
    constexpr uint32_t kPairKindsMatch = 0x0C0BB7F8;    // player_pair_kinds_match(player)
    constexpr uint32_t kCollectNearest = 0x0C0E1816;    // player_collect_team_neighbours(count, team, flag, x, z)
    const MatchContext ctx(context);
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    auto ai_of = [&](int32_t number) { return load<uint32_t>(ctx.player(number) + kPlayerTeamRecord); };
    auto options = [&] { return load<uint32_t>(context.address + kCtxOptions); };
    auto entry_in = [&](uint32_t optionsRecord, uint32_t teamIndexOffset) {
        const int32_t index = load<int8_t>(player + teamIndexOffset);
        return optionsRecord + kOptionsTeams + static_cast<uint32_t>(index * static_cast<int32_t>(kTeamEntrySize));
    };
    auto team_entry = [&](uint32_t teamIndexOffset) { return entry_in(options(), teamIndexOffset); };

    const uint32_t ai = load<uint32_t>(player + kPlayerTeamRecord);
    store<int32_t>(ai + kPartner, kNoPartner);
    store<int32_t>(kPairingNumber, load<int8_t>(player + kPlayerNumber));
    if (load<int32_t>(ai_of(load<int8_t>(player + kPlayerNumber)) + kPartner) != kNoPartner) return 0;

    int32_t partner = kNoPartner;
    if (call_game<int32_t>(kPairKindsMatch, player) != 0) {
        if (load<int8_t>(team_entry(kPlayerOwnTeam) + kEntryKind) == kKindNinth) {
            partner = multiply_s16(static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerOtherTeam))),
                                   kTeamSize) +
                      kNinth;
        } else if (load<int8_t>(team_entry(kPlayerOwnTeam) + kEntryKind) == kKindSecond) {
            partner = multiply_s16(static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerOtherTeam))),
                                   kTeamSize) +
                      kSecond;
        }
        if (partner != kNoPartner) store<int32_t>(ai + kPartner, partner);
    }
    if (partner == kNoPartner) {
        if (load<int8_t>(ctx.team(0) + kTeamBusyA) + load<int8_t>(ctx.team(1) + kTeamBusyA) > 0) return 0;
        if (load<uint8_t>(options() + kOptionsMode) == kNoPairingMode) return 0;
        const uint32_t optionsRecord = options();
        store<uint32_t>(frame[0], optionsRecord);
        const int32_t ownLevel = load<uint8_t>(entry_in(optionsRecord, kPlayerOwnTeam) + kEntryLevel);
        const int32_t otherLevel = load<uint8_t>(entry_in(optionsRecord, kPlayerOtherTeam) + kEntryLevel);
        const int32_t gap = ownLevel - otherLevel;
        if ((gap >= 0 ? gap : -gap) > kMaxLevelGap) return 0;
        if (load<int8_t>(ctx.team(0) + kTeamBusyB) >= 1) return 0;
        if (load<int8_t>(ctx.team(1) + kTeamBusyB) >= 1) return 0;
        call_game<void>(kCollectNearest, static_cast<uint32_t>(kListed),
                        static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerOtherTeam))), 0u,
                        load<float>(player + kPlayerX), load<float>(player + kPlayerZ));
        partner = load<int32_t>(ctx.team(load<int8_t>(player + kPlayerOtherTeam)) + kTeamNearest);
        store<int32_t>(ai + kPartner, partner);
        if (partner == kNoPartner) return 0;
    }
    store<uint32_t>(ai_of(partner) + kPartner, load<uint32_t>(kPairingNumber));
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0C8014, player_check_no_blocking_holder, game::player::player_check_no_blocking_holder)
VS2_GAME_FUNCTION(0x0C0B88F0, player_request_random_action, game::player::player_request_random_action)
VS2_GAME_FUNCTION(0x0C0B8CA6, player_pair_distance_check, game::player::player_pair_distance_check)
VS2_GAME_FUNCTION(0x0C0BAE9A, player_pair_with_opponent, game::player::player_pair_with_opponent)
