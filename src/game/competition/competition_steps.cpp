// Steps the match code runs between the matches of a competition: ending the presentation of a finished match,
// releasing its sprites and assets, and copying what the players did in it into the competition's own record.
//
// Three competition records are reached through global pointers, one per match mode: the session record
// (0C2DA628, mode 3), the group stage record (0C2DB3D8, mode 1, see hud/side_menu.cpp) and the knockout record
// (0C2DB094, modes 2 and 12). Each keeps ten bytes per team: the byte +14 of each of the team's ten outfield players
// (slot records 1..10 and 12..21 of the controller; 0 and 11 are the goalkeepers) after the match. What the byte
// counts is not established; player_bind_slot_record clears it when a match starts.
#include <cstdint>

#include "abi.h"
#include "match/controller_fields.h"
#include "guest.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kStateMode = 0x08;                // match state: s16 match mode
constexpr uint32_t kStateTimer = 0x20;               // match state: s32 step timer

constexpr uint32_t kSessionRecordPointer = 0x0C2DA628;
constexpr uint32_t kGroupRecordPointer = 0x0C2DB3D8;
constexpr uint32_t kKnockoutRecordPointer = 0x0C2DB094;

// The two teams' slot records for outfield player `player` (0..9): the first team's players are slots 1..10, the
// second team's 12..21.
uint32_t first_team_player(ContextPointer context, int32_t player) {
    return load<uint32_t>(context.address + match::controller_fields::kSlotRecords + 4 * static_cast<uint32_t>(player + 1));
}
uint32_t second_team_player(ContextPointer context, int32_t player) {
    return load<uint32_t>(context.address + match::controller_fields::kSlotRecords + 4 * static_cast<uint32_t>(player + 12));
}

// Copies the byte +14 of the ten outfield players of both teams into the ten-byte rows `homeRow` and `awayRow` of
// the table at `tableOffset` of the record `recordPointer` points at. The record and its swap byte are re-read for
// every player, and the record pointer again before the second store, as the original does. A non-zero swap byte
// means the match was played with the sides exchanged: the second team's players then go to the home row.
void copy_player_bytes(ContextPointer context, uint32_t recordPointer, uint32_t swapOffset, uint32_t tableOffset,
                       int32_t homeRow, int32_t awayRow) {
    constexpr uint32_t kPlayerByte = 14;     // slot record: s8
    constexpr int32_t kRowBytes = 10, kOutfieldPlayers = 10;
    const uint32_t homeOffset = tableOffset + static_cast<uint32_t>(kRowBytes * homeRow);
    const uint32_t awayOffset = tableOffset + static_cast<uint32_t>(kRowBytes * awayRow);
    for (int32_t player = 0; player < kOutfieldPlayers; ++player) {
        const uint32_t record = load<uint32_t>(recordPointer);
        const bool swapped = load<int8_t>(record + swapOffset) != 0;
        const uint32_t home = swapped ? second_team_player(context, player) : first_team_player(context, player);
        const uint32_t away = swapped ? first_team_player(context, player) : second_team_player(context, player);
        store<int8_t>(record + homeOffset + static_cast<uint32_t>(player), load<int8_t>(home + kPlayerByte));
        store<int8_t>(load<uint32_t>(recordPointer) + awayOffset + static_cast<uint32_t>(player),
                      load<int8_t>(away + kPlayerByte));
    }
}

}  // namespace

// match_enter_phase_27_if_mode: while a match mode is set (match state +8 non-zero), moves the match to phase 27 with a
// 32-frame step timer and returns 1; returns 0 otherwise. The match state pointer is read again after the phase change.
int32_t enter_phase_27_if_mode(ContextPointer context) {
    constexpr uint32_t kSetPhase = 0x0C0BD8FA;      // match_set_play_phase(phase)
    constexpr uint32_t kPhase = 27;
    constexpr uint32_t kTimer = 32;
    GuestFrame frame(4);    // saved pr
    if (load<int16_t>(load<uint32_t>(context.address + match::controller_fields::kMatchState) + kStateMode) == 0) return 0;
    call_game(kSetPhase, kPhase);
    store<uint32_t>(load<uint32_t>(context.address + match::controller_fields::kMatchState) + kStateTimer, kTimer);
    return 1;
}

