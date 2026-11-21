// Set-up of a team's formation tables: the per-team byte and word tables copied from the formation-indexed tables in
// the game data, the slot assignments made through player_lookup_anim_frame, and the kit colour selection.
//
// The record is a team record (its words at +0x04 are player numbers, its s8 at +0x11C selects the formation).
// Most destination fields have no established meaning; they are named by offset.
#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTeamFormation = 0x11C;  // s8: index into the formation tables below
constexpr uint32_t kTeamPlayers = 0x04;     // words: player numbers, indexed by the slot lookup's result

constexpr uint32_t kLookupSlot = 0x0C0FE720;  // player_lookup_anim_frame(team, slot) -> s8 index into kTeamPlayers

constexpr uint8_t kNone = 0xFE;     // -2 as a byte: an empty entry
constexpr uint32_t kNoneWord = 0xFFFFFFFE;
constexpr int32_t kSlotCount = 11;  // the slots of a team
constexpr int32_t kSlotCodeBase = 47;  // slot codes in the tables are slot + 47

// The address stored in the formation-indexed table `table` for the team's formation (re-read for every use, as the
// game does).
uint32_t formation_entry(uint32_t team, uint32_t table) {
    return load<uint32_t>(table + 4 * static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(team + kTeamFormation))));
}

// Copies `count` bytes from the formation entry of `table` to the team at `offset`.
void copy_formation_bytes(uint32_t team, uint32_t table, uint32_t offset, uint32_t count) {
    uint32_t source = formation_entry(team, table);
    for (uint32_t destination = team + offset; destination < team + offset + count; ++destination) {
        store<uint8_t>(destination, load<uint8_t>(source++));
    }
}

// The slot lookup for `slot`: the (sign-extended) index it returns and the player number stored at that index.
struct SlotPlayer {
    int32_t index;   // index into the team's player numbers
    uint32_t number; // the player number found there
};

SlotPlayer lookup_slot_player(uint32_t team, int32_t slot) {
    const int32_t index = static_cast<int8_t>(call_game<int32_t>(kLookupSlot, team, slot));
    return {index, load<uint32_t>(team + kTeamPlayers + 4 * static_cast<uint32_t>(index))};
}

}  // namespace

// Chooses the five kit colour bytes +0x7D..+0x81. With no kit selected (+0x7C zero) they are copied from
// +0x14B, +0x14C, +0x14E, +0x14F and +0x14D. Otherwise four come from the kit table of the team's +0x11C entry
// (0C17AD04): the 8-byte row of kit +0x7C - 1, its second half when +0xB4 is clear; and +0x81 is 10 - kit - +0x80 -
// +0x7D.
void team_apply_kit_colors(uint32_t team) {
    constexpr uint32_t kKit = 0x7C;            // s8, 0 = none
    constexpr uint32_t kColours = 0x7D;        // five bytes
    constexpr uint32_t kAlternate = 0xB4;      // s8, zero selects the row's second half
    constexpr uint32_t kKitTables = 0x0C17AD04;
    constexpr uint32_t kRowSize = 8, kHalfSize = 4;
    constexpr int32_t kColourSum = 10;
    if (load<int8_t>(team + kKit) == 0) {
        store<uint8_t>(team + kColours + 0, load<uint8_t>(team + 0x14B));
        store<uint8_t>(team + kColours + 1, load<uint8_t>(team + 0x14C));
        store<uint8_t>(team + kColours + 2, load<uint8_t>(team + 0x14E));
        store<uint8_t>(team + kColours + 3, load<uint8_t>(team + 0x14F));
        store<uint8_t>(team + kColours + 4, load<uint8_t>(team + 0x14D));
        return;
    }
    const uint32_t kitTable = formation_entry(team, kKitTables);
    const int32_t alternate = load<int8_t>(team + kAlternate);
    const int32_t kit = load<int8_t>(team + kKit);
    const uint32_t row = kitTable + kRowSize * static_cast<uint32_t>(kit - 1) + (alternate == 0 ? kHalfSize : 0);
    for (uint32_t i = 0; i < 4; ++i) store<uint8_t>(team + kColours + i, load<uint8_t>(row + i));
    const int32_t last = kColourSum - kit - load<int8_t>(team + kColours + 3) - load<int8_t>(team + kColours + 0);
    store<uint8_t>(team + kColours + 4, static_cast<uint8_t>(last));
}

