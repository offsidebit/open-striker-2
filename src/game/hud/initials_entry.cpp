// The initials entry of the line-up's ranking table (the scene's row at 0C2E4B78): the table of ten 12-byte ranks
// (+0..+119, a copy of the saved table at 0C2DBD1C), the three entered characters at +120, the cursor column (+124,
// 0..9) and row (+128, 0..2) over the 10 x 3 grid of characters, the count of entered characters (+132) and the rank
// the new entry took (+133). Grid cell column + 10 * row gives the character: 'A'..'Z' for 0..25, then '.' (46),
// '!' (33), back (60) and end (38) (hud_slot_sprite_index_set).
//
// The sprite layouts are the 6-byte records from 0C1A2A9C (width and height in bytes +4 and +5 of a record at
// 0C1A2A98 + offset).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kLayouts = 0x0C1A2A98;
constexpr uint32_t kRanks = 0, kRankSize = 12, kRankCount = 10;
constexpr uint32_t kEntered = 120;   // three character bytes
constexpr uint32_t kColumn = 124, kRow = 128;   // s32
constexpr uint32_t kEnteredCount = 132, kNewRank = 133;   // u8
constexpr uint32_t kSavedRanks = 0x0C2DBD1C;
constexpr uint32_t kCharacterCells = 0x0C192EC8;   // 44-byte records, input masks at +8..+40

constexpr uint32_t kSpriteLayerAlloc = 0x0C122798, kSpriteLayerFreeInRect = 0x0C122D4E;
constexpr uint32_t kCopyWordsThenLowBytes = 0x0C10CDD0, kDrawNumberRow = 0x0C0E8BF2;
constexpr uint32_t kPlaySoundEffect = 0x0C11603E;   // snd_play_se_command_2(effect)
constexpr uint32_t kRebuild = 0x0C0AB696, kIndexHelper = 0x0C0AB866, kIndexSet = 0x0C0AB87C;
constexpr uint32_t kDrawByFlags = 0x0C0AB8C2, kAllocFromTable = 0x0C0AB96A;
constexpr uint32_t kCharacterBack = 60, kCharacterEnd = 38;

uint32_t layout_byte(uint32_t offset) { return load<uint8_t>(kLayouts + offset); }

uint32_t sign_extended(uint8_t value) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(value))); }

// The 44-byte character cell record the side of `slot` is on: its input word (controller + 92 + 4 * slot) points at
// the cell index.
uint32_t character_cell(ContextPointer context, uint8_t slot) {
    const uint32_t input = load<uint32_t>(context.address + 92 + 4 * static_cast<uint32_t>(slot));
    return multiply_32(load<uint32_t>(input), 44) + kCharacterCells;
}

uint32_t input_mask(ContextPointer context) { return load<uint32_t>(context.address + 68); }

// Fills a rank of the table with the new entry: score, score minus penalty, team, the slot's +8 byte and the flags.
void write_rank(uint32_t rank, uint32_t score, uint32_t net, uint8_t team, uint8_t code, uint8_t flags) {
    store<uint8_t>(rank + 4, static_cast<uint8_t>(score));
    store<uint8_t>(rank + 5, static_cast<uint8_t>(net));
    store<uint8_t>(rank + 6, team);
    store<uint8_t>(rank + 7, code);
    store<uint8_t>(rank + 8, flags);
}

}  // namespace

