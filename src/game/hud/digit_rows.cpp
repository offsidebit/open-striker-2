// The HUD's rows of glyph sprites: a row is described by a 16-byte entry of
// the table at 0C17B34C (x, y and two frame style words, +8 and +12) and
// drawn as up to three glyph parts, each a sprite frame from the table at
// 0C17B44C (three s16 frames per glyph code). The record handed to these
// routines (called `owner` here) holds from +168 one glyph code per row and
// from +8 one word per glyph code.
//
// The codes of the current match slot's state are replaced by 38 or 39 (the
// flag word at 0C2855CC picks which) once the match record's byte +0x23 is
// set (not 255).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match/match_record.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kRowEntries = 0x0C17B34C;      // 16 bytes per row
constexpr uint32_t kRowX = 0x00, kRowY = 0x04;
constexpr uint32_t kRowStateStyle = 0x08, kRowOwnerStyle = 0x0C;    // frame styles of the two row drawers
constexpr uint32_t kRowEntryBytes = 16;
constexpr uint32_t kGlyphFrames = 0x0C17B44C;     // s16[3] per glyph code
constexpr uint32_t kGlyphEntryBytes = 6;
constexpr uint32_t kOwnerCodes = 168;             // s8 per row
constexpr uint32_t kOwnerCodeWords = 8;           // word per glyph code

constexpr uint32_t kAltCodeFlag = 0x0C2855CC;     // word: 0 picks code 38, else 39
constexpr int32_t kAltCodeOff = 38, kAltCodeOn = 39;
constexpr uint32_t kMatchAltSlot = 0x23;          // u8 of the match record: 255 when unused
constexpr uint32_t kMatchAltCode = 0x22;          // u8 of the match record
constexpr uint32_t kUnused = 255;

constexpr uint32_t kFreeSpritesAt = 0x0C12287C;   // sprite_layer_free_at_position(layer, x, y, frame)
constexpr uint32_t kPlaceGlyph = 0x0C10976C;          // hud_place_glyph(x, y, code, part)
constexpr uint32_t kPlaceGlyphAlloc = 0x0C109730;     // as sub_0c10976c, through sprite_layer_alloc
constexpr uint32_t kDrawRowFrame = 0x0C1097A8;        // hud_draw_glyph_cluster(x, y, style)
constexpr uint32_t kGlyphLayer = 1;

// x of the frame drawn before a row: two units left of it for style 0 (the
// state row) or 2 (the owner row), three otherwise.
constexpr int32_t kFrameNear = -2, kFrameFar = -3;
// The row frame's y is the row's y plus 255.
constexpr uint32_t kFrameYOffset = 255;

uint32_t alternate_code() { return load<uint32_t>(kAltCodeFlag) == 0 ? kAltCodeOff : kAltCodeOn; }

uint32_t row_entry(int32_t row) { return kRowEntries + static_cast<uint32_t>(row) * kRowEntryBytes; }

}  // namespace

// hud_place_glyph: places part `part` of glyph `code` at (x, y) on layer 1.
void place_glyph(uint32_t x, uint32_t y, uint32_t code, uint32_t part) {
    const uint32_t frame = kGlyphFrames + static_cast<uint32_t>(static_cast<int8_t>(code)) * kGlyphEntryBytes +
                           (part & 0xFF) * 2;
    tail_call_game(kFreeSpritesAt, kGlyphLayer, x & 0xFF, y & 0xFF,
                   static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(frame))));
}

