// Event lists, team-record lookups and small predicates of the player code.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPlayerRecordTeamByte = 0x0E;   // byte in a record from the player table: team index
constexpr uint32_t kPlayerFieldReturned = 0x78;    // byte returned by the two "active" accessors
constexpr uint32_t kPlayerSlotNumber = 0x44;       // s16: index into the object array

// Team record that a record from the player table belongs to.
uint32_t team_of_listed_player(const MatchContext& context, int32_t playerIndex) {
    const uint32_t record = context.player(playerIndex);
    return context.team(load<int8_t>(record + kPlayerRecordTeamByte));
}

// Position of `playerIndex` in the list, or -1. Entries are matched on the word at +4.
int32_t find_in_list(uint32_t list, uint32_t playerIndex) {
    const uint32_t count = load<uint8_t>(list);
    for (int32_t i = 0; i < static_cast<int32_t>(count); ++i) {
        if (load<uint32_t>(list + kEventListEntries + kEventEntrySize * i + 4) == playerIndex) return i;
    }
    return -1;
}

// Byte at the start of the matching entry, or 0 when there is none.
int32_t first_byte_in_list(uint32_t list, uint32_t playerIndex) {
    const uint32_t count = load<uint8_t>(list);
    for (int32_t i = 0; i < static_cast<int32_t>(count); ++i) {
        const uint32_t entry = list + kEventListEntries + kEventEntrySize * i;
        if (load<uint32_t>(entry + 4) == playerIndex) return load<int8_t>(entry);
    }
    return 0;
}

}  // namespace

// Position of the player in list A, which only applies to players whose team flag is 0; otherwise -1.
int32_t player_list_a_index_of_player(uint32_t playerIndex, ContextPointer context) {
    const MatchContext ctx(context);
    if (load<int8_t>(team_of_listed_player(ctx, playerIndex) + kTeamListFlag) != 0) return -1;
    if (load<uint8_t>(kEventListA) == 0) return -1;
    return find_in_list(kEventListA, playerIndex);
}

// The same for list B and teams whose flag is 1.
int32_t player_list_b_index_of_player(uint32_t playerIndex, ContextPointer context) {
    const MatchContext ctx(context);
    if (load<int8_t>(team_of_listed_player(ctx, playerIndex) + kTeamListFlag) != 1) return -1;
    if (load<uint8_t>(kEventListB) == 0) return -1;
    return find_in_list(kEventListB, playerIndex);
}

// First byte of the entry of list A that belongs to the player (0 when absent or the team flag is not 0).
int32_t player_list_a_first_byte(uint32_t playerIndex, ContextPointer context) {
    const MatchContext ctx(context);
    if (load<int8_t>(team_of_listed_player(ctx, playerIndex) + kTeamListFlag) != 0) return 0;
    if (load<uint8_t>(kEventListA) == 0) return 0;
    return first_byte_in_list(kEventListA, playerIndex);
}

// The same for list B and a team flag of 1.
int32_t player_list_b_first_byte(uint32_t playerIndex, ContextPointer context) {
    const MatchContext ctx(context);
    if (load<int8_t>(team_of_listed_player(ctx, playerIndex) + kTeamListFlag) != 1) return 0;
    if (load<uint8_t>(kEventListB) == 0) return 0;
    return first_byte_in_list(kEventListB, playerIndex);
}

// The queue counts are capped at 10 (a count of 11 or more is cut back).
void player_event_queue_clamp(int32_t count) {
    if (count >= kEventListMax + 1) store<uint8_t>(kEventListB, kEventListMax);
}

void player_event_queue2_clamp(int32_t count) {
    if (count >= kEventListMax + 1) store<uint8_t>(kEventListA, kEventListMax);
}

// Tests the flag bit that belongs to a kind 0..3 (bits 1, 2, 4, 8) in a flag word.
int32_t player_kind_flag_test(uint32_t kind, uint32_t flags) {
    switch (kind & 0xFF) {
        case 0: return (flags & 1) != 0;
        case 1: return (flags & 2) != 0;
        case 2: return (flags & 4) != 0;
        case 3: return (flags & 8) != 0;
        default: return 0;
    }
}

// Returns the player's byte at +0x78 when its team's list flag is 1.
int32_t player_get_field78_active(uint32_t player, ContextPointer context) {
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeamIndex));
    if (load<int8_t>(team + kTeamListFlag) == 1) return load<int8_t>(player + kPlayerFieldReturned);
    return 0;
}

// ... and when the flag is 0.
int32_t player_get_field78_inactive(uint32_t player, ContextPointer context) {
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeamIndex));
    if (load<int8_t>(team + kTeamListFlag) == 0) return load<int8_t>(player + kPlayerFieldReturned);
    return 0;
}

// When the team's word at +0x310 is 0, the player's two previous-state words (+0x38, +0x3C) take its current word
// +0x34, its words at +0x4C and +0x50 are cleared, and byte +0x65 is copied to +0x66.
void player_reset_move_state(uint32_t player, ContextPointer context) {
    constexpr uint32_t kTeamResetGate = 0x310;
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeamIndex));
    if (load<uint32_t>(team + kTeamResetGate) != 0) return;
    const uint32_t current = load<uint32_t>(player + 0x34);
    store<uint32_t>(player + 0x3C, current);
    store<uint32_t>(player + 0x38, current);
    store<uint32_t>(player + 0x50, 0);
    store<uint32_t>(player + 0x4C, 0);
    store<uint8_t>(player + 0x66, load<uint8_t>(player + 0x65));
}

