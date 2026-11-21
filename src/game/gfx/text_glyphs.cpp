// Character lookups for the bitmap font: the font sheet is a grid of 8 glyphs per row.
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {

// Finds the font cell of character `character`: '%' and '&' are the special cells (row 1 / row 0, column -1);
// any other character is looked up in the 38-entry character table at 0C17AEF0 (cell 0 when absent) and its index
// split into row (index / 8) and column (index % 8). Both are written as bytes.
void text_char_grid_cell(uint32_t character, uint32_t rowOut, uint32_t columnOut) {
    constexpr int32_t kPercent = '%', kAmpersand = '&';
    constexpr uint32_t kCharacterTable = 0x0C17AEF0;   // one 32-bit character code per cell
    constexpr int32_t kTableCells = 38, kCellsPerRow = 8;
    constexpr int8_t kSpecialColumn = -1;
    const int32_t code = static_cast<int8_t>(character);
    if (code == kPercent || code == kAmpersand) {
        store<uint8_t>(rowOut, code == kPercent ? 1 : 0);
        store<int8_t>(columnOut, kSpecialColumn);
        return;
    }
    int32_t cell = 0;
    for (int32_t i = 0; i < kTableCells; ++i) {
        if (static_cast<uint32_t>(code) == load<uint32_t>(kCharacterTable + 4 * i)) {
            cell = i;
            break;
        }
    }
    const int32_t index = static_cast<int8_t>(cell);
    store<uint8_t>(rowOut, static_cast<uint8_t>(index / kCellsPerRow));
    store<uint8_t>(columnOut, static_cast<uint8_t>(index % kCellsPerRow));
}

// Advances the match of a string against the font-bank token tables: bank `bank` (8-byte entries at 0C19A2D4: a
// "uses cursor" word and the string) is compared at the byte cursor with token `token`'s character (tables at
// 0C140B14, indexed by the cursor when the bank uses it, else by 0). A match moves the cursor on and returns 2 when
// the string ends there, else 1; a mismatch (or a token number of 38 and above) resets the cursor and returns 0.
int32_t text_match_token(uint32_t bank, uint32_t cursor, uint32_t token) {
    constexpr uint32_t kBanks = 0x0C19A2D4;
    constexpr uint32_t kTokenTables = 0x0C140B14;
    constexpr int32_t kTokenCount = 38;
    constexpr int32_t kNoMatch = 0, kMatched = 1, kMatchedAtEnd = 2;
    const FontBank entry(kBanks + bank * FontBank::kBytes);
    const uint32_t tokenIndex = entry.uses_cursor() == 0 ? 0u : load<uint8_t>(cursor);
    const int32_t tokenNumber = static_cast<int8_t>(token);
    if (tokenNumber < kTokenCount) {
        const int8_t expected = load<int8_t>(entry.string() + load<uint8_t>(cursor));
        const uint32_t tokenTable = load<uint32_t>(kTokenTables + 4 * static_cast<uint32_t>(tokenNumber));
        if (expected == load<int8_t>(tokenIndex + tokenTable)) {
            store<int8_t>(cursor, static_cast<int8_t>(load<int8_t>(cursor) + 1));
            const int8_t next = load<int8_t>(entry.string() + load<uint8_t>(cursor));
            return next == 0 ? kMatchedAtEnd : kMatched;
        }
    }
    store<uint8_t>(cursor, 0);
    return kNoMatch;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C108566, text_char_grid_cell, game::gfx::text_char_grid_cell)
VS2_GAME_FUNCTION(0x0C108134, text_match_token, game::gfx::text_match_token)