// match_slot_table_fill @0C0AB0B0: clears the entry state of `table`, copies the saved ranks into it and inserts the
// new entry of `slot` (its slot record's +16 score and +17 penalty, the match record's team byte +11): from rank 8
// up, ranks the timing check does not keep are moved one down; the first one kept gets the entry after it, and
// rank 0 gets it when none was. The flags are 0C2E6750's +8 byte, with 240 added when both its words are 0.
void slot_table_fill(uint32_t table, uint8_t slot, ContextPointer context) {
    constexpr uint32_t kSlotTimingCheck = 0x0C0AB4B4, kNewFlags = 0x0C2E6750;
    GuestFrame frame(40);   // saved r8..r13 and pr, 12 bytes of locals
    for (uint32_t at = table + kEntered;;) {
        store<uint8_t>(at, 0);
        if (++at > table + 123) break;
        loop_back_edge(0x0C0AB0CC);
    }
    store<uint32_t>(table + kColumn, 0);
    store<uint32_t>(table + kRow, 0);
    store<uint8_t>(table + kEnteredCount, 0);
    store<uint8_t>(table + kNewRank, 0);
    call_game(kCopyWordsThenLowBytes, table, kSavedRanks, kRankCount * kRankSize);

    const uint32_t slotOffset = 36 * static_cast<uint32_t>(slot);
    const uint32_t record = load<uint32_t>(context.address + 12);
    const uint32_t score = load<uint8_t>(record + 36 + slotOffset + 16);
    const uint32_t net = score - load<uint8_t>(record + 36 + slotOffset + 17);
    const uint8_t team = load<uint8_t>(record + 11);
    const uint32_t lowFlags = load<uint8_t>(kNewFlags + 8);
    const uint32_t flags =
        load<uint32_t>(kNewFlags) == 0 && load<uint32_t>(kNewFlags + 4) == 0 ? 240 | lowFlags : lowFlags;
    const auto slot_code = [&] {
        return load<uint8_t>(load<uint32_t>(context.address + 12) + 36 + slotOffset + 8);
    };

    for (int32_t rank = 8;;) {
        const uint32_t below = table + kRankSize * static_cast<uint32_t>(rank + 1);
        if (call_game<uint32_t>(kSlotTimingCheck, sign_extended(slot), static_cast<uint32_t>(rank)) != 0) {
            write_rank(below, score, net, team, slot_code(), static_cast<uint8_t>(flags));
            store<uint8_t>(table + kNewRank, static_cast<uint8_t>(rank + 1));
            break;
        }
        copy_bytes(below, table + kRankSize * static_cast<uint32_t>(rank), kRankSize);
        if (--rank < 0) break;
        loop_back_edge(0x0C0AB13E);
    }
    if (load<int8_t>(table + kNewRank) == 0)
        write_rank(table + kRanks, score, net, team, slot_code(), static_cast<uint8_t>(flags));
}

// hud_draw_slot_counter_rows @0C0AB200: the ranking's sprites and numbers: the frame sprite, the grid, the entry's
// rank (+133 + 1), score, net score and its tens marker, penalty and team marker.
void draw_slot_counter_rows(uint32_t table) {
    constexpr uint32_t kTeamLayouts = 0x0C13533C;
    constexpr uint32_t kNumberStyle = 19928;
    GuestFrame frame(32);   // saved r8..r13 and pr, 4 bytes of locals
    const uint32_t rank = table + kRankSize * load<uint8_t>(table + kNewRank);
    {
        int32_t x = 80 - static_cast<int32_t>(layout_byte(20548));
        x = (x + (0 > x ? 1 : 0)) >> 1;
        call_game(kSpriteLayerAlloc, 3u, static_cast<uint32_t>(x), 0u, 19808u);
    }
    call_game(kRebuild, table, 1u);
    call_game(kAllocFromTable, 66u - sign_extended(static_cast<uint8_t>(layout_byte(21112))), 12u,
              sign_extended(load<uint8_t>(rank + 7)));
    uint32_t tens;
    {
        PushedWords first{kNumberStyle, 17, 38};
        call_game(kDrawNumberRow, 0u, static_cast<uint32_t>(load<uint8_t>(table + kNewRank)) + 1, 2u, 0u);
        PushedWords second{kNumberStyle, 17, 60};
        call_game(kDrawNumberRow, 0u, static_cast<uint32_t>(load<uint8_t>(rank + 4)), 2u, 0u);
        const uint32_t net = load<uint8_t>(rank + 5);
        tens = static_cast<uint32_t>(game_div(static_cast<int32_t>(net), 10));
        PushedWords third{kNumberStyle, 22, 38};
        call_game(kDrawNumberRow, 0u, net, 2u, 0u);
    }
    const uint32_t markerWidth = layout_byte(21264 + 4);
    const uint32_t markerX = tens != 0 ? 38 - markerWidth - markerWidth : 38 - markerWidth;
    call_game(kSpriteLayerAlloc, 0u, markerX, 22u, 19880u);
    PushedWords fourth{kNumberStyle, 22, 60};
    call_game(kDrawNumberRow, 0u, static_cast<uint32_t>(load<uint8_t>(rank + 4)) - load<uint8_t>(rank + 5), 2u, 0u);
    const uint32_t teamSprite =
        static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(kTeamLayouts + 2 * load<uint8_t>(rank + 6))));
    const uint32_t teamLayout = (teamSprite & 0xFFFF & 0xFFFFBFFF) * 6;
    int32_t width = static_cast<int32_t>(layout_byte(teamLayout + 4));
    width = (width + (0 > width ? 1 : 0)) >> 1;
    call_game(kSpriteLayerAlloc, 0u, static_cast<uint32_t>(48 - width), 27u, teamSprite);
}

