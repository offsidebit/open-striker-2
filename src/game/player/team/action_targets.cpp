// The team's action targets: each frame the attacking team looks at where its named player (the match state's +80)
// is heading - the map cell in the direction of its axis target and the band of the pitch it is in - and picks up to
// two target codes from the team's tables, then hands them to the players' AIs.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kIsSwitchCandidate = 0x0C0FF904;  // player_is_switch_candidate(team) -> 1 when it may switch
constexpr uint32_t kApplyActionSlots = 0x0C10235A;   // player_apply_action_slots(team)
constexpr uint32_t kAxisValue = 0x0C0C9A04;          // player_get_axis_value(state) -> s8 code
constexpr uint32_t kKindFlagTest = 0x0C10A056;       // player_kind_flag_test(kind, mask) -> non-zero when set
constexpr uint32_t kMoveAxis = 0x0C0C984A;           // player_move_axis(state, mode, out x, out z)
constexpr uint32_t kCellFlags = 0x0C0E17F2;          // map_cell_flags_at(team index, heading) -> s8 cell code
constexpr uint32_t kSetActionTarget = 0x0C10224E;    // player_set_action_target(team, code, target a, target b)

// Fields of the team record.
constexpr uint32_t kTeamIndex = 0;              // s8
constexpr uint32_t kTeamBandUpper = 58, kTeamBandLower = 59;  // s8: band bytes for z above / below a line
constexpr uint32_t kTeamBandLineA = 64, kTeamBandLineB = 68;  // floats, scaled by 6
constexpr uint32_t kTeamCheckSlots = 124;       // s8: non-zero checks the slots' players before handing over
constexpr uint32_t kTeamFlag192 = 192;          // s8: non-zero skips the update
constexpr uint32_t kTeamTableSet = 284;         // s8: which set of three target tables
constexpr uint32_t kTeamMode = 331;             // s8: 1 or 2 pick the table directly
constexpr uint32_t kTeamTargetRule = 334;       // s8: 2 filters targets 12/13
constexpr uint32_t kTeamSlotByteA = 371, kTeamSlotByteB = 372;  // s8 slot numbers into kTeamSlotNumbers
constexpr uint32_t kTeamSlotNumbers = 387 - 47;  // bytes indexed by slot number (from 47)
constexpr uint32_t kTeamTargetMap = 336 - 47;    // bytes indexed by a target code (from 47)
constexpr uint32_t kTeamOwnerMode = 628;        // s8: 4 means "no owner"
constexpr uint32_t kTeamSlotCount = 660;        // word: slots already stored
constexpr uint32_t kTeamSlotPlayers = 676;      // words: the player index of each slot
constexpr uint32_t kTeamPlayerAxis = 688;       // s8 of a team: the axis mode of its players

// Fields of players and their AI state records.
constexpr uint32_t kPlayerNumber = 12;   // s8
constexpr uint32_t kPlayerTeam = 14;     // s8: index into MatchContext::team
constexpr uint32_t kPlayerZ = 1144;
constexpr uint32_t kPlayerState = 3328;  // pointer: the AI state record
constexpr uint32_t kStateSpecial = 15;   // s8 of a state record: 1 blocks the hand-over
constexpr uint32_t kStateCode = 17;      // s8
constexpr uint32_t kStateKindA = 176, kStateKindB = 177;  // s8 kinds tested with mask 12
constexpr uint32_t kStateAltTable = 178;  // s8: non-zero uses the second half of the code table
constexpr uint32_t kStateTargetX = 524, kStateTargetZ = 528;

// Fields of the match state and world.
constexpr uint32_t kMatchStateNamed = 80;      // word: index of the named player
constexpr uint32_t kMatchStateTeam = 88;       // word: the attacking team's index
constexpr uint32_t kMatchStateOtherTeam = 52;  // word
constexpr uint32_t kWorldMode = 0;             // s8
constexpr uint32_t kWorldBallZ = 14692;        // float