// For each of the 11 slots, records the player index the slot lookup gives (+0x183 + slot) and stores the slot code
// (slot + 47) in that player's AI record (+0x14).
void team_assign_slot_codes(uint32_t team, ContextPointer context) {
    constexpr uint32_t kSlotIndices = 0x183;  // bytes, one per slot
    constexpr uint32_t kAiSlotCode = 0x14;
    constexpr uint32_t kFrameBytes = 16;      // r11-r13 and pr
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    for (int32_t slot = 0; slot < kSlotCount; ++slot) {
        const SlotPlayer found = lookup_slot_player(team, slot);
        store<uint8_t>(team + kSlotIndices + static_cast<uint32_t>(slot), static_cast<uint8_t>(found.number));
        const uint32_t ai = load<uint32_t>(ctx.player(static_cast<int32_t>(found.number)) + Player::kTeamPointer);
        store<uint8_t>(ai + kAiSlotCode, static_cast<uint8_t>(slot + kSlotCodeBase));
    }
}

// Clears the 24 position bytes (+0x15B) and then, for each of the 11 slots, finds the first position whose code in
// the formation's position table (0C13B1E0) is the slot's code: it stores the position in the slot's byte (+0x150 +
// slot), the player index of the slot lookup in the position's byte (+0x15B + position) and the position in the
// player's AI record (+0x10, +0x11). The search has no bound: the table is expected to hold every slot code.
void team_assign_positions(uint32_t team, ContextPointer context) {
    constexpr uint32_t kPositionPlayers = 0x15B;  // 24 bytes, one per position
    constexpr uint32_t kPositionCount = 24;
    constexpr uint32_t kSlotPositions = 0x150;    // bytes, one per slot
    constexpr uint32_t kAiPosition = 0x10, kAiPositionCopy = 0x11;
    constexpr uint32_t kPositionTables = 0x0C13B1E0;
    constexpr uint32_t kFrameBytes = 24;          // r9-r13 and pr
    const MatchContext ctx(context);
    for (uint32_t entry = team + kPositionPlayers; entry < team + kPositionPlayers + kPositionCount; ++entry) {
        store<uint8_t>(entry, kNone);
    }
    const uint32_t codes = formation_entry(team, kPositionTables);
    const GuestFrame frame(kFrameBytes);
    for (int32_t slot = 0; slot < kSlotCount; ++slot) {
        const SlotPlayer found = lookup_slot_player(team, slot);
        const uint32_t ai = load<uint32_t>(ctx.player(static_cast<int32_t>(found.number)) + Player::kTeamPointer);
        for (uint32_t position = 0;; ++position) {
            if (load<int8_t>(codes + position) == static_cast<int8_t>(kNone)) continue;
            if (load<int8_t>(codes + position) - kSlotCodeBase != slot) continue;
            store<uint8_t>(team + kSlotPositions + static_cast<uint32_t>(slot), static_cast<uint8_t>(position));
            store<uint8_t>(team + kPositionPlayers + position, static_cast<uint8_t>(found.index));
            store<uint8_t>(ai + kAiPosition, static_cast<uint8_t>(position));
            store<uint8_t>(ai + kAiPositionCopy, static_cast<uint8_t>(position));
            break;
        }
    }
}

// Copies the formation's 2x2 byte block (0C13B040) to +0x1BC and fills the 11 words at +0x190 with the addresses of
// consecutive 3-byte rows of the formation's table at 0C13B074.
void team_fill_formation_cells(uint32_t team) {
    constexpr uint32_t kBlock = 0x1BC, kBlockSize = 4;
    constexpr uint32_t kRows = 0x190, kRowCount = 11, kRowStride = 3;
    constexpr uint32_t kBlockTables = 0x0C13B040, kRowTables = 0x0C13B074;
    for (uint32_t i = 0; i < kBlockSize; ++i) {
        store<uint8_t>(team + kBlock + i, load<uint8_t>(formation_entry(team, kBlockTables) + i));
    }
    for (uint32_t row = 0; row < kRowCount; ++row) {
        store<uint32_t>(team + kRows + 4 * row, formation_entry(team, kRowTables) + kRowStride * row);
    }
}

