// The score screen of the memory card LCD after a goal (stage 2 of the banner text animation): for each of the two
// sides an icon and its score, drawn into the 48 x 32 text buffer at 0C35D8B4 with text_put_string_block. The side
// that scored (0C35DEBC) gets large digits (bitmap 1536, 9 x 16 cells) and a blinking bar beside them drawn with
// cell_grid_apply_block_mode; the other side small digits (bitmap 1728, 8 x 11 cells). A fixed piece of bitmap 1728
// is drawn last.
//
// Glyph sheets are 5 cells wide: digit d sits at column d % 5, row d / 5.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kPutBlock = 0x0C10CA8C;   // text_put_string_block(bitmap, screen, left, top; right, bottom,
                                             // screenX, screenY, litOnly on the stack)
constexpr uint32_t kCellGrid = 0x0C10C932;   // cell_grid_apply_block_mode(grid, left, top, right; bottom, mode)

constexpr uint32_t kTextBuffer = 0x0C35D8B4;
constexpr uint32_t kScoringSide = 0x0C35DEBC;  // s8
constexpr uint32_t kAlternateIcon = 0x0C2855CC;  // word: non-zero selects icon 39 instead of 38

// Context: word +12 points to the score record: byte +35 a side index, two 36-byte side entries from +36.
constexpr uint32_t kCtxScoreRecord = 12;
constexpr uint32_t kRecordMarkedSide = 35;     // u8: this side shows icon 38/39
constexpr uint32_t kSideEntries = 36, kSideEntryBytes = 36;
constexpr uint32_t kEntryIcon = 8;             // s8
constexpr uint32_t kEntryScore = 14;           // u8, shown up to 99
constexpr uint32_t kMaxScore = 99;

constexpr int32_t kSides = 2;

// Icons: bitmap 192 * (icon / 12 + 10); icons 37..39 have their own rectangles, the others are 16 x 8 cells of a
// 3-wide sheet (icon % 12).
constexpr uint32_t kIconBitmapStride = 192, kIconBitmapBase = 10;
constexpr uint32_t kIconsPerBitmap = 12, kIconSheetWidth = 3;
constexpr int32_t kIconWidth = 16, kIconHeight = 8;

struct SpecialIcon {
    int32_t screenStep;          // screen x = step * side
    int32_t top, right, bottom;  // left is 0
};
constexpr SpecialIcon kIcon37{29, 8, 19, 16};
constexpr SpecialIcon kIcon38{31, 16, 16, 24};
constexpr SpecialIcon kIcon39{26, 24, 22, 32};

// Digit sheets.
struct DigitSheet {
    uint32_t bitmap;
    int32_t width, height, screenY;
};
constexpr DigitSheet kLargeDigits{1536, 9, 16, 14};
constexpr DigitSheet kSmallDigits{1728, 8, 11, 19};
constexpr int32_t kDigitColumns = 5;

// The blinking bar beside the large digits: rows 14..30, its mode from the frame's low two bits; on for 12 of 20
// frames beside two digits, 8 of 16 beside one.
constexpr int32_t kBarTop = 14, kBarBottom = 30;

// The original passes some coordinates through stack bytes, so they arrive sign-extended from their low byte.
int32_t through_byte(uint32_t value) { return static_cast<int8_t>(value); }

void put_block(uint32_t bitmap, int32_t left, int32_t top, int32_t right, int32_t bottom, int32_t screenX,
               int32_t screenY) {
    constexpr uint32_t kLitOnly = 1;
    const PushedWords stack{kLitOnly, static_cast<uint32_t>(screenY), static_cast<uint32_t>(screenX),
                            static_cast<uint32_t>(bottom), static_cast<uint32_t>(right)};
    call_game(kPutBlock, bitmap, kTextBuffer, left, top);
}

// The cell of digit `digit` (its sheet position computed with the game's unsigned division helpers, quotient
// first), drawn at screenX. `then` runs with the block's stack words still pushed, as the original draws a second
// digit above the first one's words.
template <typename Then>
void put_digit(const DigitSheet& sheet, uint32_t digit, int32_t screenX, Then then) {
    const uint32_t row = game_udiv(digit, kDigitColumns);
    const uint32_t column = game_umod(digit, kDigitColumns);
    const int32_t top = static_cast<int32_t>(row) * sheet.height;
    const int32_t left = static_cast<int32_t>(column) * sheet.width;
    constexpr uint32_t kLitOnly = 1;
    const PushedWords stack{kLitOnly, static_cast<uint32_t>(sheet.screenY), static_cast<uint32_t>(screenX),
                            static_cast<uint32_t>(top + sheet.height), static_cast<uint32_t>(left + sheet.width)};
    call_game(kPutBlock, sheet.bitmap, kTextBuffer, through_byte(left), through_byte(top));
    then();
}

