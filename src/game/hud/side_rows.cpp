// The row a side gets on the HUD's side panel: a strip of frame pieces chosen by the side's slot state, the side's
// marks and a state label, then a status sprite whose style the caller picks. The side named by the match record's
// byte +35 shows one of two fixed frames instead of the strip.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match/match_record.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kSpriteAlloc = 0x0C122798;    // sprite_layer_alloc(layer, x, y, frame): sprite or 0
constexpr uint32_t kWidths = 0x0C1A2A9C;         // layout table +4: u8 width byte, 6 bytes per frame
constexpr uint32_t kFrameIndexMask = 0xBFFF;

// The layout width byte of a frame (its low 16 bits without bit 14).
uint32_t width_of(int32_t frame) {
    return load<uint8_t>(kWidths + 6 * (static_cast<uint32_t>(static_cast<uint16_t>(frame)) & kFrameIndexMask));
}

int32_t frame_at(uint32_t address) { return load<int16_t>(address); }

}  // namespace

// hud_draw_side_row @0C0E9556: the row of `side` at (x, y). When the match record's byte +35 (not 0xFF) names the
// side, layer 5 shows frame 18365 (while the word 0C2855CC is set) or 18390 at (x, y) and the row's state code is
// 39 or 38. Otherwise the code is the side's slot state (+8) and, on layer 5, the strip of the row of four frames
// at 0C19973C picked by match_get_slot_state (8 bytes per value): its first frame, seven times the second, the
// fourth and the third, each right of the last by its layout width. Then, 2 units lower on layer 0: a mark at
// x + 3 from 0C16D518 (the same row index, column 2 for a free side, else the side - swapped while the match
// state's word +84 is 1), for columns 0 and 1 the row's fourth mark right of it, and at x + 9 the state's label
// (word per state code at 0C19963C plus the row's halfword at 0C199784). Last, at x + 41 on layer 0, the status
// sprite of the state code by `style`: 0 from 0C16D478 (2 units lower); 1 from 0C16D4C8 and 2 the same frame
// stepped through three frames by the match state's clock (+44 / 7 % 3), both 1 unit lower and moved 5 units
// down (+8 of the sprite); other styles draw nothing.
void draw_side_row(ContextPointer context, uint32_t x, uint32_t y, uint32_t side, uint32_t style) {
    constexpr uint32_t kGetSlotState = 0x0C0AC750;    // match_get_slot_state(side)
    constexpr uint32_t kRecordSide = 35;              // match record: u8, 0xFF for none
    constexpr uint8_t kNoSide = 0xFF;
    constexpr uint32_t kAlternateWord = 0x0C2855CC;   // u32
    constexpr int32_t kOwnFrame = 18390, kOwnFrameAlternate = 18365;
    constexpr int8_t kOwnCode = 38, kOwnCodeAlternate = 39;
    constexpr uint32_t kSlotState = 0x08, kSlotInPlay = 0x18;
    constexpr uint32_t kStateSwap = 84, kStateClock = 44;
    constexpr int32_t kSwapped = 1;
    constexpr uint8_t kFreeColumn = 2;
    constexpr uint32_t kStripRows = 0x0C19973C, kRowLabelExtra = 0x0C199784, kMarks = 0x0C16D518;
    constexpr uint32_t kLabels = 0x0C19963C;          // u32 per state code
    constexpr uint32_t kStatusPlain = 0x0C16D478, kStatusRaised = 0x0C16D4C8;   // s16 per state code
    constexpr uint32_t kStripLayer = 5, kMarkLayer = 0;
    constexpr int32_t kStripMiddleCount = 7;
    constexpr uint32_t kMarkX = 3, kLabelX = 9, kStatusX = 41, kLowRow = 2, kStatusRow = 1;
    constexpr uint32_t kSpriteY = 8;
    constexpr float kRaise = 5.0f;
    constexpr int32_t kClockStep = 7, kStatusFrames = 3;
    const match::MatchContext controller(context);
    const auto record = [&] { return load<uint32_t>(context.address + 0x0C); };
    const uint32_t lowY = y + kLowRow;
    // Saved r8..r13, pr and 32 bytes of locals.
    GuestFrame frame(60);

    int8_t code;
    const uint8_t recordSide = load<uint8_t>(record() + kRecordSide);
    if (recordSide != kNoSide && recordSide == (side & 0xFF)) {
        const bool alternate = load<uint32_t>(kAlternateWord) != 0;
        call_game(kSpriteAlloc, kStripLayer, x, y, alternate ? kOwnFrameAlternate : kOwnFrame);
        code = alternate ? kOwnCodeAlternate : kOwnCode;
    } else {
        const int32_t slotState = call_game<int32_t>(kGetSlotState, side);
        const uint32_t slot = record() + 0x24 + 0x24 * (side & 0xFF);
        code = load<int8_t>(slot + kSlotState);
        uint8_t column;
        if (load<int8_t>(slot + kSlotInPlay) == 0) {
            column = kFreeColumn;
        } else {
            column = (side & 0xFF) == 0 ? 0 : 1;
            if (load<int32_t>(controller.match_state() + kStateSwap) == kSwapped) column ^= 1;
        }
        const uint32_t rowIndex = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(slotState)));
        const int16_t labelExtra = load<int16_t>(kRowLabelExtra + 2 * rowIndex);
        const uint32_t strip = kStripRows + 8 * rowIndex;

        call_game(kSpriteAlloc, kStripLayer, x, y, frame_at(strip));
        uint32_t pieceX = x + width_of(frame_at(strip));
        for (int32_t piece = kStripMiddleCount; piece != 0; --piece) {
            call_game(kSpriteAlloc, kStripLayer, pieceX, y, frame_at(strip + 2));
            pieceX += width_of(frame_at(strip + 2));
        }
        call_game(kSpriteAlloc, kStripLayer, pieceX, y, frame_at(strip + 6));
        pieceX += width_of(frame_at(strip + 6));
        call_game(kSpriteAlloc, kStripLayer, pieceX, y, frame_at(strip + 4));

        const uint32_t marks = kMarks + 8 * rowIndex;
        call_game(kSpriteAlloc, kMarkLayer, x + kMarkX, lowY, frame_at(marks + 2 * column));
        if (column != kFreeColumn) {
            const uint32_t nextX = width_of(frame_at(marks + 2 * column)) + x + kMarkX;
            call_game(kSpriteAlloc, kMarkLayer, nextX, lowY, frame_at(marks + 6));
        }
        const uint32_t label = load<uint32_t>(kLabels + 4 * static_cast<uint32_t>(static_cast<int32_t>(code)));
        call_game(kSpriteAlloc, kMarkLayer, x + kLabelX, lowY, label + static_cast<uint32_t>(labelExtra));
    }

    const uint32_t codeOffset = 2 * static_cast<uint32_t>(static_cast<int32_t>(code));
    uint32_t sprite;
    switch (style & 0xFF) {
    case 0:
        call_game(kSpriteAlloc, kMarkLayer, x + kStatusX, lowY, frame_at(kStatusPlain + codeOffset));
        return;
    case 1:
        sprite = call_game<uint32_t>(kSpriteAlloc, kMarkLayer, x + kStatusX, y + kStatusRow,
                                     frame_at(kStatusRaised + codeOffset));
        break;
    case 2: {
        const int32_t step = game_mod(game_div(load<int32_t>(controller.match_state() + kStateClock), kClockStep),
                                      kStatusFrames);
        const uint32_t statusFrame = static_cast<uint32_t>(frame_at(kStatusRaised + codeOffset)) +
                                     static_cast<uint32_t>(step) + 1;
        sprite = call_game<uint32_t>(kSpriteAlloc, kMarkLayer, x + kStatusX, y + kStatusRow, statusFrame);
        break;
    }
    default:
        return;
    }
    if (sprite != 0) store<float>(sprite + kSpriteY, load<float>(sprite + kSpriteY) + kRaise);
}

