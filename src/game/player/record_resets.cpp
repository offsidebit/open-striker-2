// Resets of three per-match records: fixed byte layouts filled with 0 or -2 ("no entry"), in the original's store
// order. What the records hold is not established; fields are named by offset.
#include <cstddef>

#include "abi.h"
#include "competition/records.h"
#include "guest.h"
#include "hud/functions.h"
#include "save/settings_record.h"

namespace vs2::game::player {
namespace {

constexpr int8_t kNoEntry = -2;

void clear_bytes(uint32_t address, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) store<uint8_t>(address + i, 0);
}

// Pairs of "no entry" bytes; the original writes the second byte of each pair first.
void fill_no_entry_pairs_high_first(uint32_t address, uint32_t pairs) {
    for (uint32_t i = 0; i < pairs; ++i) {
        store<int8_t>(address + 2 * i + 1, kNoEntry);
        store<int8_t>(address + 2 * i, kNoEntry);
    }
}

void fill_no_entry_pairs(uint32_t address, uint32_t pairs) {
    for (uint32_t i = 0; i < pairs; ++i) {
        store<int8_t>(address + 2 * i, kNoEntry);
        store<int8_t>(address + 2 * i + 1, kNoEntry);
    }
}

}  // namespace

// ai_reset_mark_record: bytes +0..+7 and halfword +8 cleared, 34 "no entry" pairs from +12, then a 16 x 10 byte grid from
// +80 cleared.
void reset_mark_record(uint32_t record) {
    using competition::Knockout;
    constexpr uint32_t kPairs = offsetof(Knockout, firstRound), kPairCount = 34;  // every round's cells
    constexpr uint32_t kGrid = offsetof(Knockout, playerBytes), kGridSize = 160, kGridRow = 10;
    Knockout& bracket = in_game_memory<Knockout>(record);
    bracket.matchPlayed = 0;
    bracket.matchShown = 0;
    bracket.unknown2 = 0;
    bracket.roundPlayed = 0;
    bracket.roundShown = 0;
    bracket.sidesSwapped = 0;
    bracket.byte6 = 0;
    bracket.screenStep = 0;
    bracket.frame = 0;
    fill_no_entry_pairs_high_first(record + kPairs, kPairCount);
    // The row loop runs while the row start is below the grid's end (unsigned compare).
    for (uint32_t row = record + kGrid; row < record + kGrid + kGridSize; row += kGridRow) clear_bytes(row, kGridRow);
}

// ai_reset_pair_table: a header of cleared bytes, 32 entries pairing a "no entry" pair (from +15) with an 8-byte block (at
// +256) and a 10-byte block (at +512), 16 more "no entry" pairs (+79), 8 rows of 18 cleared bytes (+111), and the
// 40 x 13 byte table at 0C25AC20 cleared.
void reset_pair_table(uint32_t record) {
    using competition::Group;
    constexpr uint32_t kPairs = offsetof(Group, cells), kPairsEnd = offsetof(Group, qualified);
    constexpr uint32_t kBlocks8 = offsetof(Group, standings), kBlocks10 = offsetof(Group, playerBytes);
    constexpr uint32_t kExtraPairs = offsetof(Group, qualified), kExtraPairsEnd = offsetof(Group, results);
    constexpr uint32_t kRows = offsetof(Group, results), kRowCount = 8, kRowSize = 18, kCellSize = 3;
    constexpr uint32_t kTable = 0x0C25AC20, kTableSize = 520, kTableRow = 13;

    Group& stage = in_game_memory<Group>(record);
    stage.group = 0;
    stage.matchday = 0;
    stage.matchCursor = 0;
    stage.groupShown = 0;
    stage.byte8 = 0;
    stage.sidesSwapped = 0;
    stage.byte5 = 0;
    stage.pageSlide = 0;
    stage.panelSlide = 0;
    stage.frame = 0;
    stage.byte12 = 0;
    stage.closeRequest = 0;

    uint32_t block8 = record + kBlocks8;
    uint32_t block10 = record + kBlocks10;
    for (uint32_t pair = record + kPairs; pair < record + kPairsEnd; pair += 2) {
        fill_no_entry_pairs(pair, 1);
        store<uint16_t>(block8 + 6, 0);
        store<uint16_t>(block8 + 4, 0);
        store<uint8_t>(block8 + 2, 0);
        store<uint8_t>(block8 + 1, 0);
        store<uint8_t>(block8 + 0, 0);
        clear_bytes(block10, 10);
        block10 += 10;
        block8 += 8;
    }
    for (uint32_t pair = record + kExtraPairs; pair < record + kExtraPairsEnd; pair += 2) fill_no_entry_pairs(pair, 1);
    for (uint32_t row = 0; row < kRowCount; ++row) {
        for (uint32_t cell = 0; cell < kRowSize; cell += kCellSize) {
            clear_bytes(record + kRows + kRowSize * row + cell, kCellSize);
        }
    }
    for (uint32_t entry = kTable; entry < kTable + kTableSize; entry += kTableRow) clear_bytes(entry, kTableRow);
}

