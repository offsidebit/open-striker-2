// The goal list of the memory-card goal screen (save_draw_timer_digits, drawn by save_goal_replay_step and
// save_reset_vmu_state): the title and block meter, the cursor moved by the pad (up/down with sound effect 292), the
// scroll arrows that blink while the list is longer than the window, the rows of the goal records 13.. (one per
// row, the cursor's row highlighted), and the button legend.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::save {
namespace {

// Game functions.
constexpr uint32_t kLayerScale = 0x0C122638;        // sprite_layer_get_scale(layer) -> float depth
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(sprite, x, y, sx, sy, z, alpha)
constexpr uint32_t kDrawRow = 0x0C11956A;           // match_draw_bitfield_row(record, row, y, highlight)
constexpr uint32_t kDrawSpriteScaled = 0x0C11A82C;  // match_draw_sprite_scaled(id)
constexpr uint32_t kDrawBlockMeter = 0x0C11AB6C;    // vmu_draw_block_meter(free, x, y, used)
constexpr uint32_t kScanSlotRecords = 0x0C11CF16;   // vmu_scan_slot_records(): its low byte widens the list
constexpr uint32_t kPlaySe = 0x0C11603E;            // snd_play_se_command_2(effect)
constexpr uint32_t kDrawListHeader = 0x0C11A9B8;    // hud_draw_list_header(id)
constexpr uint32_t kOpenListWindow = 0x0C0ED0B2;    // hud_open_list_window(x, y, w, h)
constexpr uint32_t kCloseListWindow = 0x0C0ED0E2;   // hud_close_list_window()
constexpr uint32_t kDrawCursorSprite = 0x0C11A624;  // match_draw_sprite_160(y)

// Game data.
constexpr uint32_t kScreenBusy = 0x0C349E35;        // byte: nonzero while a card operation runs (no input, no blink)
constexpr uint32_t kCursor = 0x0C349F22;            // s8: the cursor's goal index
constexpr uint32_t kGoalCount = 0x0C349F23;         // s8: goals in the list
constexpr uint32_t kScroll = 0x0C349F29;            // byte: the first goal shown
constexpr uint32_t kListFlag = 0x0C349F28;          // byte: nonzero shows the cursor even with no goal
constexpr uint32_t kMode = 0x0C349F24;              // byte: 5 in the screen mode that marks every row
constexpr uint32_t kBlinkClock = 0x0C349F38;        // u32 frame counter of the arrows' blink
constexpr uint32_t kGoalRecords = 0x0C29E1A0;       // goal_record: 120-byte goal records
constexpr uint32_t kRecordBytes = 120, kFirstListRecord = 13;
constexpr uint32_t kRecordSideField = 10;           // halfword +10 of record 0: the bitfield packed as 1026
constexpr uint32_t kRecordSidePacked = 1026;
constexpr uint32_t kMatchState = 52, kStateSide = 84;  // context: match state; its s8 side
constexpr uint32_t kContextButtons = 68;            // context: word of pressed buttons, 16 bits per side
constexpr uint32_t kCardSlotIndex = 0x0C349F25;     // vmu_scan_slot_index
constexpr uint32_t kSlotFreeBlocks = 0x0C349F0E;    // s8 per card slot
constexpr uint32_t kTotalBlocks = 0x0C349F3C;       // s16 (and u32) total
constexpr uint32_t kGoalBlocks = 0x0C349ED6;        // s8 per goal count
constexpr uint32_t kListLimit = 0x0C349F1C;         // byte: goals that fit before the list grows a row
constexpr uint32_t kEditing = 0x0C349F32;           // s16: nonzero while a goal is being edited

constexpr uint32_t kButtonDown = 32, kButtonUp = 16;
constexpr uint32_t kCursorSound = 292;
constexpr int32_t kVisibleRows = 4, kMaxRows = 10;
constexpr float kScaleFactor = 0x1.999998p-1f;      // 0.8 as stored (0x3F4CCCCC)
constexpr float kArrowScale = 0x1.666666p-1f;       // 0.7 as stored (0x3F333333)
constexpr float kTenth = 0x1.999998p-4f;            // 0.1 as stored (0x3DCCCCCC)
constexpr uint32_t kRowLoop = 0x0C11D560;

// The y of list row `row`: row * 7 + 24.
int32_t row_y(int32_t row) { return row * 8 - row + 24; }

void play_cursor_sound() { call_game(kPlaySe, kCursorSound); }

}  // namespace