// Fills the formation's row tables: six word pointers at +0x1C4 (4-byte rows of 0C13B0A8's entry) and seven at +0x1DC
// (7-byte rows of 0C13B0DC's entry). Then, for codes 1..10, notes where in rows 1..5, columns 1..5 of the second
// table the code (stored as code + 47, values from 58 up ignored) appears: the column in +0x1F8 + code and the row in
// +0x203 + code (the last match wins). Finally the 32 bytes at +0x20E are emptied (-2).
void team_set_formation_rows(uint32_t team) {
    constexpr uint32_t kRowsA = 0x1C4, kRowsACount = 6, kRowsAStride = 4;
    constexpr uint32_t kRowsB = 0x1DC, kRowsBCount = 7, kRowsBStride = 7;
    constexpr uint32_t kTablesA = 0x0C13B0A8, kTablesB = 0x0C13B0DC;
    constexpr uint32_t kCodeColumns = 0x1F8, kCodeRows = 0x203;
    constexpr int32_t kFirst = 1, kGridEnd = 6, kCodeEnd = 11;
    constexpr int32_t kCodeLimit = 58;  // stored codes from here on are not codes
    constexpr uint32_t kCleared = 0x20E, kClearedSize = 32;

    uint32_t row = formation_entry(team, kTablesA);
    for (uint32_t i = 0; i < kRowsACount; ++i, row += kRowsAStride) store<uint32_t>(team + kRowsA + 4 * i, row);
    row = formation_entry(team, kTablesB);
    for (uint32_t i = 0; i < kRowsBCount; ++i, row += kRowsBStride) store<uint32_t>(team + kRowsB + 4 * i, row);

    for (int32_t code = kFirst; code < kCodeEnd; ++code) {
        for (int32_t gridRow = kFirst; gridRow < kGridEnd; ++gridRow) {
            const uint32_t cells = load<uint32_t>(team + kRowsB + 4 * static_cast<uint32_t>(gridRow));
            for (int32_t column = kFirst; column < kGridEnd; ++column) {
                const int32_t stored = load<int8_t>(cells + static_cast<uint32_t>(column));
                if (stored >= kCodeLimit || stored - kSlotCodeBase != code) continue;
                store<uint8_t>(team + kCodeColumns + static_cast<uint32_t>(code), static_cast<uint8_t>(column));
                store<uint8_t>(team + kCodeRows + static_cast<uint32_t>(code), static_cast<uint8_t>(gridRow));
            }
        }
    }
    for (uint32_t i = 0; i < kClearedSize; ++i) store<uint8_t>(team + kCleared + i, kNone);
}

// Copies the formation's four small byte tables: 3 bytes to +0x173 (0C13B110), 5 to +0x176 (0C13B144), 3 to +0x17B
// (0C13B178) and 5 to +0x17E (0C13B1AC).
void team_copy_formation_bytes(uint32_t team) {
    copy_formation_bytes(team, 0x0C13B110, 0x173, 3);
    copy_formation_bytes(team, 0x0C13B144, 0x176, 5);
    copy_formation_bytes(team, 0x0C13B178, 0x17B, 3);
    copy_formation_bytes(team, 0x0C13B1AC, 0x17E, 5);
}