constexpr uint32_t kTargetTables = 0x0C13AFA4;  // three pointers per table set, each to 24 two-byte rows
constexpr int8_t kNoTarget = -2;
constexpr int8_t kAxisCode = 3;
constexpr int8_t kWorldModeIdle = 2;
constexpr int8_t kNoOwner = 4;
constexpr float kBandScale = 6.0f;
constexpr float kNearCentre = 0x1.0af5c2p+5f;  // 33.37 (0x42057AE1)

// The code of the cell the named player heads for, adjusted by the pitch band it is in: a code from the first half
// of the table, or the second when the state's +178 is set.
int32_t cell_code(int8_t cell, int8_t band, bool belowA, bool aboveB, bool alternate) {
    int32_t code;
    switch (cell) {
        case 1: code = band != 0 ? 2 : 1; break;
        case 0: code = belowA ? 0 : 1; break;
        case 2: code = aboveB ? 3 : 2; break;
        case 3: code = belowA ? 4 : 5; break;
        case 4: code = aboveB ? 7 : 6; break;
        case 5: code = belowA ? 8 : 9; break;
        case 7: code = aboveB ? 11 : 10; break;
        default: code = band != 0 ? 10 : 9; break;
    }
    constexpr int32_t kAlternateCodes = 12;
    return alternate ? code + kAlternateCodes : code;
}

}  // namespace