// match_slot_draw_step @0C0AB364: one frame of the entry: moves the cursor (match_slot_marker_draw); when a
// character is taken (hud_slot_sprite_update), redraws the entered characters, plays effect 284 and redraws the
// cursor. Returns whether the entry is complete (+132 >= 4).
uint32_t slot_draw_step(uint32_t table, uint8_t slot) {
    constexpr uint32_t kMarkerDraw = 0x0C0AB548, kSpriteUpdate = 0x0C0AB798;
    GuestFrame frame(12);   // saved r13 and pr, 4 bytes of locals
    call_game(kMarkerDraw, table, sign_extended(slot));
    if (call_game<uint32_t>(kSpriteUpdate, table, sign_extended(slot)) != 0) {
        call_game(kDrawByFlags, table);
        call_game(kPlaySoundEffect, 284u);
        call_game(kRebuild, table, 1u);
    }
    return static_cast<int32_t>(load<uint8_t>(table + kEnteredCount)) >= 4 ? 1 : 0;
}

// hud_draw_time_counter @0C0AB3A4: clears the counter's area and, when `time` is not negative, draws time / 60
// modulo 60 with two digits.
void draw_time_counter(int32_t time) {
    constexpr uint32_t kCounterLayout = 0x0C1A7B92;
    GuestFrame frame(8);   // saved pr, 4 bytes of locals
    {
        const uint32_t width = load<uint8_t>(kCounterLayout + 4);
        PushedWords bottom{static_cast<uint32_t>(load<uint8_t>(kCounterLayout + 5)) + 3};
        call_game(kSpriteLayerFreeInRect, 0u, 65 - width, 3u, width + 65);
    }
    if (time < 0) return;
    const int32_t minutes = game_div(time, 60);
    PushedWords pushed{19839, 3, 65};
    call_game(kDrawNumberRow, 1u, static_cast<uint32_t>(game_mod(minutes, 60)), 2u, 0u);
}

// match_slot_copy_dispatch @0C0AB404: completes the entry: an empty entry (+120 = 0) takes the slot's default
// initials (match_slot_copy_by_index on the slot record's +8 byte); otherwise the record fill decides whether the
// default initials are copied. Then redraws the characters, copies them into the new rank, copies the table back to
// the saved ranks and goes on with save_copy_block_crc_tail (a tail jump).
void slot_copy_dispatch(uint32_t table, uint8_t slot, ContextPointer context) {
    constexpr uint32_t kCopyByIndex = 0x0C0AB94C, kRecordFill = 0x0C0AB8F2, kCopyDefaultThunk = 0x0C0AB93E;
    constexpr uint32_t kSaveCrcTail = 0x0C076B0C;
    {
        GuestFrame frame(12);   // saved r13 and pr, 4 bytes of locals
        if (load<int8_t>(table + kEntered) == 0) {
            const uint32_t record = load<uint32_t>(context.address + 12);
            const int8_t code = load<int8_t>(record + 36 + 36 * static_cast<uint32_t>(slot) + 8);
            call_game(kCopyByIndex, table, static_cast<uint32_t>(static_cast<int32_t>(code)));
        } else if (call_game<uint32_t>(kRecordFill, table) != 0) {
            call_game(kCopyDefaultThunk, table);
        }
        call_game(kDrawByFlags, table);
        call_game(kCopyWordsThenLowBytes, table + kRankSize * load<uint8_t>(table + kNewRank), table + kEntered, 4u);
        call_game(kCopyWordsThenLowBytes, kSavedRanks, table, kRankCount * kRankSize);
    }
    tail_call_game(kSaveCrcTail);
}