// Resets the team's slot fields: +0x294 to 0, the words +0x1C0, +0x230..+0x23B, +0x23C..+0x247, +0x248..+0x25B,
// +0x25C..+0x26F, +0x270, +0x27C and +0x278 and the byte +0x22E to -2, and the bytes +0x275/+0x274 to 4.
void team_reset_slot_fields(uint32_t team) {
    constexpr uint32_t kCounter = 0x294;
    constexpr uint8_t kFour = 4;
    store<uint32_t>(team + kCounter, 0);
    store<uint32_t>(team + 0x1C0, kNoneWord);
    store<uint8_t>(team + 0x22E, kNone);
    for (uint32_t offset = 0; offset < 12; offset += 4) {
        store<uint32_t>(team + 0x23C + offset, kNoneWord);
        store<uint32_t>(team + 0x230 + offset, kNoneWord);
    }
    for (uint32_t offset = 0; offset < 20; offset += 4) {
        store<uint32_t>(team + 0x25C + offset, kNoneWord);
        store<uint32_t>(team + 0x248 + offset, kNoneWord);
    }
    store<uint8_t>(team + 0x275, kFour);
    store<uint8_t>(team + 0x274, kFour);
    store<uint32_t>(team + 0x270, kNoneWord);
    store<uint32_t>(team + 0x27C, kNoneWord);
    store<uint32_t>(team + 0x278, kNoneWord);
}

// Sets the team up for its formation (+0x11C): the default bytes team_apply_kit_colors falls back on - +0x14B, +0x14C,
// +0x14E and +0x14F from the formation's 4-byte entry of 0C17AB98, and +0x14D as 10 minus +0x14F and +0x14B - then
// runs the formation set-up steps in order (slot fields, slot codes, positions, byte tables, cells, rows, the zones
// around the player its word +0x308 names, kit colours, role tables) and ends in 0C0FEA78 (team, 2).
void team_setup_formation(uint32_t team, ContextPointer context) {
    constexpr uint32_t kDefaultsTable = 0x0C17AB98;  // 4 bytes per formation
    constexpr uint32_t kDefaultA = 0x14B, kDefaultB = 0x14C, kDefaultC = 0x14E, kDefaultD = 0x14F;
    constexpr uint32_t kDefaultRest = 0x14D;         // 10 - kDefaultD - kDefaultA
    constexpr int32_t kOutfieldCount = 10;
    constexpr uint32_t kTeamNamedPlayer = 0x308;     // word: a player number
    constexpr uint32_t kContextPlayers = 196;
    constexpr uint32_t kResetSlotFields = 0x0C0FF05C, kAssignSlotCodes = 0x0C0FE61E, kAssignPositions = 0x0C0FE676;
    constexpr uint32_t kCopyFormationBytes = 0x0C0FEF1A, kFillFormationCells = 0x0C0FEBB6;
    constexpr uint32_t kSetFormationRows = 0x0C0FEC3C, kCollectNeighbourZones = 0x0C0FED10;
    constexpr uint32_t kApplyKitColors = 0x0C0FDE2A, kBuildRoleTables = 0x0C0FDEB8;
    constexpr uint32_t kFinish = 0x0C0FEA78;          // (team, flags)
    constexpr uint32_t kFinishFlags = 2;
    auto defaults_entry = [&] {
        return kDefaultsTable + 4 * static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(team + kTeamFormation)));
    };
    {
        const GuestFrame frame(8);  // a saved register and the return address
        store<uint8_t>(team + kDefaultA, load<uint8_t>(defaults_entry()));
        store<uint8_t>(team + kDefaultB, load<uint8_t>(defaults_entry() + 1));
        store<uint8_t>(team + kDefaultC, load<uint8_t>(defaults_entry() + 2));
        store<uint8_t>(team + kDefaultD, load<uint8_t>(defaults_entry() + 3));
        const int32_t rest =
            kOutfieldCount - load<int8_t>(team + kDefaultD) - load<int8_t>(team + kDefaultA);
        store<uint8_t>(team + kDefaultRest, static_cast<uint8_t>(rest));
        call_game<void>(kResetSlotFields, team);
        call_game<void>(kAssignSlotCodes, team);
        call_game<void>(kAssignPositions, team);
        call_game<void>(kCopyFormationBytes, team);
        call_game<void>(kFillFormationCells, team);
        call_game<void>(kSetFormationRows, team);
        const uint32_t named = load<uint32_t>(context.address + kContextPlayers +
                                              4 * load<uint32_t>(team + kTeamNamedPlayer));
        call_game<void>(kCollectNeighbourZones, team, named);
        call_game<void>(kApplyKitColors, team);
        call_game<void>(kBuildRoleTables, team);
    }
    tail_call_game<void>(kFinish, team, kFinishFlags);
}