// ai_reset_group_record: resets a record that lists 39 items in six groups. Header bytes (+1 = 3, +2 = 1, +8 = -2, the
// rest 0) and 16 bytes at +6222 are cleared; for each item i: the pair at +6064 + 2i becomes (112, -2), its index
// byte at +6142 + i is i and its flag at +6238 + i is cleared, its 39 three-byte cells at +17 + 117i are cleared
// (the third byte of cell i set to 7) and its 10 bytes at +6278 + 10i cleared. Then the two 40-byte index tables
// (+6142, +6182) are refilled with 0..39, the flags cleared again and +15 set to 6 when the enabled mask at
// 0C2DB4E4 has bit 5 or 6, else 5. Finally each group's item list (count byte, then item bytes, 11 bytes per group at
// 0C25ABDC) is rebuilt from the group tables: an item whose mask word is zero or shares a bit with the enabled mask
// is appended (and counted at +16), any other item gets its flag at +6238 set. The byte at 0C345FA4 is cleared.
void reset_group_record(uint32_t record) {
    constexpr int32_t kItemCount = 39, kIndexCount = 40, kGroupCount = 6;
    constexpr uint32_t kCleared = 6222, kClearedSize = 16;
    constexpr uint32_t kItemPairs = 6064;  // (112, -2) pair per item
    constexpr uint32_t kIndexA = 6142, kIndexB = 6182;
    constexpr uint32_t kItemFlags = 6238;  // byte per item: 1 when the item is not enabled
    constexpr uint32_t kItemCells = 17, kItemCellsStride = 117, kCellSize = 3;
    constexpr uint32_t kItemBytes = 6278, kItemBytesSize = 10;
    constexpr uint32_t kGroupMode = 15, kEnabledCount = 16;
    constexpr uint8_t kPairFirst = 112, kOwnCell = 7;
    constexpr uint32_t kEnabledModeBits = 32, kEnabledModeBitsAlt = 64;
    constexpr uint8_t kModeExtended = 6, kModeNormal = 5;
    constexpr uint32_t kGroupEntries = 0x0C192B48;  // word per group: 8-byte entries {s8 item, ..., word mask at +4}
    constexpr uint32_t kGroupSizes = 0x0C12D774;  // s8 per group: number of entries
    constexpr uint32_t kGroupLists = 0x0C25ABDC, kGroupListSize = 11;
    constexpr uint32_t kEntrySize = 8, kEntryMask = 4;
    constexpr uint32_t kDisplayFlag = 0x0C345FA4;

    store<uint8_t>(record + 0, 0);
    store<uint8_t>(record + 1, 3);
    store<uint8_t>(record + 2, 1);
    for (uint32_t offset = 3; offset < 8; ++offset) store<uint8_t>(record + offset, 0);
    store<uint16_t>(record + 10, 0);
    store<uint8_t>(record + 12, 0);
    store<int8_t>(record + 8, kNoEntry);
    store<uint8_t>(record + 13, 0);
    store<uint8_t>(record + kEnabledCount, 0);
    // A do-while on an unsigned address compare, as in the original.
    uint32_t address = record + kCleared;
    do {
        store<uint8_t>(address, 0);
        ++address;
    } while (address < record + kCleared + kClearedSize);

    for (int32_t item = 0; item < kItemCount; ++item) {
        const uint32_t i = static_cast<uint32_t>(item);
        store<uint8_t>(record + kItemPairs + 2 * i, kPairFirst);
        store<int8_t>(record + kItemPairs + 2 * i + 1, kNoEntry);
        store<uint8_t>(record + kIndexA + i, static_cast<uint8_t>(i));
        store<uint8_t>(record + kItemFlags + i, 0);
        for (int32_t other = 0; other < kItemCount; ++other) {
            const uint32_t cell = record + kItemCells + kItemCellsStride * i + kCellSize * static_cast<uint32_t>(other);
            store<uint8_t>(cell + 2, other == item ? kOwnCell : 0);
            store<uint8_t>(cell, 0);
            store<uint8_t>(cell + 1, 0);
        }
        clear_bytes(record + kItemBytes + kItemBytesSize * i, kItemBytesSize);
    }
    for (int32_t index = 0; index < kIndexCount; ++index) {
        const uint32_t i = static_cast<uint32_t>(index);
        store<uint8_t>(record + kIndexA + i, static_cast<uint8_t>(i));
        store<uint8_t>(record + kIndexB + i, static_cast<uint8_t>(i));
        store<uint8_t>(record + kItemFlags + i, 0);
    }
    const uint32_t enabled = save::settings().unlockFlags;
    const bool extended = (enabled & kEnabledModeBits) != 0 || (enabled & kEnabledModeBitsAlt) != 0;
    store<uint8_t>(record + kGroupMode, extended ? kModeExtended : kModeNormal);

    for (int32_t group = 0; group < kGroupCount; ++group) {
        const uint32_t g = static_cast<uint32_t>(group);
        uint32_t entry = load<uint32_t>(kGroupEntries + 4 * g);
        const int32_t size = load<int8_t>(kGroupSizes + g);
        const uint32_t list = kGroupLists + kGroupListSize * g;
        store<uint8_t>(list, 0);
        for (int32_t k = 0; k < size; ++k, entry += kEntrySize) {
            const uint32_t mask = load<uint32_t>(entry + kEntryMask);
            if ((save::settings().unlockFlags & mask) != 0 || mask == 0) {
                const int32_t listed = load<int8_t>(list);
                store<int8_t>(list + 1 + static_cast<uint32_t>(listed), load<int8_t>(entry));
                store<int8_t>(list, static_cast<int8_t>(load<int8_t>(list) + 1));
                store<int8_t>(record + kEnabledCount, static_cast<int8_t>(load<int8_t>(record + kEnabledCount) + 1));
            } else {
                const int32_t item = load<int8_t>(entry);
                store<uint8_t>(record + kItemFlags + static_cast<uint32_t>(item), 1);
            }
        }
    }
    store<uint8_t>(kDisplayFlag, 0);
}

