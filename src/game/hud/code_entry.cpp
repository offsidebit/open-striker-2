// Button-sequence entry on the pre-match screens: each side's confirm presses
// are fed to text_match_token, which advances a per-side cursor through one
// of the game's token sequences and returns 2 when a sequence is complete.
//
// The entry record (the first argument) holds, per side s, cursors at
// +0x14+s, +0x16+s and +0x1C+s for three sequences and the side's current
// input at +0x1E+s; words +0x00, +0x04 and +0x10 are set when the matching
// sequence completes. What the sequences unlock is not established.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "hud/records.h"
#include "match/match_record.h"
#include "libc/runtime.h"
#include "match/pad.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kMatchToken = 0x0C108134;          // text_match_token(sequence, cursor, input)
constexpr uint32_t kEntryLocked = 0x0C1082DC;  // hud_entry_needs_display(entry, side): nonzero skips sequence 3
constexpr uint32_t kPlaySoundEffect = 0x0C11603E;  // snd_play_se_command_2(effect)
constexpr uint32_t kPlaySoundEffectB = 0x0C116052;  // snd_play_se_command_3(effect)
constexpr uint32_t kSpriteLayerAlloc = 0x0C122798;  // sprite_layer_alloc(layer, x, y, frame)
constexpr int32_t kSequenceComplete = 2;

constexpr uint32_t kInput = 0x1E;  // s8 per side
constexpr uint32_t kSideSlotActive = 0x18;  // byte of the side's slot record: 1 while entering

// Whether `side` is entering and pressed confirm this frame.
bool side_entering(ContextPointer context, uint32_t side) {
    const uint32_t slot = load<uint32_t>(context.address + 0x0C) + 0x24 + 0x24 * side;
    if (load<uint8_t>(slot + kSideSlotActive) != 1) return false;
    return match::side_pressed_confirm(context, side);
}

int32_t feed_token(uint32_t sequence, uint32_t cursor, uint32_t entry, uint32_t side) {
    return call_game<int32_t>(kMatchToken, sequence, cursor, static_cast<int32_t>(load<int8_t>(entry + kInput + side)));
}

}  // namespace

// hud_code_entry_sequence0: sequence 0 (cursor +0x14). On completion: with the counter
// at 0C2DBD98 nonzero the side's slot word +0x14 is set; the 152 sound plays
// (and the cursor is reset) the first time, later only while that counter
// is nonzero; word +0x00 is set.
void code_entry_sequence0(ContextPointer context, uint32_t entry, uint32_t side) {
    constexpr uint32_t kUnlockCounter = 0x0C2DB4B4 + 2276;
    constexpr uint32_t kCursor = 0x14, kSlotUnlocked = 0x14;
    constexpr uint32_t kSound = 152;
    const SavedMacl savedMacl;
    // Saved r10..r13, pr, MACL and a local.
    GuestFrame frame(28);
    if (!side_entering(context, side)) return;
    store<int8_t>(frame[0], load<int8_t>(entry + kInput + side));
    if (feed_token(0, entry + kCursor + side, entry, side) != kSequenceComplete) return;
    if (load<uint32_t>(kUnlockCounter) >= 1) {
        store<uint32_t>(load<uint32_t>(context.address + 0x0C) + 0x24 + 0x24 * side + kSlotUnlocked, 1);
    }
    if (load<uint32_t>(entry) == 0) {
        store<uint8_t>(entry + kCursor + side, 0);
        call_game(kPlaySoundEffectB, kSound);
    } else if (load<uint32_t>(kUnlockCounter) >= 1) {
        call_game(kPlaySoundEffectB, kSound);
    }
    store<uint32_t>(entry, 1);
}

// hud_code_entry_sequence1: sequence 1 (cursor +0x16); completion sets word +0x04.
void code_entry_sequence1(ContextPointer context, uint32_t entry, uint32_t side) {
    constexpr uint32_t kCursor = 0x16, kDone = 0x04;
    const SavedMacl savedMacl;
    // Saved r13, pr, MACL and a local.
    GuestFrame frame(16);
    if (!side_entering(context, side)) return;
    store<int8_t>(frame[0], load<int8_t>(entry + kInput + side));
    if (feed_token(1, entry + kCursor + side, entry, side) == kSequenceComplete) store<uint32_t>(entry + kDone, 1);
}

// hud_code_entry_sequence3: sequence 3 (cursor +0x1C), unless hud_entry_needs_display refuses;
// completion plays sound 273 and sets word +0x10.
void code_entry_sequence3(ContextPointer context, uint32_t entry, uint32_t side) {
    constexpr uint32_t kCursor = 0x1C, kDone = 0x10;
    constexpr uint32_t kSound = 273;
    const SavedMacl savedMacl;
    // Saved r12, r13, pr and MACL.
    GuestFrame frame(16);
    if (call_game<int32_t>(kEntryLocked, entry, side) != 0) return;
    if (!side_entering(context, side)) return;
    if (feed_token(3, entry + kCursor + side, entry, side) != kSequenceComplete) return;
    call_game(kPlaySoundEffect, kSound);
    store<uint32_t>(entry + kDone, 1);
}

