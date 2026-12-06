// The options rows of the match menu (hud_options_rows_draw, 0C10E144): one row per entry of the current page, each a
// row kind (pad ports, phase statistics, mode settings, team options, three allowed-mode switches) drawn with its
// values, then the row's label on the left.
//
// The original is one function whose 76-byte frame stays open across three pieces: the start (0C10E144) opens it and
// jumps to the loop test (0C10F58E, hud_draw_pad_status_thunk), which jumps to the row body (0C10E17E,
// hud_draw_pad_status) while rows remain; the row body ends with its own copy of the loop test and jumps back to
// itself. All three are bound here (the loop test in pad_status_loop_tail.cpp) and run the same native loop: the start
// as a typed function, the two inner pieces - reached only from the generated originals, with the frame open - pick
// the loop up from that frame (page byte +30, row word +48 or r3, y float +60) and end by releasing it and returning
// from the parent, as the original does.
#include "hud/options_rows.h"

#include <cmath>
#include <cstdint>

#include "abi.h"
#include "gfx/sprite_layout.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::hud {
namespace {

// Game functions called.
constexpr uint32_t kDrawSpriteScaled = 0x0C0ED124;     // hud_draw_sprite_scaled(sprite, x, y, z, alpha)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;      // hud_draw_sprite_alpha(sprite, x, y, sx, sy, z, alpha)
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;       // hud_draw_unit_sprite(sprite, x, y, z)
constexpr uint32_t kDrawSpriteRow = 0x0C10DF1C;        // hud_draw_sprite_row(list, x, y, alpha)
constexpr uint32_t kDrawKindSprite = 0x0C10DFA8;       // hud_draw_kind_sprite_21103(kind, y, alpha)
constexpr uint32_t kPadPortGet = 0x0C1233B4;           // pad_port_get(port) -> port record
constexpr uint32_t kPhaseStatCode = 0x0C113164;        // match_phase_stat_code() (context in r14)
constexpr uint32_t kModeSettingColumn2 = 0x0C1131AE;   // match_mode_setting_column2() (context in r14)
constexpr uint32_t kModeSettingColumn3 = 0x0C1130EE;   // match_mode_setting_column3() (context in r14)
constexpr uint32_t kModeAllowedBits = 0x0C113202;      // player_mode_allowed_bits(bits) (context in r14)

// The binding addresses: the interrupt safe points of the jumps between the pieces.
constexpr uint32_t kLoopTest = 0x0C10F58E;
constexpr uint32_t kRowBody = 0x0C10E17E;

// The parent's frame: pr and 76 bytes of locals; the inner pieces read the loop state from it.
constexpr uint32_t kFrameBytes = 80, kSavedPr = 76;
constexpr uint32_t kFramePage = 30, kFrameRow = 48, kFrameY = 60;

// Page tables (indexed by the page byte).
constexpr uint32_t kPageRowCounts = 0x0C1A027C;   // u8: rows on the page
constexpr uint32_t kPageRowKinds = 0x0C1A02A8;    // word: address of the page's s8 row kinds
constexpr uint32_t kPageRowSpacing = 0x0C1A030C;  // float: y step between rows
constexpr uint32_t kKindEntries = 0x0C1A0660;     // word per row kind: address of an s8 per page, or 0

// Game state read by the rows.
constexpr uint32_t kCursorRow = 0x0C2DB4A0;       // s8: the selected row
constexpr uint32_t kTitleSettingA = 0x0C2DB4A1;   // s8: the title row's value (mode 1)
constexpr uint32_t kTitleSettingB = 0x0C2DA62C;   // s8: the title row's value (mode 3)
constexpr uint32_t kLabelSet = 0x0C2DB4B4;        // s8: 0 picks the first label tables
constexpr uint32_t kModeSettings = 0x0C2DB4CB;    // s8 at +4 * (mode mod 7)
constexpr uint32_t kBlinkTimer = 0x0C1A08EC;      // word: frame counter of the selected row's pulse
constexpr uint32_t kPadSeen0 = 0x0C1A08A8;        // s8 flags: pad port 0 / 1 has been connected
constexpr uint32_t kPadSeen1 = 0x0C1A08A9;
constexpr uint32_t kBlankPad = 0x000F06FE, kBlankPad2 = 2047;   // pad record words of an empty port

// Label tables (s16 sprite per row kind).
constexpr uint32_t kLabelsSelected = 0x0C1A02D6, kLabelsSelectedAlt = 0x0C1A02FA;
constexpr uint32_t kLabels = 0x0C1A02C4, kLabelsAlt = 0x0C1A02E8;

// Phase statistics row (kind 3).
constexpr uint32_t kPhaseListsOn = 0x0C1A040E;    // five s16 sprites per entry (10 bytes)
constexpr uint32_t kPhaseListsOff = 0x0C1A03E6;
constexpr uint32_t kPhaseColumnsX = 0x0C1A0438;   // float x per column
constexpr uint32_t kPhaseValueLists = 0x0C1A0328;

// Mode setting row (kind 4).
constexpr uint32_t kSettingColumnsX = 0x0C1A05EC;      // float x per column
constexpr uint32_t kSettingColumnsXWide = 0x0C1A0600;
constexpr uint32_t kSettingListsOn = 0x0C1A046E;
constexpr uint32_t kSettingListsOff = 0x0C1A0450;
constexpr uint32_t kSettingValueLists = 0x0C1A048C;

// Team option row (kind 5).
constexpr uint32_t kOptionSpritesOn = 0x0C1A0616;   // s16 per option
constexpr uint32_t kOptionSpritesOff = 0x0C1A060C;
constexpr uint32_t kOptionColumnsX = 0x0C1A0620;    // float x per option
constexpr uint32_t kOptionPairOn = 0x0C1A0614, kOptionPairOff = 0x0C1A061E;

constexpr uint32_t kListBytes = 10;                // five s16 per sprite list
constexpr uint32_t kLayoutWidth = 4, kLayoutHeight = 5;
constexpr uint32_t kFrameMask = 0xFFFFBFFFu;      // bit 14 of a sprite id is not part of its frame number

constexpr float kDepth = 0x1.04d55p-9f;           // 0.00199 as the game stores it (0x3B026AA8)
constexpr float kOpaque = 1.0f, kDimmed = 0x1.666666p-1f, kHalf = 0.5f;
constexpr float kPulseScale = 50.0f, kPulseFloor = 0x1.999998p-2f;   // 0.399999976 (0x3ECCCCCC)
constexpr float kCell = 8.0f;
constexpr float kFirstRowY = 80.0f, kTitleGap = 24.0f, kSubRowGap = 8.0f;

// The rows' shared loop state (the parent frame's page byte, row word and y float).
struct RowsLoop {
    ContextPointer context;
    int32_t page;
    int32_t row;
    float y;
};

// The per-row values the original keeps in its frame.
struct Row {
    int32_t kind;    // +31
    int32_t entry;   // +23: the kind's s8 for this page, -1 when the kind has none
    bool selected;   // +36: the cursor is on this row
};

int32_t menu_mode(ContextPointer context) {
    return load<int16_t>(load<uint32_t>(context.address + 52) + 8);
}

uint32_t frame_number(int32_t sprite) { return (static_cast<uint32_t>(sprite) & 0xFFFF) & kFrameMask; }
uint32_t sprite_width(int32_t sprite) { return load<uint8_t>(sprite_layout(frame_number(sprite)) + kLayoutWidth); }
uint32_t sprite_height(int32_t sprite) { return load<uint8_t>(sprite_layout(frame_number(sprite)) + kLayoutHeight); }

int32_t s16_entry(uint32_t table, int32_t index) {
    return load<int16_t>(table + (static_cast<uint32_t>(index) << 1));
}
float float_entry(uint32_t table, int32_t index) { return load<float>(table + (static_cast<uint32_t>(index) << 2)); }
uint32_t sprite_list(uint32_t table, int32_t index) { return table + static_cast<uint32_t>(index) * kListBytes; }

// The selected row's pulse: |timer mod 60 - 30| / 50 + 0.4, the timer taken unsigned (rt_unsigned_mod, whose
// division steps leave M, Q and T as the original's call does).
float pulse() {
    const int32_t phase = static_cast<int32_t>(game_umod(load<uint32_t>(kBlinkTimer), 60)) - 30;
    return std::fabs(static_cast<float>(phase)) / kPulseScale + kPulseFloor;
}

// The same from the context's menu record timer (+52 -> +44), signed (math_mod_int).
float record_pulse(ContextPointer context) {
    const int32_t timer = load<int32_t>(load<uint32_t>(context.address + 52) + 44);
    const int32_t phase = game_mod(timer, 60) - 30;
    return std::fabs(static_cast<float>(phase)) / kPulseScale + kPulseFloor;
}

void draw_scaled(int32_t sprite, float x, float y, float alpha) {
    call_game(kDrawSpriteScaled, sprite, x, y, kDepth, alpha);
}

void draw_list(uint32_t list, float x, float y, float alpha) { call_game(kDrawSpriteRow, list, x, y, alpha); }

// x of a sprite right-aligned at cell 72: (72 - width) cells.
float right_aligned_x(int32_t sprite) {
    return static_cast<float>(static_cast<int32_t>(72 - sprite_width(sprite))) * kCell;
}

// Kinds 1 and 2: a pad port's "connected" marks. The port's flag is set once its pad is present (the check against
// mode 6 reads port 0's flag for both ports, as the original does); the flag picks the sprite pair and which of the
// two pulses when the row is selected.
void draw_pad_row(const RowsLoop& loop, const Row& row, uint32_t port, uint32_t seenFlag) {
    const uint32_t pad = call_game<uint32_t>(kPadPortGet, port);
    const uint32_t word = load<uint32_t>(pad);
    const bool blank = word == kBlankPad || load<uint32_t>(pad) == kBlankPad2;
    if (!blank && !(menu_mode(loop.context) == 6 && load<int8_t>(kPadSeen0) == 1)) store<uint8_t>(seenFlag, 1);

    int32_t right, left;
    float rightAlpha, leftAlpha;
    if (load<int8_t>(seenFlag) == 0) {
        right = 21105;
        left = 21017;
        rightAlpha = row.selected ? pulse() : kOpaque;
        leftAlpha = kOpaque;
    } else {
        right = 21039;
        left = 21087;
        leftAlpha = row.selected ? pulse() : kOpaque;
        rightAlpha = kOpaque;
    }
    const float leftX = right_aligned_x(left);
    draw_scaled(left, leftX, loop.y, leftAlpha);
    const float rightX = leftX - static_cast<float>(static_cast<int32_t>(sprite_width(right) + 1)) * kCell;
    draw_scaled(right, rightX, loop.y, rightAlpha);
}

// The value columns after a row of sprite lists (kinds 3 and 4): a marker (`low` below `limit`, else `high`,
// raised by its height) at `markerX`, then one or two arrows around `arrowX` (the second left out when the value is
// `last`), then the value's own sprite list at `valueX`.
void draw_value_columns(const Row& row, float y, int32_t value, int32_t limit, int32_t last, float markerX,
                        float arrowX, float valueX, uint32_t valueLists) {
    int32_t marker;
    float alpha;
    if (value < limit) {
        marker = 21020;
        alpha = kOpaque;
    } else {
        marker = 21088;
        alpha = row.selected ? pulse() : kOpaque;
    }
    draw_scaled(marker, markerX, y - static_cast<float>(static_cast<int32_t>(sprite_height(marker))) * kCell, alpha);
    if (value < limit) {
        draw_scaled(21019, arrowX + 64.0f, y, alpha);
    } else {
        draw_scaled(row.selected ? 21109 : 21018, arrowX + -24.0f, y, alpha);
        if (value != last) draw_scaled(row.selected ? 21110 : 21019, arrowX + 64.0f, y, alpha);
    }
    draw_list(valueLists, valueX, y, alpha);
}

// Kind 3: the match phase statistics row.
void draw_phase_row(RowsLoop& loop, const Row& row) {
    if (row.entry != -1) {
        const float alpha = row.selected ? pulse() : kOpaque;
        draw_list(sprite_list(kPhaseListsOn, row.entry), 536.0f, loop.y, alpha);
        return;
    }
    const int32_t code = static_cast<int8_t>(call_game<int32_t>(kPhaseStatCode));
    loop.y = loop.y + kSubRowGap;
    for (int32_t column = 0; column < 4; ++column) {
        loop_back_edge(0x0C10E544);   // the loop is entered at its test: a safe point before every pass
        uint32_t list;
        float alpha;
        if (column == code) {
            list = sprite_list(kPhaseListsOn, column);
            alpha = row.selected ? pulse() : kOpaque;
        } else {
            list = sprite_list(kPhaseListsOff, column);
            alpha = kOpaque;
        }
        draw_list(list, float_entry(kPhaseColumnsX, column), loop.y, alpha);
    }
    // The column counter goes on to 5: the marker takes column 4's x, the arrows and the value column 5's.
    draw_value_columns(row, loop.y, code, 4, 18, float_entry(kPhaseColumnsX, 4), float_entry(kPhaseColumnsX, 5),
                       float_entry(kPhaseColumnsX, 5), sprite_list(kPhaseValueLists, code));
}

// Kind 4: the mode setting row (match_mode_setting_column2, or in mode 2 and on mode 1's row 4 the setting byte of
// the mode itself).
void draw_setting_row(RowsLoop& loop, Row& row) {
    bool fixed = false;   // frame byte +22
    int32_t setting = static_cast<int8_t>(call_game<int32_t>(kModeSettingColumn2));
    if (menu_mode(loop.context) == 2 || (menu_mode(loop.context) == 1 && loop.row == 4)) {
        const int32_t slot = game_mod(menu_mode(loop.context), 7);
        setting = load<int8_t>(kModeSettings + (static_cast<uint32_t>(slot) << 2));
        row.entry = -1;
        fixed = true;
    }

    if (row.entry != -1) {
        if (row.entry == 0) {
            const float alpha = row.selected ? pulse() : kOpaque;
            draw_scaled(21103, right_aligned_x(21103), loop.y, alpha);
            return;
        }
        // The entry's value list from its second sprite, 12 apart (8 after the second).
        uint32_t list = sprite_list(kSettingValueLists, row.entry);
        float x = 536.0f;
        const float alpha = row.selected ? record_pulse(loop.context) : kOpaque;
        for (int32_t k = 1; k < 5; ++k) {
            loop_back_edge(0x0C10EDD0);
            list += 2;
            const int32_t sprite = load<int16_t>(list);
            if (sprite != 0) {
                draw_scaled(sprite, x, loop.y, alpha);
                x = x + (k == 2 ? 8.0f : 12.0f);
            }
        }
        return;
    }

    float columnsX = 0.0f;   // frame +8
    loop.y = loop.y + kSubRowGap;
    const auto draw_columns = [&](uint32_t xTable, bool shifted, uint32_t backEdge) {
        for (int32_t column = 0; column < 3; ++column) {
            loop_back_edge(backEdge);
            float x = float_entry(xTable, column);
            if (shifted) x = x + columnsX;
            uint32_t list;
            float alpha;
            if (column + 1 == setting) {
                list = sprite_list(kSettingListsOn, column);
                alpha = row.selected ? pulse() : kOpaque;
            } else {
                list = sprite_list(kSettingListsOff, column);
                alpha = kOpaque;
            }
            draw_list(list, x, loop.y, alpha);
        }
    };
    if (fixed) {
        draw_columns(kSettingColumnsXWide, false, 0x0C10EA7C);
    } else {
        if (menu_mode(loop.context) != 2) {
            if (menu_mode(loop.context) != 3) {
                int32_t sprite;
                float alpha;
                if (setting == 4) {
                    sprite = 21089;
                    alpha = row.selected ? pulse() : kOpaque;
                } else {
                    sprite = 21021;
                    alpha = kOpaque;
                }
                draw_scaled(sprite, 432.0f, loop.y, alpha);
            } else {
                columnsX = 40.0f;
            }
            int32_t sprite;
            float alpha;
            if (setting == 0) {
                sprite = 21103;
                alpha = row.selected ? pulse() : kOpaque;
            } else {
                sprite = 21037;
                alpha = kOpaque;
            }
            draw_scaled(sprite, columnsX + 248.0f, loop.y, alpha);
        }
        draw_columns(kSettingColumnsX, true, 0x0C10E9B4);
    }
    // The column counter goes on to 4: the marker takes column 3's x, the arrows the phase table's column 4, the
    // value list column 4's x.
    draw_value_columns(row, loop.y, setting, 5, 34, float_entry(kSettingColumnsX, 3), float_entry(kPhaseColumnsX, 4),
                       float_entry(kSettingColumnsX, 4), sprite_list(kSettingValueLists, setting));
}

// Kind 5: the team option row (match_mode_setting_column3).
void draw_option_row(RowsLoop& loop, Row& row) {
    if (row.entry != -1) {
        const float alpha = row.selected ? pulse() : kOpaque;
        if (menu_mode(loop.context) == 1 && loop.row == 5) row.entry = 4;
        const int32_t sprite = s16_entry(kOptionSpritesOn, row.entry);
        draw_scaled(sprite, right_aligned_x(sprite), loop.y, alpha);
        return;
    }
    const int32_t option = static_cast<int8_t>(call_game<int32_t>(kModeSettingColumn3));   // frame byte +22
    if (menu_mode(loop.context) != 3) {
        for (int32_t column = 0; column < 5; ++column) {
            loop_back_edge(0x0C10EE42);
            if (!(column == 0 && menu_mode(loop.context) == 6)) {
                int32_t sprite;
                float alpha;
                if (option == column) {
                    sprite = s16_entry(kOptionSpritesOn, column);
                    alpha = row.selected ? pulse() : kOpaque;
                } else {
                    sprite = s16_entry(kOptionSpritesOff, column);
                    alpha = kOpaque;
                }
                draw_scaled(sprite, float_entry(kOptionColumnsX, column), loop.y, alpha);
            }
        }
        return;
    }
    // Mode 3: a pair, the chosen one of the two pulsing (column3 is called again here).
    const int32_t choice = static_cast<int8_t>(call_game<int32_t>(kModeSettingColumn3));   // frame byte +21
    int32_t first, second;
    float firstAlpha, secondAlpha;
    if (choice == 0) {
        first = load<int16_t>(kOptionPairOn);
        second = load<int16_t>(kOptionSpritesOn);
        firstAlpha = kOpaque;
        secondAlpha = row.selected ? pulse() : kOpaque;
    } else {
        first = load<int16_t>(kOptionPairOff);
        second = load<int16_t>(kOptionSpritesOff);
        firstAlpha = row.selected ? pulse() : kOpaque;
        secondAlpha = kOpaque;
    }
    const float firstX = right_aligned_x(first);
    draw_scaled(first, firstX, loop.y, firstAlpha);
    draw_scaled(second, firstX - static_cast<float>(static_cast<int32_t>(sprite_width(second) + 1)) * kCell, loop.y,
                secondAlpha);
}

// Kinds 6, 7 and 8: a switch drawn by hud_draw_kind_sprite_21103 - for a kind without an entry, 2 when the mode
// allows `bits` and 3 when not; otherwise 1 for entry 0 and 0 for any other.
void draw_switch_row(const RowsLoop& loop, const Row& row, uint32_t bits) {
    const float alpha = row.selected ? pulse() : kOpaque;
    int32_t state;
    if (row.entry == -1)
        state = call_game<uint32_t>(kModeAllowedBits, bits) != 0 ? 2 : 3;
    else
        state = row.entry == 0 ? 1 : 0;
    call_game(kDrawKindSprite, state, loop.y, alpha);
}

// The row's label at x 40 (0C10F1F0, also where a row of an unknown kind starts): on mode 3's and mode 1's first
// row a title pair, otherwise the label sprite of the row kind after the slider bars mode 1's rows 2..5 and every
// other row but the first get.
void draw_label(RowsLoop& loop, const Row& row) {
    float x = 40.0f;
    if ((menu_mode(loop.context) == 3 || menu_mode(loop.context) == 1) && loop.row == 0) {
        const int32_t value =
            menu_mode(loop.context) == 3 ? load<int8_t>(kTitleSettingB) : load<int8_t>(kTitleSettingA);
        int32_t second, first;
        float secondAlpha, firstAlpha;
        if (value == 0) {
            second = 21113;
            first = 21024;
            secondAlpha = row.selected ? pulse() : kHalf;
            firstAlpha = kOpaque;
        } else {
            second = 21025;
            first = 21112;
            secondAlpha = kOpaque;
            firstAlpha = row.selected ? pulse() : kHalf;
        }
        draw_scaled(first, x, loop.y, firstAlpha);
        // fmac: 8 * (width + 2) + x, two roundings as the recompiled code computes it.
        const float gap = static_cast<float>(static_cast<int32_t>(sprite_width(first) + 2));
        draw_scaled(second, kCell * gap + x, loop.y, secondAlpha);
        return;
    }

    const auto label_of = [&](uint32_t table, uint32_t alternate) {
        return s16_entry(load<int8_t>(kLabelSet) == 0 ? table : alternate, row.kind);
    };
    int32_t label;
    float labelAlpha;
    if (row.selected) {
        label = label_of(kLabelsSelected, kLabelsSelectedAlt);
        labelAlpha = kOpaque;
    } else {
        label = label_of(kLabels, kLabelsAlt);
        labelAlpha = kDimmed;
    }
    const float barAlpha = kOpaque;   // frame +52
    const auto draw_bar = [&](float width) {
        call_game(kDrawSpriteAlpha, 21091, x, loop.y + 16.0f, width, kOpaque, kDepth, barAlpha);
    };
    const auto draw_marker = [&](int32_t on, int32_t off) {
        const int32_t cursor = load<int8_t>(kCursorRow);
        const bool near = cursor == loop.row || load<int8_t>(kCursorRow) == loop.row + 1;
        call_game(kDrawUnitSprite, near ? on : off, x, loop.y, kDepth);
    };
    if (menu_mode(loop.context) == 1 && loop.row >= 2 && !(loop.row > 5)) {
        if (loop.row < 4) {
            if (loop.row == 2) {
                draw_marker(21090, 21023);
                draw_bar(70.0f);
            }
        } else if (loop.row == 4) {
            draw_marker(21108, 21042);
            draw_bar(70.0f);
        }
        x = x + 120.0f;
        if (loop.row != 4 && loop.row != 2) draw_bar(55.0f);
    } else if (loop.row != 0) {
        draw_bar(70.0f);
    }
    draw_scaled(label, x, loop.y, labelAlpha);
}

// One row (0C10E17E): the kind's values, the label, and after the first row the title gap.
void draw_row(RowsLoop& loop) {
    const uint32_t page = static_cast<uint32_t>(loop.page);
    Row row;
    row.kind = load<int8_t>(static_cast<uint32_t>(loop.row) + load<uint32_t>(kPageRowKinds + (page << 2)));
    const uint32_t entries = load<uint32_t>(kKindEntries + (static_cast<uint32_t>(row.kind) << 2));
    row.entry = entries != 0 ? load<int8_t>(page + entries) : -1;
    if (loop.row != 0) loop.y = loop.y + load<float>(kPageRowSpacing + (page << 2));
    row.selected = loop.row == load<int8_t>(kCursorRow);

    switch (row.kind) {
        case 1: draw_pad_row(loop, row, 0, kPadSeen0); break;
        case 2: draw_pad_row(loop, row, 1, kPadSeen1); break;
        case 3: draw_phase_row(loop, row); break;
        case 4: draw_setting_row(loop, row); break;
        case 5: draw_option_row(loop, row); break;
        case 6: draw_switch_row(loop, row, 1); break;
        case 7: draw_switch_row(loop, row, 2); break;
        case 8: draw_switch_row(loop, row, 4); break;
        default: break;
    }
    draw_label(loop, row);
    if (loop.row == 0) loop.y = loop.y + kTitleGap;
}

// The loop test (0C10F58E) and the rows after it: each row is entered through the row body's safe point.
void run_rows(RowsLoop& loop) {
    while (loop.row < static_cast<int32_t>(load<uint8_t>(kPageRowCounts + static_cast<uint32_t>(loop.page)))) {
        RC_CHECK(&g_cpu, kRowBody);
        draw_row(loop);
        ++loop.row;
    }
    g_cpu.t = 1;   // the loop test's last compare
}

// An inner piece's exit: the original releases the parent's frame and returns from the parent.
void leave_parent_frame(uint32_t frame) {
    g_cpu.pr = load<uint32_t>(frame + kSavedPr);
    g_cpu.r[15] = frame + kFrameBytes;
}

RowsLoop loop_from_frame(uint32_t frame, int32_t row) {
    return {ContextPointer{g_cpu.r[14]}, load<int8_t>(frame + kFramePage), row, load<float>(frame + kFrameY)};
}

}  // namespace

