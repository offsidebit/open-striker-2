// Copies between a player record and the two team records through the collision resolver.
#include "abi.h"
#include "guest.h"
#include "player/context.h"
#include "player/fields.h"
#include "player/player.h"
#include "player/team/functions.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRecordSide = 8;        // byte in the record: the team it belongs to
constexpr uint32_t kTeamMarkerA = 792, kTeamMarkerB = 796;  // words in a team record
constexpr uint32_t kTeamSlot = 0;          // byte in a team record

}  // namespace

namespace {

int32_t marker(uint32_t team, uint32_t which) { return load<int32_t>(team + which); }

// Gives the `count` players another number where their slot is blocked or taken twice.
void reassign(uint32_t record, uint32_t team, int32_t count, PlayerNumbers& players) {
    call::team_reassign_blocked_slots(record, static_cast<int32_t>(load<int8_t>(team + kTeamSlot)), count, players);
}

// The same for the team's two markers, and for its second one alone.
void reassign_both_markers(uint32_t record, uint32_t team) {
    PlayerNumbers players{{marker(team, kTeamMarkerA), marker(team, kTeamMarkerB)}};
    reassign(record, team, 2, players);
    store<int32_t>(team + kTeamMarkerA, players.number[0]);
    store<int32_t>(team + kTeamMarkerB, players.number[1]);
}
void reassign_second_marker(uint32_t record, uint32_t team) {
    PlayerNumbers players{{marker(team, kTeamMarkerB)}};
    reassign(record, team, 1, players);
    store<int32_t>(team + kTeamMarkerB, players.number[0]);
}

}  // namespace

// The two markers (+792, +796) of the record's team.
void player_sync_pos_slot(uint32_t record, ContextPointer context) {
    reassign_both_markers(record, MatchContext(context).team(load<uint8_t>(record + kRecordSide)));
}

// For both teams: the record's own team has both markers resolved together, the other team only its second marker.
void player_sync_pos_vec(uint32_t record, ContextPointer context) {
    const MatchContext ctx(context);
    for (int32_t index = 0; index < 2; ++index) {
        const uint32_t team = ctx.team(index);
        if (static_cast<uint32_t>(index) == load<uint8_t>(record + kRecordSide))
            reassign_both_markers(record, team);
        else
            reassign_second_marker(record, team);
    }
}

// Like player_sync_pos_vec for the three input bytes (+24, +25, +26) of the record: the record's own team resolves
// them as three values, the other team resolves its second marker.
void player_sync_from_input(uint32_t record, ContextPointer context) {
    constexpr uint32_t kInputs = 24;
    const MatchContext ctx(context);
    for (int32_t index = 0; index < 2; ++index) {
        const uint32_t team = ctx.team(index);
        if (static_cast<uint32_t>(index) != load<uint8_t>(record + kRecordSide)) {
            reassign_second_marker(record, team);
            continue;
        }
        PlayerNumbers players;
        for (uint32_t i = 0; i < 3; ++i) players.number[i] = load<int8_t>(record + kInputs + i);
        reassign(record, team, 3, players);
        for (uint32_t i = 0; i < 3; ++i) store<uint8_t>(record + kInputs + i, static_cast<uint8_t>(players.number[i]));
    }
}

// Resolves the record's two flag bytes (+80, +81) against the team markers: for the record's own team the first
// marker and the flag bytes are resolved together (two values when the flags agree, otherwise three, with the pair
// swapped when the second marker equals the second flag), for the other team only the second marker is.
void player_sync_flags(uint32_t record, ContextPointer context) {
    constexpr uint32_t kFlagA = 80, kFlagB = 81;
    const MatchContext ctx(context);
    for (int32_t index = 0; index < 2; ++index) {
        const uint32_t team = ctx.team(index);
        if (static_cast<uint32_t>(index) != load<uint8_t>(record + kRecordSide)) {
            reassign_second_marker(record, team);
            continue;
        }
        const uint8_t flagA = load<uint8_t>(record + kFlagA), flagB = load<uint8_t>(record + kFlagB);
        PlayerNumbers players{{marker(team, kTeamMarkerA)}};
        if (flagA == flagB) {
            players.number[1] = flagB;
            reassign(record, team, 2, players);
            store<uint8_t>(record + kFlagA, static_cast<uint8_t>(players.number[1]));
            store<uint8_t>(record + kFlagB, static_cast<uint8_t>(players.number[1]));
        } else {
            const bool swapped = marker(team, kTeamMarkerB) == flagB;
            players.number[1] = swapped ? flagB : flagA;
            players.number[2] = swapped ? flagA : flagB;
            reassign(record, team, 3, players);
            store<uint8_t>(record + (swapped ? kFlagB : kFlagA), static_cast<uint8_t>(players.number[1]));
            store<uint8_t>(record + (swapped ? kFlagA : kFlagB), static_cast<uint8_t>(players.number[2]));
        }
        store<int32_t>(team + kTeamMarkerA, players.number[0]);
        store<int32_t>(team + kTeamMarkerB, players.number[1]);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F522A, player_sync_pos_slot, game::player::player_sync_pos_slot)
VS2_GAME_FUNCTION(0x0C0F5422, player_sync_pos_vec, game::player::player_sync_pos_vec)
VS2_GAME_FUNCTION(0x0C0F538A, player_sync_from_input, game::player::player_sync_from_input)
VS2_GAME_FUNCTION(0x0C0F5276, player_sync_flags, game::player::player_sync_flags)