// match_slot_marker_draw @0C0AB548: moves the grid cursor by the side's input (the character cell's masks at +28/+32
// for the row and +36/+40 for the column, against the controller's +68). With three characters entered only the
// columns of back (8) and end (9) can be reached from each other. A move hides the cursor, wraps the column and row,
// takes back the last character when the new cell is neither back nor end, shows the cursor and plays effect 287 (a
// tail jump).
void slot_marker_draw(uint32_t table, uint8_t slot, ContextPointer context) {
    constexpr uint32_t kMoveEffect = 287;
    {
        GuestFrame frame(24);   // saved r10..r13, pr and macl
        SavedMacl macl;
        const uint32_t cell = character_cell(context, slot);
        int32_t rowStep = 0, columnStep = 0;
        if ((input_mask(context) & load<uint32_t>(cell + 32)) != 0) rowStep -= 1;
        if ((input_mask(context) & load<uint32_t>(cell + 28)) != 0) rowStep += 1;
        if ((input_mask(context) & load<uint32_t>(cell + 40)) != 0) columnStep -= 1;
        if ((input_mask(context) & load<uint32_t>(cell + 36)) != 0) columnStep += 1;
        if (static_cast<int32_t>(load<uint8_t>(table + kEnteredCount)) >= 3) {
            rowStep = 0;
            if (load<uint32_t>(table + kColumn) == 9 && columnStep > 0) columnStep = 0;
            if (load<uint32_t>(table + kColumn) == 8 && columnStep < 0) columnStep = 0;
        }
        if (columnStep == 0 && rowStep == 0) return;
        call_game(kRebuild, table, 0u);
        const uint32_t column = load<uint32_t>(table + kColumn) + static_cast<uint32_t>(columnStep);
        store<uint32_t>(table + kColumn, column);
        if (static_cast<int32_t>(column) >= 10) store<uint32_t>(table + kColumn, 0);
        if (static_cast<int32_t>(load<uint32_t>(table + kColumn)) < 0) store<uint32_t>(table + kColumn, 9);
        store<uint32_t>(table + kRow, load<uint32_t>(table + kRow) + static_cast<uint32_t>(rowStep));
        if (static_cast<int32_t>(load<uint32_t>(table + kRow)) >= 3) store<uint32_t>(table + kRow, 0);
        if (static_cast<int32_t>(load<uint32_t>(table + kRow)) < 0) store<uint32_t>(table + kRow, 2);
        if (static_cast<int32_t>(load<uint8_t>(table + kEnteredCount)) > 2) {
            const int32_t character = static_cast<int8_t>(call_game<uint32_t>(kIndexSet, table));
            if (character != static_cast<int32_t>(kCharacterEnd) && character != static_cast<int32_t>(kCharacterBack)) {
                store<uint8_t>(table + kEnteredCount, static_cast<uint8_t>(load<int8_t>(table + kEnteredCount) - 1));
                store<uint8_t>(table + kEntered + load<uint8_t>(table + kEnteredCount), 0);
                call_game(kRebuild, table, 0u);
            }
        }
        call_game(kRebuild, table, 1u);
    }
    tail_call_game(kPlaySoundEffect, kMoveEffect);
}

// hud_slot_sprite_rebuild @0C0AB696: the grid cursor at the current column and row: shown (`visible`) as the cell's
// highlight sprite and, while fewer than four characters are entered, the marker of the next character; hidden by
// freeing both areas.
void slot_sprite_rebuild(uint32_t table, uint8_t visible) {
    constexpr uint32_t kCursorLayout = 20550, kMarkerLayout = 20790, kMarkerStep = 20794;
    uint32_t markerX, markerIndex;
    {
        GuestFrame frame(28);   // saved r10..r13, pr and macl, 4 bytes of locals
        SavedMacl macl;
        const uint32_t width = layout_byte(kCursorLayout + 4), height = layout_byte(kCursorLayout + 5);
        const uint32_t x = multiply_32(load<uint32_t>(table + kColumn), width - 1) + 14;
        const uint32_t y = multiply_32(load<uint32_t>(table + kRow), height + 1) + 39;
        if (visible == 0) {
            PushedWords cursorBottom{height + y};
            call_game(kSpriteLayerFreeInRect, 0u, x, y, width + x);
            const uint32_t markerWidth = layout_byte(kMarkerLayout + 4);
            const uint32_t left = multiply_32(load<uint8_t>(table + kEnteredCount), markerWidth) + 39;
            PushedWords markerBottom{layout_byte(kMarkerLayout + 5) + 32};
            call_game(kSpriteLayerFreeInRect, 0u, left, 32u, markerWidth + left);
            return;
        }
        call_game(kSpriteLayerAlloc, 0u, x, y, 19809 + call_game<uint32_t>(kIndexHelper, table));
        if (static_cast<int32_t>(load<uint8_t>(table + kEnteredCount)) >= 4) return;
        markerX = multiply_u16(load<uint8_t>(table + kEnteredCount), layout_byte(kMarkerStep)) + 39;
        markerIndex = call_game<uint32_t>(kIndexHelper, table);
    }
    tail_call_game(kSpriteLayerAlloc, 0u, markerX, 32u, 19849 + markerIndex);
}