// team_update_action_targets(team): once the team has stored action slots, applies them when the team may switch.
// Otherwise, for the attacking team with play running, picks two targets for the named player's situation and hands
// them over.
void team_update_action_targets(uint32_t team, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 44;  // five registers, fr15, pr and four words of locals
    const GuestFrame frame(kFrameBytes);
    constexpr uint32_t kLocalZ = 0, kLocalX = 4, kLocalCode = 8, kLocalTargets = 12;
    const MatchContext match(context);

    if (load<uint32_t>(team + kTeamSlotCount) != 0) {
        if (call_game<int32_t>(kIsSwitchCandidate, team) == 1) call_game<void>(kApplyActionSlots, team);
        return;
    }
    if (load<int8_t>(team + kTeamFlag192) != 0) return;
    if (static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(team + kTeamIndex))) !=
        load<uint32_t>(match.state() + kMatchStateTeam)) {
        return;
    }
    if (load<uint32_t>(match.state() + kMatchStateOtherTeam) != load<uint32_t>(match.state() + kMatchStateTeam)) {
        return;
    }
    if (load<int8_t>(match.world() + kWorldMode) == kWorldModeIdle) return;

    const uint32_t named = match.player(load<int32_t>(match.state() + kMatchStateNamed));
    const uint32_t state = load<uint32_t>(named + kPlayerState);
    const uint32_t stateCode = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(state + kStateCode)));
    store<uint32_t>(frame[kLocalCode], stateCode);
    if (static_cast<int8_t>(call_game<uint32_t>(kAxisValue, state)) != kAxisCode) return;
    const auto kind_flag = [&](uint32_t offset) {
        const int32_t kind = load<int8_t>(state + offset);
        return call_game<int32_t>(kKindFlagTest, static_cast<uint32_t>(kind), 12u) != 0;
    };
    if (kind_flag(kStateKindB)) return;

    // Where the named player's axis target lies, and the map cell in that direction.
    const uint32_t axisMode = static_cast<uint32_t>(
        static_cast<int32_t>(load<int8_t>(match.team(load<int8_t>(named + kPlayerTeam)) + kTeamPlayerAxis)));
    call_game<void>(kMoveAxis, state, axisMode, frame[kLocalX], frame[kLocalZ]);
    const float dz = load<float>(state + kStateTargetZ) - load<float>(frame[kLocalZ]);
    const float dx = load<float>(state + kStateTargetX) - load<float>(frame[kLocalX]);
    const uint32_t routine = load<uint32_t>(context.address);  // the context's direction routine (dx, dz)
    const uint32_t heading = static_cast<uint16_t>(call_game<uint32_t>(routine, dx, dz));
    const int8_t cell = static_cast<int8_t>(call_game<uint32_t>(
        kCellFlags, static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(named + kPlayerTeam))), heading));

    // The band of the pitch the named player is in, against three lines.
    const float z = load<float>(named + kPlayerZ);
    const auto band = [&](float line) { return load<int8_t>(team + (z > line ? kTeamBandUpper : kTeamBandLower)); };
    const int8_t ownBand = band(load<float>(frame[kLocalZ]));
    const bool belowA = band(kBandScale * load<float>(team + kTeamBandLineA) + load<float>(frame[kLocalZ])) == 0;
    const bool aboveB = band(kBandScale * load<float>(team + kTeamBandLineB) + load<float>(frame[kLocalZ])) == 1;
    const int32_t code = cell_code(cell, ownBand, belowA, aboveB, load<int8_t>(state + kStateAltTable) != 0);

    // Which of the three tables of the set: 1 directly, else by the named player's slot.
    const int8_t number = load<int8_t>(named + kPlayerNumber);
    const auto slot_number = [&](uint32_t slotByte) {
        return load<int8_t>(team + kTeamSlotNumbers + static_cast<uint32_t>(load<int8_t>(team + slotByte)));
    };
    uint32_t table;
    const int8_t mode = load<int8_t>(team + kTeamMode);
    if (mode == 1) {
        table = 1;
    } else if (mode == 2) {
        table = slot_number(kTeamSlotByteA) == number ? 0 : 2;
    } else if (slot_number(kTeamSlotByteA) == number) {
        table = 0;
    } else {
        table = slot_number(kTeamSlotByteB) == number ? 1 : 2;
    }
    const int32_t set = load<int8_t>(team + kTeamTableSet);
    const uint32_t rows = load<uint32_t>(kTargetTables + 4 * (3 * static_cast<uint32_t>(set) + table));
    const uint32_t targets = frame[kLocalTargets];
    for (uint32_t i = 0; i < 2; ++i) {
        store<uint8_t>(targets + i, load<uint8_t>(rows + 2 * static_cast<uint32_t>(code) + i));
    }
    if (load<int8_t>(targets) == kNoTarget) return;

    // Map the codes through the team's table.
    for (uint32_t i = 0; i < 2; ++i) {
        if (load<int8_t>(targets + i) == kNoTarget) continue;
        const uint32_t entry = team + kTeamTargetMap + static_cast<uint32_t>(load<int8_t>(targets + i));
        store<uint8_t>(targets + i, load<uint8_t>(entry));
    }

    // Targets 12 and 13 depend on the owner (and are dropped near the middle or for the wrong kind).
    if (load<int8_t>(team + kTeamTargetRule) == 2) {
        for (uint32_t i = 0; i < 2; ++i) {
            const int8_t target = load<int8_t>(targets + i);
            if (target != 12 && target != 13) continue;
            if (std::fabs(load<float>(match.world() + kWorldBallZ)) > kNearCentre || kind_flag(kStateKindA)) {
                store<int8_t>(targets + i, kNoTarget);
            } else if (load<int8_t>(team + kTeamOwnerMode) == kNoOwner) {
                if (i == 1) store<int8_t>(targets + i, kNoTarget);
            } else {
                store<int8_t>(targets + i, load<int8_t>(team + kTeamOwnerMode) != 0 ? 13 : 12);
            }
        }
    }

    // A slot whose player is special blocks the hand-over.
    if (load<int8_t>(team + kTeamCheckSlots) != 0) {
        for (uint32_t i = 0; i < 2; ++i) {
            if (load<int8_t>(targets + i) == kNoTarget) continue;
            const uint32_t player = match.player(load<int32_t>(team + kTeamSlotPlayers + 4 * i));
            if (load<int8_t>(load<uint32_t>(player + kPlayerState) + kStateSpecial) == 1) return;
        }
    }
    call_game<void>(kSetActionTarget, team, load<uint32_t>(frame[kLocalCode]),
                    static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(targets))),
                    static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(targets + 1))));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C101E40, team_update_action_targets, game::player::team_update_action_targets)