// match_release_assets: releases the match's sprites (every layer's flags), asset group 10 and the asset group listed
// for the current entry of 0C2DCEB8 (u32 index into the u32 table at 0C165254), then resets the HUD banners.
void release_match_assets() {
    constexpr uint32_t kClearSpriteFlags = 0x0C122CC0;   // sprite_layer_clear_flags_all()
    constexpr uint32_t kReleaseAssetGroup = 0x0C0EC45C;  // asset_group_release_all(group)
    constexpr uint32_t kResetBanners = 0x0C09A9AA;       // hud_reset_banners() (reads the context)
    constexpr uint32_t kMatchAssetGroup = 10;
    constexpr uint32_t kGroupIndex = 0x0C2DCEB8;         // u32
    constexpr uint32_t kGroupTable = 0x0C165254;         // u32 asset group per index
    {
        GuestFrame frame(4);    // saved pr
        call_game(kClearSpriteFlags);
        call_game(kReleaseAssetGroup, kMatchAssetGroup);
        call_game(kReleaseAssetGroup, load<uint32_t>(kGroupTable + 4 * load<uint32_t>(kGroupIndex)));
    }
    tail_call_game(kResetBanners);
}

// competition_store_player_bytes: stores the outfield players' byte +14 into the competition record of the current
// match mode:
// * mode 3, session record: the two teams of the current pairing (s16 index at +10 into the byte pairs at +4580),
//   rows of the table at +6278, swap byte +12;
// * mode 1, group stage record: group g = byte +0, matchday d = byte +1, match m = byte +2; the pairing table at
//   0C192D14 gives the two teams' places in the group (s8 pair at entry 2 * d + m), the team being 4 * g + place;
//   table at +512, swap byte +4;
// * modes 2 and 12, knockout record: competition_read_slot_pairs fills two byte pairs with the teams of the current round, and the
//   teams are looked up by their id (second byte) among the 16 two-byte cells at +12; the last cell that matches
//   wins and nothing is stored unless both teams are found; table at +80, swap byte +5.
// Other modes store nothing.
void store_competition_player_bytes(uint32_t /*unused*/, uint32_t /*unused*/, uint32_t /*unused*/,
                                    uint32_t roundFallback, ContextPointer context) {
    constexpr int16_t kSessionMode = 3, kGroupMode = 1, kKnockoutMode = 2, kKnockoutMode12 = 12;
    constexpr uint32_t kSessionPairs = 4580, kSessionPairIndex = 10, kSessionTable = 6278, kSessionSwap = 12;
    constexpr uint32_t kGroupPairings = 0x0C192D14;     // s8 place pairs, two matches per matchday
    constexpr uint32_t kGroup = 0, kMatchday = 1, kMatch = 2, kGroupTable = 512, kGroupSwap = 4;
    constexpr int32_t kTeamsPerGroup = 4;
    constexpr uint32_t kRoundTeams = 0x0C086AE4;        // competition_read_slot_pairs(record, &first, &second, fallback)
    constexpr uint32_t kKnockoutCells = 12, kKnockoutTable = 80, kKnockoutSwap = 5;
    constexpr uint32_t kCellTeam = 1;                   // s8 team id in a two-byte cell
    constexpr int32_t kKnockoutCellCount = 16, kNotFound = -1;
    // Saved r8..r13 and pr, and 12 bytes of locals: the two byte pairs competition_read_slot_pairs fills are at +8 and +4.
    GuestFrame frame(40);
    constexpr uint32_t kFirstPair = 8, kSecondPair = 4;

    const int16_t mode = load<int16_t>(load<uint32_t>(context.address + match::controller_fields::kMatchState) + kStateMode);
    if (mode == kSessionMode) {
        const uint32_t record = load<uint32_t>(kSessionRecordPointer);
        const int32_t pairIndex = load<int16_t>(record + kSessionPairIndex);
        const uint32_t pair = record + kSessionPairs + 2 * static_cast<uint32_t>(pairIndex);
        copy_player_bytes(context, kSessionRecordPointer, kSessionSwap, kSessionTable, load<int8_t>(pair),
                          load<int8_t>(pair + 1));
    } else if (mode == kGroupMode) {
        const uint32_t record = load<uint32_t>(kGroupRecordPointer);
        const int32_t matchday = load<int8_t>(record + kMatchday);
        const int32_t groupBase = kTeamsPerGroup * load<int8_t>(record + kGroup);
        const int32_t entry = 2 * matchday + load<int8_t>(record + kMatch);
        const uint32_t pairing = kGroupPairings + 2 * static_cast<uint32_t>(entry);
        copy_player_bytes(context, kGroupRecordPointer, kGroupSwap, kGroupTable, load<int8_t>(pairing) + groupBase,
                          load<int8_t>(pairing + 1) + groupBase);
    } else if (mode == kKnockoutMode || mode == kKnockoutMode12) {
        // competition_read_slot_pairs reads its fourth argument only for a round byte outside 0..4; the original passes on the r7
        // it was entered with.
        call_game(kRoundTeams, load<uint32_t>(kKnockoutRecordPointer), frame[kFirstPair], frame[kSecondPair],
                  roundFallback);
        const uint32_t cells = load<uint32_t>(kKnockoutRecordPointer) + kKnockoutCells;
        int32_t firstTeam = kNotFound, secondTeam = kNotFound;
        for (int32_t cell = 0; cell < kKnockoutCellCount; ++cell) {
            // The original addresses the cell as 4 * (cell / 2) + 2 * (cell % 2), which is 2 * cell here.
            const uint32_t team = cells + 2 * static_cast<uint32_t>(cell) + kCellTeam;
            if (load<int8_t>(team) == load<int8_t>(frame[kFirstPair] + kCellTeam)) firstTeam = cell;
            if (load<int8_t>(team) == load<int8_t>(frame[kSecondPair] + kCellTeam)) secondTeam = cell;
        }
        if (firstTeam == kNotFound || secondTeam == kNotFound) return;
        copy_player_bytes(context, kKnockoutRecordPointer, kKnockoutSwap, kKnockoutTable, firstTeam, secondTeam);
    }
}