// Picks the team's formation (+0x11C) from its formation choice (+0x11D) and sets the team up for it - unless the
// team's word +0x124 is 1, which leaves everything as it is. The team's option entry (by the team index, byte +0)
// first gives the team its kind byte (+2). Kind 37, or an entry whose word +20 is 1, takes the formation from the
// team's own choice table (+0x148 + choice); any other kind from the 3-byte row of the kind in 0C17ADBE. The choice
// is also copied to +0x11E..+0x120 before team_setup_formation runs.
void team_choose_formation(uint32_t team, ContextPointer context) {
    constexpr uint32_t kTeamLocked = 0x124;         // word: 1 keeps the current set-up
    constexpr uint32_t kTeamIndex = 0;              // s8
    constexpr uint32_t kTeamKind = 2;               // s8: copied from the option entry
    constexpr uint32_t kTeamChoice = 0x11D;         // s8
    constexpr uint32_t kTeamChoiceCopies = 0x11E;   // three bytes
    constexpr uint32_t kTeamChoiceTable = 0x148;    // s8 per choice: a formation
    constexpr uint32_t kCtxOptions = 12, kOptionsTeams = 36, kTeamEntrySize = 36;
    constexpr uint32_t kEntryKind = 8, kEntryOwnTable = 20;
    constexpr int8_t kKindOwnTable = 37;
    constexpr uint32_t kKindFormations = 0x0C17ADBE;  // 3 bytes per kind, indexed by the choice
    constexpr uint32_t kSetupFormation = 0x0C0FDD30;  // team_setup_formation(team)
    if (load<uint32_t>(team + kTeamLocked) == 1) return;
    auto entry = [&] {
        const int32_t index = load<int8_t>(team + kTeamIndex);
        return load<uint32_t>(context.address + kCtxOptions) + kOptionsTeams +
               static_cast<uint32_t>(index * static_cast<int32_t>(kTeamEntrySize));
    };
    auto choice = [&] { return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(team + kTeamChoice))); };
    store<uint8_t>(team + kTeamKind, load<uint8_t>(entry() + kEntryKind));
    if (load<int8_t>(team + kTeamKind) == kKindOwnTable || load<uint32_t>(entry() + kEntryOwnTable) == 1) {
        store<uint8_t>(team + kTeamFormation, load<uint8_t>(team + kTeamChoiceTable + choice()));
    } else {
        const int32_t kind = load<int8_t>(entry() + kEntryKind);
        const uint32_t row = kKindFormations + static_cast<uint32_t>(kind * 3);
        store<uint8_t>(team + kTeamFormation, load<uint8_t>(row + choice()));
    }
    store<uint8_t>(team + kTeamChoiceCopies + 2, load<uint8_t>(team + kTeamChoice));
    store<uint8_t>(team + kTeamChoiceCopies + 1, load<uint8_t>(team + kTeamChoice));
    store<uint8_t>(team + kTeamChoiceCopies, load<uint8_t>(team + kTeamChoice));
    tail_call_game<void>(kSetupFormation, team);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0FDE2A, team_apply_kit_colors, game::player::team_apply_kit_colors)
VS2_GAME_FUNCTION(0x0C0FE61E, team_assign_slot_codes, game::player::team_assign_slot_codes)
VS2_GAME_FUNCTION(0x0C0FE676, team_assign_positions, game::player::team_assign_positions)
VS2_GAME_FUNCTION(0x0C0FEBB6, team_fill_formation_cells, game::player::team_fill_formation_cells)
VS2_GAME_FUNCTION(0x0C0FEC3C, team_set_formation_rows, game::player::team_set_formation_rows)
VS2_GAME_FUNCTION(0x0C0FEF1A, team_copy_formation_bytes, game::player::team_copy_formation_bytes)
VS2_GAME_FUNCTION(0x0C0FF05C, team_reset_slot_fields, game::player::team_reset_slot_fields)
VS2_GAME_FUNCTION(0x0C0FDD30, team_setup_formation, game::player::team_setup_formation)
VS2_GAME_FUNCTION(0x0C0FDC98, team_choose_formation, game::player::team_choose_formation)