// hud_options_rows_draw (context in r14; the r4 argument is stored in the frame and never read): the page is the
// menu record's mode (s16 +8 of context +52) when it is 6, else that mode mod 7; the rows start at y 80.
void options_rows_draw(ContextPointer context) {
    const GuestFrame frame(kFrameBytes);   // pr and the 76 bytes of locals the rows run in
    const int32_t page = menu_mode(context) == 6 ? 6 : game_mod(menu_mode(context), 7);
    RowsLoop loop{context, static_cast<int8_t>(page), 0, kFirstRowY};
    RC_CHECK(&g_cpu, kLoopTest);
    run_rows(loop);
}

// hud_draw_pad_status (0C10E17E), entered with the parent's frame open: the row at frame +48, then the rest.
void options_rows_resume_at_row() {
    const uint32_t frame = g_cpu.r[15];
    RowsLoop loop = loop_from_frame(frame, load<int32_t>(frame + kFrameRow));
    draw_row(loop);
    ++loop.row;
    run_rows(loop);
    leave_parent_frame(frame);
}

// hud_draw_pad_status_thunk (0C10F58E), entered with the parent's frame open and the next row in r3.
void options_rows_resume_at_test() {
    const uint32_t frame = g_cpu.r[15];
    RowsLoop loop = loop_from_frame(frame, static_cast<int32_t>(g_cpu.r[3]));
    run_rows(loop);
    leave_parent_frame(frame);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C10E144, hud_options_rows_draw, game::hud::options_rows_draw)
VS2_GAME_FUNCTION(0x0C10E17E, hud_draw_pad_status, game::hud::options_rows_resume_at_row)