// True while the match state is in one of the "owned" states (2, 3, 4, 5, 8); for all but state 2 the owner id in the
// state record (+0x50) must also match the world's id (+0x38A8).
int32_t player_check_match_owner(ContextPointer context) {
    constexpr uint32_t kWorldOwner = 0x38A8;
    constexpr uint32_t kStateOwner = 0x50;
    const MatchContext ctx(context);
    const uint32_t state = ctx.state();
    const int32_t code = load<int32_t>(state + 4);
    if (code == 2) return 1;
    if (code != 4 && code != 3 && code != 5 && code != 8) return 0;
    return load<uint32_t>(ctx.world() + kWorldOwner) == load<uint32_t>(ctx.state() + kStateOwner) ? 1 : 0;
}

// Whether the player counts as a certain kind of role: yes when either flag byte of its record (+0x0F or +0xD6 in
// the record at +0xD00) is 1; otherwise decided by the type code of its object (+0x11): 'F' and '7' compare the
// object's two floats against the player's float at +0x4A0, '8' is yes, anything else no.
int32_t player_role_check_0x11(uint32_t player, ContextPointer context) {
    constexpr uint32_t kRecordPointer = 0xD00;
    constexpr uint32_t kFlagA = 0x0F, kFlagB = 0xD6;
    constexpr uint32_t kTypeCode = 0x11;
    constexpr uint8_t kTypeF = 70, kType7 = 55, kType8 = 56;
    constexpr uint32_t kObjectLow = 0x60, kObjectHigh = 0x58;
    constexpr uint32_t kPlayerFloat = 0x4A0;
    const MatchContext ctx(context);
    const uint32_t record = load<uint32_t>(player + kRecordPointer);
    if (load<int8_t>(record + kFlagA) == 1) return 1;
    if (load<int8_t>(record + kFlagB) == 1) return 1;
    const uint32_t object = load<uint32_t>(ctx.object_array() + 4 * load<int16_t>(player + kPlayerSlotNumber));
    const uint8_t type = load<uint8_t>(object + kTypeCode);
    if (type == kType8) return 1;
    if (type != kTypeF && type != kType7) return 0;
    const float twice = 1.0f + 1.0f;
    const float limit = load<float>(object + kObjectLow) - load<float>(object + kObjectHigh) * twice;
    return limit > load<float>(player + kPlayerFloat) ? 1 : 0;
}

// Visibility gate on a match record: when the state byte at 0x0C29E168 is 5, true if the global float at 0x0C285C48
// exceeds the team's +0x94; otherwise false only when the team's +0x94 exceeds a limit (6, or 4 while 0x0C285C28 is
// set) and its +0xA4 also exceeds 4.
int32_t player_vis_check_gate(uint32_t match) {
    constexpr uint32_t kTeamPointer = 0xD00;
    constexpr uint32_t kState = 0x0C29E168;
    constexpr uint32_t kGlobalFloat = 0x0C285C48;
    constexpr uint32_t kFlag = 0x0C285C28;
    constexpr uint32_t kTeamA = 0x94, kTeamB = 0xA4;
    constexpr int8_t kStateFive = 5;
    const uint32_t team = load<uint32_t>(match + kTeamPointer);
    if (load<int8_t>(kState) == kStateFive) return load<float>(kGlobalFloat) > load<float>(team + kTeamA) ? 1 : 0;
    const float limit = load<int8_t>(kFlag) != 0 ? 4.0f : 6.0f;
    if (load<float>(team + kTeamA) > limit && load<float>(team + kTeamB) > 4.0f) return 0;
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E511E, player_list_a_index_of_player, game::player::player_list_a_index_of_player)
VS2_GAME_FUNCTION(0x0C0E5198, player_list_b_index_of_player, game::player::player_list_b_index_of_player)
VS2_GAME_FUNCTION(0x0C0E51EA, player_list_a_first_byte, game::player::player_list_a_first_byte)
VS2_GAME_FUNCTION(0x0C0E523E, player_list_b_first_byte, game::player::player_list_b_first_byte)
VS2_GAME_FUNCTION(0x0C10296A, player_event_queue_clamp, game::player::player_event_queue_clamp)
VS2_GAME_FUNCTION(0x0C104CC0, player_event_queue2_clamp, game::player::player_event_queue2_clamp)
VS2_GAME_FUNCTION(0x0C10A056, player_kind_flag_test, game::player::player_kind_flag_test)
VS2_GAME_FUNCTION(0x0C0E52C2, player_get_field78_active, game::player::player_get_field78_active)
VS2_GAME_FUNCTION(0x0C0E52A4, player_get_field78_inactive, game::player::player_get_field78_inactive)
VS2_GAME_FUNCTION(0x0C0E6A66, player_reset_move_state, game::player::player_reset_move_state)
VS2_GAME_FUNCTION(0x0C0E4BD8, player_check_match_owner, game::player::player_check_match_owner)
VS2_GAME_FUNCTION(0x0C0E4B7C, player_role_check_0x11, game::player::player_role_check_0x11)
VS2_GAME_FUNCTION(0x0C0E12BC, player_vis_check_gate, game::player::player_vis_check_gate)