// hud_place_entry_label: places the label sprites of entry `index` (6-byte records
// at 0C17B1FA: frame, x, y) on layer 0 - the label, then sprite 21199 just
// right of it (by the label's layout width). Returns the second sprite.
uint32_t place_entry_label(uint32_t indexArgument) {
    constexpr uint32_t kLabels = 0x0C17B1FA, kLabelSize = 6;
    constexpr uint32_t kLayoutWidths = 0x0C1A2A9C;  // layout table +4: width - 1, 6 bytes per frame
    constexpr uint32_t kFrameIndexMask = 0xBFFF;
    constexpr int32_t kMarkerFrame = 21199;
    const uint32_t label = kLabels + kLabelSize * (indexArgument & 0xFF);
    {
        // Saved r13, pr and two locals.
        GuestFrame frame(16);
        const uint32_t x = load<uint16_t>(label + 2), y = load<uint16_t>(label + 4);
        call_game<uint32_t>(kSpriteLayerAlloc, 0u, x, y, static_cast<int32_t>(load<int16_t>(label)));
    }
    const uint32_t frameIndex = load<uint16_t>(label) & kFrameIndexMask;
    const uint32_t x = load<uint16_t>(label + 2) + load<uint8_t>(kLayoutWidths + kLabelSize * frameIndex);
    return tail_call_game<uint32_t>(kSpriteLayerAlloc, 0u, x, static_cast<uint32_t>(load<uint16_t>(label + 4)),
                                    kMarkerFrame);
}

// hud_draw_entry_character: draws character `character` of the entry grid with its
// cursor frame (21195, or 21196 when `selected`): the cell's position comes
// from text_char_grid_cell (18 units per column from x = 4, one more from
// the third column; 3 per row from y = 12); character 38 shows as 39 once
// word +0x08 is set. In `mode` 1 the sprites are placed on layer 0 - while
// both sides' inputs match, only in the first (unselected) or second
// (selected) half of a 32-frame blink - otherwise they go through
// sprite_layer_free_at_position.
void draw_entry_character(ContextPointer context, uint32_t entry, uint32_t mode, uint32_t character,
                          uint32_t selected) {
    constexpr uint32_t kGridCell = 0x0C108566;  // text_char_grid_cell(character, &column, &row)
    constexpr uint32_t kFreeSpritesAt = 0x0C12287C;  // sprite_layer_free_at_position(layer, x, y, frame)
    constexpr uint32_t kGlyphFrames = 0x0C17AFD8;  // s16 sprite frame per character
    constexpr uint32_t kCursorFrame = 21195, kSelectedCursorFrame = 21196;
    constexpr uint32_t kShiftedCharacter = 38;
    constexpr uint32_t kBlinkMask = 0x1F;
    constexpr int32_t kBlinkHalf = 16;
    // Saved r9..r13, pr and 16 bytes of locals (the cell, the arguments).
    GuestFrame frame(40);
    store<uint32_t>(frame[8], entry);
    store<uint32_t>(frame[12], mode);
    call_game(kGridCell, character, frame[0], frame[4]);
    const int32_t column = load<int8_t>(frame[0]);
    const int32_t row = load<int8_t>(frame[4]);
    uint32_t x = static_cast<uint32_t>(column) * 18 + 4;
    const uint32_t y = static_cast<uint32_t>(row) * 3 + 12;
    if (load<int8_t>(frame[0]) > 1) x += 1;
    const bool isSelected = (selected & 0xFF) != 0;
    const uint32_t cursor = isSelected ? kSelectedCursorFrame : kCursorFrame;
    if (character == kShiftedCharacter && load<uint32_t>(entry + 0x08) != 0) character += 1;
    const uint32_t glyphX = x & 0xFF, glyphY = y & 0xFF;
    const auto glyph = [&] { return static_cast<int32_t>(load<int16_t>(kGlyphFrames + 2 * character)); };

    if (mode == 1) {
        const uint32_t timer = HudMatchState(match::MatchContext(context).match_state()).frames();
        // The timer modulo 32, with the sign of the timer (as C's %).
        const int32_t blink = static_cast<int32_t>(static_cast<int32_t>(timer) >= 0 ? (timer & kBlinkMask)
                                                                                    : 0u - ((0u - timer) & kBlinkMask));
        if (load<int8_t>(entry + kInput) == load<int8_t>(entry + kInput + 1)) {
            if (!isSelected && !(blink < kBlinkHalf)) return;
            if (isSelected && blink < kBlinkHalf) return;
        }
        call_game<uint32_t>(kSpriteLayerAlloc, 0u, glyphX - 1, glyphY - 1, cursor);
        call_game<uint32_t>(kSpriteLayerAlloc, 0u, glyphX, glyphY, glyph());
    } else {
        call_game(kFreeSpritesAt, 0u, glyphX - 1, glyphY - 1, cursor);
        call_game(kFreeSpritesAt, 0u, glyphX, glyphY, glyph());
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C1081B4, hud_code_entry_sequence0, game::hud::code_entry_sequence0)
VS2_GAME_FUNCTION(0x0C10825E, hud_code_entry_sequence1, game::hud::code_entry_sequence1)
VS2_GAME_FUNCTION(0x0C108330, hud_code_entry_sequence3, game::hud::code_entry_sequence3)
VS2_GAME_FUNCTION(0x0C10802C, hud_draw_entry_character, game::hud::draw_entry_character)
VS2_GAME_FUNCTION(0x0C1073C8, hud_place_entry_label, game::hud::place_entry_label)