// hud_draw_state_row: draws, every 40 frames of `timer`, the row of the owner's
// code for the current slot's state: the first row (from 0, at most 17)
// whose code is that state. In the first half-period's frame the parts go
// 0, 1, 2; twenty frames later the frame is drawn in style 4 and the parts
// go 2, 1, 0 (the last, through sprite_layer_alloc, as a tail call).
void draw_state_row(ContextPointer context, uint32_t owner, int32_t timer) {
    constexpr int32_t kLastRow = 16, kPeriod = 40, kSecondPhase = 20;
    constexpr uint32_t kSecondStyle = 4;

    const match::MatchRecord record(context);
    const int32_t current = record.current_slot();
    const auto slot_state = [&] { return match::MatchRecord(context).slot(static_cast<uint32_t>(current)).state(); };
    uint32_t code = static_cast<uint32_t>(static_cast<int32_t>(slot_state()));
    int32_t row = 0;
    for (;; ++row) {
        const int8_t rowCode = load<int8_t>(owner + kOwnerCodes + static_cast<uint32_t>(row));
        if (row > kLastRow || rowCode == slot_state()) break;
    }
    if (load<uint8_t>(match::MatchRecord(context).address() + kMatchAltSlot) != kUnused) code = alternate_code();

    const uint32_t entry = row_entry(row);
    const uint32_t style = load<uint32_t>(entry + kRowStateStyle);
    const uint32_t x = load<uint32_t>(entry + kRowX);
    const uint32_t y = load<uint32_t>(entry + kRowY);
    const int32_t phase = game_mod(timer, kPeriod);
    const uint32_t frameX = x + static_cast<uint32_t>(style == 0 ? kFrameNear : kFrameFar);
    if (phase == 0) {
        {
            GuestFrame frame(24);    // five saved registers and pr
            call_game(kDrawRowFrame, frameX, y + kFrameYOffset, style);
            call_game(kPlaceGlyph, x, y, code, 0u);
            call_game(kPlaceGlyph, x, y, code, 1u);
        }
        tail_call_game(kPlaceGlyphAlloc, x, y, code, 2u);
    } else if (phase == kSecondPhase) {
        {
            GuestFrame frame(24);
            call_game(kDrawRowFrame, frameX, y + kFrameYOffset, kSecondStyle);
            call_game(kPlaceGlyph, x, y, code, 2u);
            call_game(kPlaceGlyph, x, y, code, 1u);
        }
        tail_call_game(kPlaceGlyphAlloc, x, y, code, 0u);
    }
}

// hud_draw_owner_row: draws row `row` (an s16) with the owner's code for it (or the
// alternate code, when the match record's +0x22 byte is that code): only
// part 1 when the owner's word for the code is 1, otherwise the row's frame
// and part 0 (a tail call).
void draw_owner_row(ContextPointer context, uint32_t owner, uint32_t rowArgument) {
    constexpr uint32_t kSinglePart = 1;
    constexpr uint32_t kNearStyle = 2;

    const int32_t row = static_cast<int16_t>(rowArgument);
    const auto sign_extended = [](int8_t value) { return static_cast<uint32_t>(static_cast<int32_t>(value)); };
    uint32_t code = sign_extended(load<int8_t>(owner + kOwnerCodes + static_cast<uint32_t>(row)));
    const uint32_t record = match::MatchRecord(context).address();
    if (load<uint8_t>(record + kMatchAltSlot) != kUnused &&
        sign_extended(static_cast<int8_t>(code)) == load<uint8_t>(record + kMatchAltCode)) {
        code = alternate_code();
    }
    const uint32_t entry = row_entry(row);
    const uint32_t codeWord = load<uint32_t>(owner + kOwnerCodeWords + sign_extended(static_cast<int8_t>(code)) * 4);
    const uint32_t x = load<uint32_t>(entry + kRowX);
    const uint32_t y = load<uint32_t>(entry + kRowY);
    const uint32_t style = load<uint32_t>(entry + kRowOwnerStyle);
    if (codeWord == kSinglePart) {
        tail_call_game(kPlaceGlyphAlloc, x, y, code, 1u);
        return;
    }
    {
        GuestFrame frame(20);    // four saved registers and pr
        const uint32_t frameX = x + static_cast<uint32_t>(style == kNearStyle ? kFrameNear : kFrameFar);
        call_game(kDrawRowFrame, frameX, y + kFrameYOffset, style);
    }
    tail_call_game(kPlaceGlyphAlloc, x, y, code, 0u);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C10976C, hud_place_glyph, game::hud::place_glyph)
VS2_GAME_FUNCTION(0x0C10931C, hud_draw_state_row, game::hud::draw_state_row)
VS2_GAME_FUNCTION(0x0C109468, hud_draw_owner_row, game::hud::draw_owner_row)