void put_icon(int32_t icon, uint32_t side) {
    const int32_t sideX = static_cast<int32_t>(side);
    const uint32_t bitmap =
        kIconBitmapStride * (game_udiv(static_cast<uint32_t>(icon), kIconsPerBitmap) + kIconBitmapBase);
    const auto put_special = [&](const SpecialIcon& special) {
        put_block(bitmap, 0, special.top, special.right, special.bottom, special.screenStep * sideX, 0);
    };
    switch (icon) {
    case 37: put_special(kIcon37); return;
    case 38: put_special(kIcon38); return;
    case 39: put_special(kIcon39); return;
    default: break;
    }
    const uint32_t cell = game_umod(static_cast<uint32_t>(icon), kIconsPerBitmap);
    const int32_t left = static_cast<int32_t>(game_umod(cell, kIconSheetWidth)) * kIconWidth;
    const int32_t top = static_cast<int32_t>(game_udiv(cell, kIconSheetWidth)) * kIconHeight;
    put_block(bitmap, left, top, left + kIconWidth, top + kIconHeight, 32 * sideX, 0);
}

void put_bar(uint32_t mode, int32_t left, int32_t right) {
    const PushedWords stack{mode, static_cast<uint32_t>(kBarBottom)};
    call_game(kCellGrid, kTextBuffer, left, kBarTop, right);
}

}  // namespace

// match_vmu_banner_digits @0C10AC64: `frame` is the banner animation's frame counter; the original keeps it in its
// frame and replaces it by frame % 20 or frame & 15 when the scoring side's bar is tested, so the second side's test
// sees the reduced value.
void match_vmu_banner_digits(uint32_t frame, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 104;   // r8..r13, pr, MACL and 72 bytes of locals
    const SavedMacl savedMacl;
    const GuestFrame guestFrame(kFrameBytes);
    const auto noop = [] {};

    for (uint32_t side = 0; side < kSides; ++side) {
        const int32_t sideX = static_cast<int32_t>(side);
        const uint32_t record = load<uint32_t>(context.address + kCtxScoreRecord);
        const uint32_t entry = record + kSideEntries + kSideEntryBytes * side;
        int32_t icon = load<int8_t>(entry + kEntryIcon);
        const uint32_t score = load<uint8_t>(entry + kEntryScore) > kMaxScore ? kMaxScore
                                                                               : load<uint8_t>(entry + kEntryScore);
        if (load<uint8_t>(load<uint32_t>(context.address + kCtxScoreRecord) + kRecordMarkedSide) == side) {
            icon = load<uint32_t>(kAlternateIcon) != 0 ? 39 : 38;
        }
        put_icon(icon, side);

        const uint32_t tens = game_udiv(score, 10);
        const uint32_t units = game_umod(score, 10);
        const bool twoDigits = score >= 10;
        if (load<int8_t>(kScoringSide) != sideX) {
            if (twoDigits) {
                put_digit(kSmallDigits, tens, 28 * sideX + 2, [&] {
                    put_digit(kSmallDigits, units, 28 * sideX + 10, noop);
                });
            } else {
                put_digit(kSmallDigits, units, 26 * sideX + 7, noop);
            }
            continue;
        }

        if (twoDigits) {
            put_digit(kLargeDigits, tens, 30 * sideX, [&] {
                put_digit(kLargeDigits, units, 30 * sideX + 9, noop);
            });
            frame = game_umod(frame, 20);
            if (frame >= 12) continue;
            const uint32_t mode = frame & 3;
            const PushedWords firstBar{mode, static_cast<uint32_t>(kBarBottom)};
            call_game(kCellGrid, kTextBuffer, 30 * sideX, kBarTop, 30 * sideX + 9);
            put_bar(static_cast<uint32_t>(through_byte(mode)), through_byte(30 * side + 9), 30 * sideX + 18);
        } else {
            put_digit(kLargeDigits, units, 28 * sideX + 5, noop);
            frame &= 0xF;
            if (frame >= 8) continue;
            put_bar(frame & 3, 28 * sideX + 5, 28 * sideX + 14);
        }
    }

    // The fixed block of the small-digit sheet: (40, 0) to (48, 11) at screen (20, 19).
    put_block(kSmallDigits.bitmap, 40, 0, 48, 11, 20, 19);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C10AC64, match_vmu_banner_digits, game::match::match_vmu_banner_digits)