// ai_reset_option_record: clears the record (+0, +22, +41, ten halfwords from +2, ten bytes from +31, bytes +23..+29, the
// count at +30), lists at +31 the indices of the ten options of the table at 0C12DCA0 whose mask word (+12) is zero
// or shares a bit with the word at 0C2DB4B4 + 48, then runs two display helpers on the context's record at +36 and
// clears the byte at 0C345FA4.
void reset_option_record(uint32_t record, ContextPointer context) {
    constexpr uint32_t kCount = 30;  // signed byte: number of listed options
    constexpr uint32_t kList = 31;  // bytes: listed option indices
    constexpr uint32_t kOptions = 0x0C12DCA0;  // 16-byte option rows
    constexpr uint32_t kOptionStride = 16;
    constexpr uint32_t kOptionMask = 12;  // word of an option row
    constexpr int32_t kOptionCount = 10;
    constexpr uint32_t kContextDisplay = 36;  // in the context: display record
    constexpr uint32_t kDisplayValue = 168;  // word of the display record
    constexpr uint32_t kDisplayFlag = 0x0C345FA4;

    store<uint8_t>(record + 0, 0);
    store<uint8_t>(record + 22, 0);
    store<uint8_t>(record + 41, 0);
    for (uint32_t i = 0; record + 2 + 2 * i < record + 22; ++i) {
        store<uint16_t>(record + 2 + 2 * i, 0);
        store<uint8_t>(record + kList + i, 0);
    }
    for (uint32_t address = record + 23; address < record + 30; ++address) store<uint8_t>(address, 0);
    store<uint8_t>(record + kCount, 0);
    for (int32_t option = 0; option < kOptionCount; ++option) {
        const uint32_t row = kOptions + kOptionStride * option;
        const uint32_t mask = load<uint32_t>(row + kOptionMask);
        if ((mask & save::settings().unlockFlags) != 0 || mask == 0) {
            store<int8_t>(record + kList + load<int8_t>(record + kCount), static_cast<int8_t>(option));
            store<int8_t>(record + kCount, static_cast<int8_t>(load<int8_t>(record + kCount) + 1));
        }
    }
    const uint32_t display = load<uint32_t>(context.address + kContextDisplay);
    call::hud_display_apply_clock(display, load<uint32_t>(display + kDisplayValue));
    call::hud_display_state_step(load<uint32_t>(context.address + kContextDisplay));
    store<uint8_t>(kDisplayFlag, 0);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C084ACC, ai_reset_option_record, game::player::reset_option_record)
VS2_GAME_FUNCTION(0x0C086864, ai_reset_mark_record, game::player::reset_mark_record)
VS2_GAME_FUNCTION(0x0C089428, ai_reset_pair_table, game::player::reset_pair_table)
VS2_GAME_FUNCTION(0x0C07F8EC, ai_reset_group_record, game::player::reset_group_record)