// hud_draw_side_rows @0C0E97CA: the rows of both sides at x in style 0: side 0 at `firstY`, side 1 at the low byte of
// `secondY` (the second as a jump into hud_draw_side_row).
void draw_side_rows(uint32_t x, uint32_t firstY, uint32_t secondY) {
    constexpr uint32_t kDrawSideRow = 0x0C0E9556;     // hud_draw_side_row(x, y, side, style)
    constexpr uint32_t kFirstSide = 0, kSecondSide = 1, kStyle = 0;
    {
        // Saved pr and two locals.
        GuestFrame frame(12);
        call_game(kDrawSideRow, x, firstY, kFirstSide, kStyle);
    }
    tail_call_game(kDrawSideRow, x, secondY & 0xFF, kSecondSide, kStyle);
}

// hud_draw_side_rows_styled: the same with a style: side 0 at `firstY`, side 1 at the low byte of `secondY`, both in
// `style` (as a signed byte).
void draw_side_rows_styled(uint32_t x, uint32_t firstY, uint32_t secondY, uint32_t style) {
    constexpr uint32_t kDrawSideRow = 0x0C0E9556;     // hud_draw_side_row(x, y, side, style)
    constexpr uint32_t kFirstSide = 0, kSecondSide = 1;
    const int32_t rowStyle = static_cast<int8_t>(style);
    {
        // Saved pr and three locals.
        GuestFrame frame(16);
        call_game(kDrawSideRow, x, firstY, kFirstSide, rowStyle);
    }
    tail_call_game(kDrawSideRow, x, secondY & 0xFF, kSecondSide, rowStyle);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0E9556, hud_draw_side_row, game::hud::draw_side_row)
VS2_GAME_FUNCTION(0x0C0E97CA, hud_draw_side_rows, game::hud::draw_side_rows)
VS2_GAME_FUNCTION(0x0C0E97EE, hud_draw_side_rows_styled, game::hud::draw_side_rows_styled)