// save_draw_timer_digits on the caller's context: draws the goal list screen and moves its cursor. Returns the
// cursor's row in the window (the original leaves it in r0).
uint32_t draw_goal_list(ContextPointer context) {
    SavedMacl macl;
    // r8..r13, fr12..fr15, pr, macl and 12 bytes of locals.
    GuestFrame frame(60);

    // The arrows' blink: the clock mod 20 as an unsigned float, folded to a triangle 0..9; -1 while busy.
    float blink;
    if (load<int8_t>(kScreenBusy) == 0) {
        const float phase = static_cast<float>(static_cast<int32_t>(game_umod(load<uint32_t>(kBlinkClock), 20)));
        blink = 0.0f > phase ? phase + 0x1p32f : phase;
        if (!(10.0f > blink)) blink = std::fabs(19.0f - blink);
    } else {
        blink = -1.0f;
    }

    const uint32_t field = bitfield_extract_s16(kGoalRecords + kRecordSideField, kRecordSidePacked);
    const uint32_t side = static_cast<uint32_t>(static_cast<int32_t>(
                              load<int8_t>(load<uint32_t>(context.address + kMatchState) + kStateSide))) ^ field;
    call_game(kDrawSpriteAlpha, 20528u, 136.0f, 32.0f, 1.0f, 1.0f, call_game<float>(kLayerScale, 0u) * kScaleFactor,
              1.0f);
    call_game(kDrawRow, 0u, 0xFFFFFFFFu, 10u, 0u);
    call_game(kDrawSpriteScaled, 10u);
    {
        const uint32_t used = signed_index(load<int8_t>(kGoalBlocks + signed_index(load<int8_t>(kCursor))));
        const uint32_t total = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(kTotalBlocks)));
        const uint32_t free = signed_index(load<int8_t>(kSlotFreeBlocks + load<uint8_t>(kCardSlotIndex)));
        call_game(kDrawBlockMeter, free, 62u, 16u, total - used);
    }
    const uint32_t scanned = call_game<uint32_t>(kScanSlotRecords);
    const bool cardChanged = static_cast<uint8_t>(scanned) != 0;

    // The pad moves the cursor (the context's button word, 16 bits per side).
    if (load<int8_t>(kScreenBusy) == 0) {
        const uint32_t shift = static_cast<uint8_t>(side) * 16;
        const uint32_t down = logical_shift(kButtonDown, shift);
        if ((load<uint32_t>(context.address + kContextButtons) & down) != 0) {
            const int32_t limit = cardChanged ? load<int8_t>(kGoalCount) : load<int8_t>(kGoalCount) - 1;
            if (load<int8_t>(kCursor) < limit) {
                store<int8_t>(kCursor, static_cast<int8_t>(load<int8_t>(kCursor) + 1));
                play_cursor_sound();
            }
        }
        const uint32_t up = logical_shift(kButtonUp, shift);
        if ((load<uint32_t>(context.address + kContextButtons) & up) != 0 && load<int8_t>(kCursor) > 0) {
            store<int8_t>(kCursor, static_cast<int8_t>(load<int8_t>(kCursor) - 1));
            play_cursor_sound();
        }
    }

    // The window row of the cursor; with more than four goals the list scrolls and the arrows blink.
    int32_t cursorRow;
    if (load<int8_t>(kGoalCount) > 3) {
        const float arrowAlpha = (blink + 1.0f) * kTenth;
        const float arrowSize = 1.0f + 1.0f;
        const auto draw_arrow = [&](uint32_t sprite, float y) {
            const float depth = call_game<float>(kLayerScale, 0u) * kArrowScale;
            call_game(kDrawSpriteAlpha, sprite, 40.0f, y, arrowSize, arrowSize, depth, arrowAlpha);
        };
        if (load<int8_t>(kCursor) - static_cast<int32_t>(load<uint8_t>(kScroll)) >= kVisibleRows) {
            if (load<int8_t>(kScreenBusy) == 0) draw_arrow(20525u, 160.0f);
            store<int8_t>(kScroll, static_cast<int8_t>(load<int8_t>(kCursor) + 253));
            cursorRow = load<int8_t>(kCursor) - load<int8_t>(kScroll);
        } else if (load<int8_t>(kScroll) != 0) {
            if (load<int8_t>(kScreenBusy) == 0) draw_arrow(20525u, 160.0f);
            cursorRow = load<int8_t>(kCursor) - load<int8_t>(kScroll);
            if (static_cast<int8_t>(cursorRow) < 0) {
                store<int8_t>(kScroll, static_cast<int8_t>(load<int8_t>(kScroll) - 1));
                cursorRow = 0;
            }
        } else {
            cursorRow = load<int8_t>(kCursor);
            store<uint8_t>(kScroll, 0);
        }
        const int32_t lastShown = static_cast<int32_t>(load<uint8_t>(kScroll)) + 4;
        const int32_t end = cardChanged ? load<int8_t>(kGoalCount) + 1 : load<int8_t>(kGoalCount);
        if (end != lastShown && load<int8_t>(kCursor) + 1 != end) draw_arrow(20524u, 408.0f);
    } else {
        cursorRow = load<int8_t>(kCursor);
    }

    // The rows: goal records 13.. from the window's first row (at most ten).
    call_game(kDrawListHeader, 21u);
    const int32_t goals = load<int8_t>(kGoalCount);
    const uint8_t rows = static_cast<uint8_t>(
        load<uint32_t>(kTotalBlocks) > load<uint8_t>(kListLimit) ? goals : goals + 1);
    call_game(kOpenListWindow, 0u, 6u, 39u, 12u);
    const int32_t cursorY = row_y(static_cast<int8_t>(cursorRow));
    if (rows > 0) {
        for (int32_t row = 0; row < kMaxRows;) {
            const int32_t cursorAt = static_cast<int8_t>(cursorRow) + static_cast<int32_t>(load<uint8_t>(kScroll));
            const uint32_t busy = load<uint8_t>(kScreenBusy);
            const uint32_t record = kFirstListRecord + static_cast<uint32_t>(row);
            const uint32_t offset = multiply_32(kRecordBytes, record);
            const uint32_t editing = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(kEditing)));
            const uint32_t rowIndex = static_cast<uint32_t>(row);
            const uint32_t y = static_cast<uint32_t>(row_y(row));
            if (load<int16_t>(kGoalRecords + offset) != 0 || load<int16_t>(kEditing) != 0) {
                // A goal in the row: highlighted (with the editing flag) on the cursor's row.
                if (cursorAt != row) {
                    call_game(kDrawRow, record, rowIndex, y, 0u);
                } else {
                    // 0C11D59C..0C11D5BA: the busy/mode test is made twice, the second time with the mode byte read
                    // again; only a failed repeat (0C11D5CC) draws the empty row at the goal count's row instead.
                    bool emptyRow = false;
                    if (busy == 2 && load<uint8_t>(kMode) == 5) {
                        if (busy != 2) {
                            emptyRow = true;
                        } else if (load<uint8_t>(kMode) != 5) {
                            emptyRow = true;
                        }
                    }
                    if (emptyRow) {
                        call_game(kDrawRow, 0u, 0xFFFFFFFEu, static_cast<uint32_t>(row_y(load<int8_t>(kGoalCount))), 0u);
                    } else {
                        call_game(kDrawRow, record, rowIndex, y, editing);
                    }
                }
            } else if (busy != 2 && load<uint8_t>(kMode) == 5) {
                call_game(kDrawRow, 0u, 0xFFFFFFFFu, static_cast<uint32_t>(cursorY), 0u);
            } else if (busy != 2 && cursorAt == row) {
                call_game(kDrawRow, 0u, 0xFFFFFFFEu, y, editing);
            } else {
                call_game(kDrawRow, 0u, 0xFFFFFFFEu, y, 0u);
            }
            if (++row >= static_cast<int32_t>(rows)) break;
            loop_back_edge(kRowLoop);
        }
    }
    call_game(kCloseListWindow);
    if (load<int8_t>(kListFlag) != 0 || load<int8_t>(kGoalCount) != 0)
        call_game(kDrawCursorSprite, static_cast<uint32_t>(row_y(static_cast<int8_t>(cursorRow))));

    // The button legend.
    constexpr float kLegendY = 424.0f;
    const auto legend = [&](uint32_t sprite, float x) {
        const float depth = call_game<float>(kLayerScale, 0u) * kScaleFactor;
        call_game(kDrawSpriteAlpha, sprite, x, kLegendY, 1.0f, 1.0f, depth, 1.0f);
    };
    legend(20522u, 432.0f);
    legend(20523u, 496.0f);
    legend(20609u, 456.0f);
    legend(20569u, 520.0f);
    return static_cast<uint32_t>(cursorRow);
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C11D226, save_draw_timer_digits, game::save::draw_goal_list)