// hud_slot_sprite_update @0C0AB798: takes the character under the cursor when the side presses a button (the cell's
// masks at +8, +12 and +16): a letter, '.' or '!' is entered (at most three; the third moves the cursor to end),
// back takes the last character away, end marks the entry complete (+132 = 4). Returns whether a button was pressed.
uint32_t slot_sprite_update(uint32_t table, uint8_t slot, ContextPointer context) {
    constexpr int32_t kLetterA = 65, kPeriod = 46, kExclamation = 33;
    GuestFrame frame(16);   // saved r12, r13, pr and macl
    SavedMacl macl;
    const uint32_t cell = character_cell(context, slot);
    const uint32_t mask = input_mask(context);
    if ((load<uint32_t>(cell + 8) & mask) == 0 && (load<uint32_t>(cell + 12) & mask) == 0 &&
        (load<uint32_t>(cell + 16) & mask) == 0)
        return 0;
    const uint32_t code = call_game<uint32_t>(kIndexSet, table);
    const int32_t character = static_cast<int8_t>(code);
    if (character >= kLetterA || character == kPeriod || character == kExclamation) {
        constexpr uint32_t kLast = 2;
        if (load<uint8_t>(table + kEnteredCount) > kLast) store<uint8_t>(table + kEnteredCount, kLast);
        store<uint8_t>(table + kEntered + load<uint8_t>(table + kEnteredCount), static_cast<uint8_t>(code));
        store<uint8_t>(table + kEnteredCount, static_cast<uint8_t>(load<int8_t>(table + kEnteredCount) + 1));
        if (load<uint8_t>(table + kEnteredCount) > kLast) {
            call_game(kRebuild, table, 0u);
            store<uint32_t>(table + kColumn, 9);
            store<uint32_t>(table + kRow, kLast);
            call_game(kRebuild, table, 1u);
        }
    } else if (character == static_cast<int32_t>(kCharacterBack)) {
        if (load<int8_t>(table + kEnteredCount) != 0)
            store<uint8_t>(table + kEnteredCount, static_cast<uint8_t>(load<int8_t>(table + kEnteredCount) - 1));
        store<uint8_t>(table + kEntered + load<uint8_t>(table + kEnteredCount), 0);
    } else {
        store<uint8_t>(table + kEnteredCount, 4);
    }
    return 1;
}

// hud_slot_sprite_index_helper @0C0AB866: the grid cell under the cursor, column + 10 * row.
uint32_t slot_sprite_index(uint32_t table) {
    return load<uint32_t>(table + kRow) * 10 + load<uint32_t>(table + kColumn);
}

// hud_slot_sprite_alloc_rows @0C0AB9F2: draws up to four entered characters ('A' to 'Z', '.' and '!') on sprite layer
// 0 from (x, y), each as far right of the one before as that glyph is wide; any other character ends the line.
void slot_sprite_alloc_rows(uint32_t x, uint32_t y, uint32_t characters) {
    constexpr uint32_t kGlyphWidths = 0x0C1A2A9C;  // s8 every 6 bytes, by sprite id without bit 14
    constexpr int32_t kLetterSprites = 19784, kDotSprite = 19875, kExclamationSprite = 19876;
    constexpr uint32_t kSpriteBank = 0x4000, kGlyphBytes = 6;
    constexpr uint32_t kMaximumCharacters = 4;
    GuestFrame frame(36);   // saved r8 to r13 and pr, 8 bytes of locals
    for (uint32_t index = 0; index < kMaximumCharacters; ++index) {
        const int32_t character = load<int8_t>(characters + index);
        int32_t sprite;
        if (character >= 'A' && character <= 'Z') {
            sprite = character + kLetterSprites;
        } else if (character == '.') {
            sprite = kDotSprite;
        } else if (character == '!') {
            sprite = kExclamationSprite;
        } else {
            return;   // the end of the line, too
        }
        call_game(kSpriteLayerAlloc, 0u, static_cast<uint32_t>(static_cast<uint8_t>(x)),
                  static_cast<uint32_t>(static_cast<uint8_t>(y)), sprite);
        const uint32_t glyph = static_cast<uint16_t>(sprite) & ~kSpriteBank;
        x += static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(kGlyphWidths + kGlyphBytes * glyph)));
    }
}

