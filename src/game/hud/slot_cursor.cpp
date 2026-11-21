// A two-column selection cursor kept in step with a slot (hud_slot_cursor_sync): the cursor record holds its row (+0)
// and column (+4) and, per layout mode, a grid of signed byte values (two per row). The cursor is moved onto the cell
// holding the current side's slot state code, and the value of the cell beside it (the other column) is stored for the
// slot of the opposite side flag through match_set_slot_value.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sh4ctx.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kSetSlotValue = 0x0C0AC1FC;       // match_set_slot_value(slot, value)
constexpr uint32_t kSlotIsHold = 0x0C0AD632;         // match_slot_is_hold(slot)

constexpr uint32_t kCursorRow = 0, kCursorColumn = 4;  // cursor record: s32 each
// The grids of the four layout modes (match record byte +11): base offset in the cursor record and cells scanned.
struct Grid {
    uint32_t base;
    int32_t cells;
};
constexpr Grid kGrids[] = {{168, 0}, {184, 8}, {192, 4}, {196, 2}};

constexpr uint32_t kRecordCurrentSide = 10;          // match record: s8
constexpr uint32_t kRecordLayout = 11;               // match record: u8 layout mode 0..3
constexpr uint32_t kSlotState = 8;                   // slot record: s8 state code

}  // namespace

// hud_slot_cursor_sync @0C108B8C. Mode 0 keeps the cursor where it is; modes 1 and 2 scan their 8 or 4 cells in order
// (the last match wins); mode 3 has a single row whose column is 0 on a match, else 1. Any other mode only runs the
// final hold check, a tail call for the opposite side flag (1 for side 0, else 0).
void slot_cursor_sync(uint32_t cursor, ContextPointer context) {
    const uint32_t record = load<uint32_t>(context.address + 0x0C);
    const int32_t side = load<int8_t>(record + kRecordCurrentSide);
    const uint32_t otherSide = side == 0 ? 1 : 0;
    {
        GuestFrame frame(16);    // three saved registers and pr
        const int8_t state = load<int8_t>(record + 0x24 + 0x24 * static_cast<uint32_t>(side) + kSlotState);
        const uint8_t layout = load<uint8_t>(record + kRecordLayout);
        if (layout <= 3) {
            const uint32_t grid = cursor + kGrids[layout].base;
            if (layout == 3) {
                store<int32_t>(cursor + kCursorRow, 0);
                store<int32_t>(cursor + kCursorColumn, load<int8_t>(grid) == state ? 0 : 1);
            } else {
                for (int32_t cell = 0; cell < kGrids[layout].cells; ++cell) {
                    const int32_t row = cell / 2, column = cell % 2;
                    if (load<int8_t>(grid + static_cast<uint32_t>(2 * row + column)) == state) {
                        store<int32_t>(cursor + kCursorRow, row);
                        store<int32_t>(cursor + kCursorColumn, column);
                    }
                }
            }
            // The value beside the cursor: column 1 when it is on column 0, else column 0.
            const uint32_t cellPair = grid + 2 * load<uint32_t>(cursor + kCursorRow);
            const int32_t value = load<uint32_t>(cursor + kCursorColumn) == 0 ? load<int8_t>(cellPair + 1)
                                                                                : load<int8_t>(cellPair);
            call_game(kSetSlotValue, otherSide, value);
        }
    }
    tail_call_game(kSlotIsHold, otherSide);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C108B8C, hud_slot_cursor_sync, game::hud::slot_cursor_sync)