// competition_start_match and its identical twin competition_start_match_b: prepare the next match of a competition:
// re-initialise both sides' slot records, clear byte +11 of the match record and the players' listed flags, then
// continue in sub_0c0855fa (a tail jump) with the addresses `record` + 6064, + 6066 and + 12 and the match record's
// current slot (s8 +10, read before the re-initialisation).
void start_competition_match(uint32_t record, ContextPointer context) {
    constexpr uint32_t kInitSlotRecord = 0x0C0ABC3A;       // match_init_slot_record(side)
    constexpr uint32_t kClearListedFlags = 0x0C085A70;     // player_clear_listed_flags()
    constexpr uint32_t kContinue = 0x0C0855FA;             // match_set_up_sides(a, b, cells, slot)
    constexpr uint32_t kRecordCurrentSlot = 0x0A;          // match record: s8
    constexpr uint32_t kRecordByte11 = 0x0B;               // match record: u8
    constexpr uint32_t kFirstWord = 6064, kSecondWord = 6066, kCells = 12;
    int32_t slot;
    {
        GuestFrame frame(16);    // saved pr and 12 bytes of locals
        slot = load<int8_t>(load<uint32_t>(context.address + match::controller_fields::kMatchRecord) + kRecordCurrentSlot);
        call_game(kInitSlotRecord, 0u);
        call_game(kInitSlotRecord, 1u);
        store<uint8_t>(load<uint32_t>(context.address + match::controller_fields::kMatchRecord) + kRecordByte11, 0);
        call_game(kClearListedFlags);
    }
    tail_call_game(kContinue, record + kFirstWord, record + kSecondWord, record + kCells, slot);
}

// competition_store_bracket_entry: enters a result into the bracket of `record`: the low byte of its word +4 goes to
// entry (word +0) of the row of the current round (the match record's byte +11): 8 entries at +198 for round 0, then 4
// at +206, 2 at +210 and 1 at +212. Later rounds store nothing.
void store_bracket_entry(uint32_t record, ContextPointer context) {
    constexpr uint32_t kRecordRound = 11;               // match record: u8
    constexpr uint32_t kRoundRows[] = {198, 206, 210, 212};
    constexpr uint32_t kRoundCount = 4;
    constexpr uint32_t kEntry = 0, kValue = 4;
    const uint32_t round = load<uint8_t>(load<uint32_t>(context.address + match::controller_fields::kMatchRecord) +
                                         kRecordRound);
    if (round >= kRoundCount) return;
    const uint32_t entry = record + kRoundRows[round] + load<uint32_t>(record + kEntry);
    store<uint8_t>(entry, static_cast<uint8_t>(load<uint32_t>(record + kValue)));
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C0845BC, match_enter_phase_27_if_mode, game::competition::enter_phase_27_if_mode)
VS2_GAME_FUNCTION(0x0C0845E0, match_release_assets, game::competition::release_match_assets)
VS2_GAME_FUNCTION(0x0C084602, competition_store_player_bytes, game::competition::store_competition_player_bytes)
VS2_GAME_FUNCTION(0x0C084A00, competition_start_match, game::competition::start_competition_match)
VS2_GAME_FUNCTION(0x0C084A3C, competition_start_match_b, game::competition::start_competition_match)
VS2_GAME_FUNCTION(0x0C1096D0, competition_store_bracket_entry, game::competition::store_bracket_entry)