// mem_copy_words_then_low_bytes_thunk @0C0AB93E: copies the default characters at 0C13534C into the entered ones (a
// tail jump).
void slot_copy_default(uint32_t table) {
    constexpr uint32_t kDefaultCharacters = 0x0C13534C;
    tail_call_game(kCopyWordsThenLowBytes, table + kEntered, kDefaultCharacters, 4u);
}

// hud_slot_sprite_draw_by_flags @0C0AB8C2: clears the area of the entered characters and draws them again
// (hud_slot_sprite_alloc_rows at (39, 32), a tail jump).
void slot_sprite_draw_by_flags(uint32_t table) {
    constexpr uint32_t kCharactersLayout = 0x0C1A7BCE, kAllocRows = 0x0C0AB9F2;
    {
        GuestFrame frame(12);   // saved pr, 8 bytes of locals
        PushedWords bottom{static_cast<uint32_t>(load<uint8_t>(kCharactersLayout + 5)) + 32};
        call_game(kSpriteLayerFreeInRect, 0u, 39u, 32u,
                  static_cast<uint32_t>(load<uint8_t>(kCharactersLayout + 4)) * 4 + 39);
    }
    tail_call_game(kAllocRows, 39u, 32u, table + kEntered);
}

// match_slot_copy_by_index @0C0AB94C: copies the default initials number `index` (the table at 0C135350) into the
// entered characters (mem_copy_words_then_low_bytes, a tail jump).
void slot_copy_by_index(uint32_t table, uint8_t index) {
    constexpr uint32_t kDefaultInitials = 0x0C135350;
    tail_call_game(kCopyWordsThenLowBytes, table + kEntered, load<uint32_t>(kDefaultInitials + 4 * index), 4u);
}

// hud_sprite_alloc_from_table @0C0AB96A: sprite_layer_alloc(0, x, y) of the team marker `team` (the s16 sprite ids
// at 0C19304C), a tail jump.
void sprite_alloc_from_table(uint8_t x, uint8_t y, uint8_t team) {
    constexpr uint32_t kTeamSprites = 0x0C19304C;
    const int32_t sprite = load<int16_t>(kTeamSprites + 2 * static_cast<uint32_t>(team));
    tail_call_game(kSpriteLayerAlloc, 0u, static_cast<uint32_t>(x), static_cast<uint32_t>(y),
                   static_cast<uint32_t>(sprite));
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0AB0B0, match_slot_table_fill, game::hud::slot_table_fill)
VS2_GAME_FUNCTION(0x0C0AB200, hud_draw_slot_counter_rows, game::hud::draw_slot_counter_rows)
VS2_GAME_FUNCTION(0x0C0AB364, match_slot_draw_step, game::hud::slot_draw_step)
VS2_GAME_FUNCTION(0x0C0AB3A4, hud_draw_time_counter, game::hud::draw_time_counter)
VS2_GAME_FUNCTION(0x0C0AB404, match_slot_copy_dispatch, game::hud::slot_copy_dispatch)
VS2_GAME_FUNCTION(0x0C0AB548, match_slot_marker_draw, game::hud::slot_marker_draw)
VS2_GAME_FUNCTION(0x0C0AB696, hud_slot_sprite_rebuild, game::hud::slot_sprite_rebuild)
VS2_GAME_FUNCTION(0x0C0AB798, hud_slot_sprite_update, game::hud::slot_sprite_update)
VS2_GAME_FUNCTION(0x0C0AB866, hud_slot_sprite_index_helper, game::hud::slot_sprite_index)
VS2_GAME_FUNCTION(0x0C0AB8C2, hud_slot_sprite_draw_by_flags, game::hud::slot_sprite_draw_by_flags)
VS2_GAME_FUNCTION(0x0C0AB94C, match_slot_copy_by_index, game::hud::slot_copy_by_index)
VS2_GAME_FUNCTION(0x0C0AB96A, hud_sprite_alloc_from_table, game::hud::sprite_alloc_from_table)
VS2_GAME_FUNCTION(0x0C0AB9F2, hud_slot_sprite_alloc_rows, game::hud::slot_sprite_alloc_rows)
VS2_GAME_FUNCTION(0x0C0AB93E, mem_copy_words_then_low_bytes_thunk, game::hud::slot_copy_default)
