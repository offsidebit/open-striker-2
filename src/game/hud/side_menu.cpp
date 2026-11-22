// The group stage menu: its tables and the screen that shows them, drawn on the 8-unit HUD grid.
//
// The menu record holds a cursor (bytes +0, +1, +2: group, matchday row and match column), 32 two-byte team cells
// from +15 (four per group: an icon kind and the team id), the group results from +111 (18 bytes per group,
// three per match: the two scores and a result byte), the qualified teams' cells at +79, an 8-byte standing per
// team from +256 and a ten-byte name per team from +512. The rows table at 0C192BD8 gives, per row, the four cell
// offsets it shows.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match/pad.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kDrawFramedBar = 0x0C08BFD0;    // hud_draw_framed_bar(column, row, width, frame, alpha) [highlight]
constexpr uint32_t kDrawCellIcon = 0x0C08C1FC;     // hud_draw_cell_icon(column, row, kind, animated) [pushed word]
constexpr uint32_t kDrawIconStrip = 0x0C08C294;    // hud_draw_icon_strip(column, row, kind)
constexpr uint32_t kDrawNumber = 0x0C08C302;       // hud_draw_cell_number(column, row, value): a number capped at 99
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;  // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)

constexpr float kCellSize = 8.0f;
constexpr float kOne = 1.0f;
constexpr float kIconDepth = 0x1.023638p-9f;       // 0.00197 as the game stores it (0x3B011B1C)
constexpr float kFrameDepth = 0x1.0385c4p-9f;      // 0.00198 as the game stores it (0x3B01C2E2)

// The pulse of a selected item: |(counter + phase) % 60 - 30| / 50 + 0.4, the counter being the word at +0x2C of
// the record at context +0x34.
float selection_pulse(ContextPointer context, int32_t phase = 0) {
    constexpr uint32_t kStateRecord = 0x34, kCounter = 0x2C;
    constexpr int32_t kPeriod = 60, kHalfPeriod = 30;
    constexpr float kPulseScale = 50.0f;
    constexpr float kPulseFloor = 0x1.999998p-2f;  // 0.4 as the game stores it (0x3ECCCCCC)
    const int32_t counter = load<int32_t>(load<uint32_t>(context.address + kStateRecord) + kCounter) + phase;
    const float offset = std::fabs(static_cast<float>(game_mod(counter, kPeriod) - kHalfPeriod));
    return offset / kPulseScale + kPulseFloor;
}

}  // namespace

// hud_draw_team_cell_row: draws row `row` of a menu screen of `record`, whose cells start at cell `cellBase`
// (page = cellBase / 4), from column `column` and the grid row given as the fifth (stack) argument.
//
// The row shows two items (columns 0 and 1), each 6 grid rows below the previous, starting 13 grid rows per
// row plus 14 below the top. An item is a framed bar 51 cells wide at column + 23 - pulsing and highlighted
// (frame 18782) while the cursor is on it and its first two cells are not both kind 112, else frame 18778 at
// full opacity - two cell icons (kinds from the cells' second bytes, 43 cells apart) with their icon strips
// (27 apart), and then either sprite 18979 (when the item's entry flag is clear, or the cursor's page and row
// are on it and both its cells are kind 112) or sprite 18954 and the entry's two numbers (10 cells apart).
// Below the items come the row's frame (sprites 18827, 18826 stretched 14 wide, 18828 and 18777) and the row's
// label (the s16 table 0C12E5E8: entry `row`, or entry `row + 3` pulsing while the cursor's page and row are
// on it).
void draw_team_cell_row(ContextPointer context, uint32_t record, int32_t cellBase, uint32_t row, uint32_t column) {
    constexpr uint32_t kRowCells = 0x0C192BD8;     // s8 cell offsets, four per row
    constexpr uint32_t kRowLabels = 0x0C12E5E8;    // s16 sprite ids: labels, then the selected labels
    constexpr uint32_t kCells = 15, kEntries = 111;
    constexpr uint32_t kCursorPage = 0, kCursorRow = 1, kCursorColumn = 2;
    constexpr uint32_t kRowCellCount = 4, kItems = 2, kIconsPerItem = 2;
    constexpr int32_t kEmptyKind = 112;
    constexpr uint32_t kBarOffset = 23, kBarWidth = 51;
    constexpr int32_t kBarSelected = 18782, kBarPlain = 18778;
    constexpr int32_t kMarkPlain = 18979, kMarkNumbers = 18954;
    constexpr int32_t kFrameTop = 18827, kFrameMiddle = 18826, kFrameRight = 18828, kFrameBottom = 18777;
    constexpr float kFrameMiddleWidth = 14.0f, kFrameRightOffset = 120.0f;
    const uint32_t topRow = stack_argument<uint32_t>(0);

    const SavedMacl savedMacl;     // the original saves MACL on entry and restores it on exit
    GuestFrame frame(160);         // r8..r13, fr12..fr15, pr, MACL and 112 bytes of locals
    const auto cursor = [record](uint32_t field) { return static_cast<int32_t>(load<int8_t>(record + field)); };

    // The row's four cells: icon kind (first byte) and second kind byte.
    int32_t kinds[kRowCellCount];
    int32_t secondKinds[kRowCellCount];
    for (uint32_t i = 0; i < kRowCellCount; ++i) {
        const int32_t offset = load<int8_t>(kRowCells + 4 * row + i);
        const uint32_t cell = record + kCells + 2 * (static_cast<uint32_t>(offset) + static_cast<uint32_t>(cellBase));
        secondKinds[i] = load<int8_t>(cell + 1);
        kinds[i] = load<int8_t>(cell);
    }

    const int32_t page = cellBase / 4;
    const uint32_t rowTop = multiply_32(13, row);
    const uint32_t barColumn = column + kBarOffset;
    for (uint32_t item = 0; item < kItems; ++item) {
        const uint32_t entry = record + kEntries + 3 * (6 * static_cast<uint32_t>(page) + 2 * row + item);
        const uint32_t numbers[2] = {load<uint8_t>(entry), load<uint8_t>(entry + 1)};
        const int32_t entryFlag = load<int8_t>(entry + 2);
        const uint32_t itemRow = 6 * item + rowTop + topRow + 14;
        const bool bothEmpty = kinds[2 * item] == kEmptyKind && kinds[2 * item + 1] == kEmptyKind;

        const bool selected = cursor(kCursorPage) == page && cursor(kCursorRow) == static_cast<int32_t>(row) &&
                              cursor(kCursorColumn) == static_cast<int32_t>(item) && !bothEmpty;
        int32_t barFrame = kBarPlain;
        float barAlpha = kOne;
        if (selected) {
            barFrame = kBarSelected;
            barAlpha = selection_pulse(context);
        }
        {
            const PushedWords pushed{1, selected ? 1u : 0u};
            call_game(kDrawFramedBar, barColumn, itemRow, kBarWidth, barFrame, barAlpha);
        }

        const uint32_t iconRow = itemRow + 1;
        uint32_t iconColumn = barColumn + 1, stripColumn = barColumn + 7;
        for (uint32_t icon = 0; icon < kIconsPerItem; ++icon, stripColumn += 27, iconColumn += 43) {
            const uint32_t kind = static_cast<uint32_t>(secondKinds[2 * item + icon]);
            {
                const PushedWords pushed{1};
                call_game(kDrawCellIcon, context, iconColumn, iconRow, kind, selected ? 1u : 0u);
            }
            call_game(kDrawIconStrip, stripColumn, iconRow, kind, 1u);
        }

        const float markY = static_cast<float>(static_cast<int32_t>(itemRow + 2)) * kCellSize;
        const bool plainMark = entryFlag == 0 || (cursor(kCursorRow) == static_cast<int32_t>(row) &&
                                                  cursor(kCursorPage) == page && kinds[2 * item] == kEmptyKind &&
                                                  kinds[2 * item + 1] == kEmptyKind);
        if (plainMark) {
            const float markX = static_cast<float>(static_cast<int32_t>(barColumn + 23)) * kCellSize;
            call_game(kDrawSpriteAlpha, kMarkPlain, markX, markY, kOne, kOne, kIconDepth, kOne);
        } else {
            const float markX = static_cast<float>(static_cast<int32_t>(barColumn + 24)) * kCellSize;
            call_game(kDrawSpriteAlpha, kMarkNumbers, markX, markY, kOne, kOne, kIconDepth, kOne);
            uint32_t numberColumn = barColumn + 19;
            for (const uint32_t number : numbers) {
                call_game(kDrawNumber, numberColumn, iconRow, number, 1u);
                numberColumn += 10;
            }
        }
    }

    const float frameY = static_cast<float>(static_cast<int32_t>(rowTop + topRow + 15)) * kCellSize;
    const float frameX = static_cast<float>(static_cast<int32_t>(column + 6)) * kCellSize;
    call_game(kDrawSpriteAlpha, kFrameTop, frameX, frameY, kOne, kOne, kFrameDepth, kOne);
    const float innerX = frameX + kCellSize;
    call_game(kDrawSpriteAlpha, kFrameMiddle, innerX, frameY, kFrameMiddleWidth, kOne, kFrameDepth, kOne);
    call_game(kDrawSpriteAlpha, kFrameRight, frameX + kFrameRightOffset, frameY, kOne, kOne, kFrameDepth, kOne);
    call_game(kDrawSpriteAlpha, kFrameBottom, innerX, frameY + kCellSize, kFrameMiddleWidth, kCellSize, kFrameDepth,
              kOne);

    const uint32_t label = kRowLabels + 2 * row;
    if (cursor(kCursorRow) == static_cast<int32_t>(row) && cursor(kCursorPage) == page) {
        const float pulse = selection_pulse(context);
        call_game(kDrawSpriteAlpha, static_cast<int32_t>(load<int16_t>(label + 6)), frameX + kCellSize,
                  frameY + kCellSize, kOne, kOne, kIconDepth, pulse);
    } else {
        call_game(kDrawSpriteAlpha, static_cast<int32_t>(load<int16_t>(label)), frameX + kCellSize,
                  frameY + kCellSize, kOne, kOne, kIconDepth, kOne);
    }
}

// hud_draw_side_menu_rows: one frame of the side menu screen of `record` (the menu record above, with more bytes:
// +3 the page shown, +5 a flag set on leaving, +6 the page slide (counts from -20 or 20 towards 0), +7 the
// panel slide (0..15), +10 the closing frame count (s16), +12 the phase and +13 a close request). Returns 1 on
// the frame the closing fade ends, else 0.
//
// Phase 0 is the opening (screen_opening_phase_tick). In phases 1 and 2 two panels slide in or out by 32 units
// per step of +7: the upper one (phase 1 slides it in: +7 counts down) holds the page's rows (ai_set_three_rows)
// and title, the lower one (phase 2: +7 counts up to 15) the same rows drawn by sub_0c089b88. While the page
// slides (+6 not 0), the old and the new page are both drawn, shifted by 48 / 20 units per step, clipped to the
// panel. When nothing moves the page arrows and the panel switch hint pulse. Then the pad of the side
// (side_controller_class) is read: right and left turn the page (up to page 7 and down to page 0), down in
// phase 1 with the panel in goes to phase 2, up in phase 2 with it out back to phase 1 (each with sound 293);
// button 4 (input_button_4_free) closes the menu (sounds 286 and 285), starting the closing fade when the
// cursor's page is the one shown in phase 1 or the cursor's row is past 2 - +5 then says whether button 4
// came alone (bit 2, the pad's A button, pressed and none of 0x703 held) - and otherwise only raising the close
// request, which a later frame resolves (back to the cursor's page, or to phase 1). The fade (sprite 17856 over
// the screen, opacity frames / 18) runs for 30 frames.
int32_t draw_side_menu_rows(ContextPointer context, uint32_t record) {
    constexpr uint32_t kClearLayerFlags = 0x0C122CC0;   // sprite_layer_clear_flags_all()
    constexpr uint32_t kPlacePanelCells = 0x0C0ECB9C;   // hud_place_panel_cells(count)
    constexpr uint32_t kOpeningTick = 0x0C08A298;       // screen_opening_phase_tick(record)
    constexpr uint32_t kSideClass = 0x0C085CD8;         // side_controller_class(side)
    constexpr uint32_t kLayerAlloc = 0x0C122798;        // sprite_layer_alloc(layer, column, row, asset)
    constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;    // hud_draw_unit_sprite(asset, x, y, z)
    constexpr uint32_t kSetDrawRect = 0x0C0ED3D8;       // gfx_set_draw_rect(left, top, right, bottom)
    constexpr uint32_t kUpperRows = 0x0C089AA0;         // ai_set_three_rows(record, cells, row shift, column shift)
    constexpr uint32_t kLowerRows = 0x0C089B88;         // group_table_draw(record, cells, row shift, column shift)
    constexpr uint32_t kDrawClipped = 0x0C0ED414;       // gfx_draw_asset_clipped(asset, x, y, z, alpha), inside the draw rect
    constexpr uint32_t kButton4Free = 0x0C1157E0;       // input_button_4_free(side)
    constexpr uint32_t kPlaySound = 0x0C11603E;         // snd_play_se_a(sound)
    constexpr uint32_t kSessionRecord = 0x0C2DA628;     // u32: a record whose byte +2 is a mode
    constexpr uint32_t kPageTitles = 0x0C12E5F4;        // s16 sprite ids per page
    constexpr uint32_t kCursorPage = 0, kCursorRow = 1, kShownPage = 3, kLeaveFlag = 5, kPageSlide = 6;
    constexpr uint32_t kPanelSlide = 7, kFadeFrames = 10, kPhase = 12, kCloseRequest = 13;
    constexpr uint32_t kPressed = 0x44, kHeld = 0x3C;
    constexpr int8_t kPhaseOpening = 0, kPhaseUpper = 1, kPhaseLower = 2, kPanelSteps = 15;
    constexpr int8_t kSlideStart = 20, kLastPage = 7;
    constexpr uint32_t kTurnSound = 293, kCloseSoundA = 286, kCloseSoundB = 285;
    constexpr int32_t kFadeLength = 30;
    constexpr float kSlideStep = 32.0f, kPageShift = 48.0f, kPageShiftSteps = 20.0f;
    constexpr float kBarDepth = 0x1.0385c4p-9f;         // 0.00198 (0x3B01C2E2)
    constexpr float kPanelDepth = 0x1.04d55p-9f;        // 0.00199 (0x3B026AA8)
    constexpr float kFadeDepth = 0x1.003ee8p-9f;        // 0.001955 (0x3B001F74)

    GuestFrame frame(68);   // r8..r13, fr12..fr15, pr and 24 bytes of locals
    const auto byte = [record](uint32_t field) { return load<int8_t>(record + field); };
    const auto set_byte = [record](uint32_t field, int32_t value) {
        store<int8_t>(record + field, static_cast<int8_t>(value));
    };
    const auto fade_frames = [record] { return load<int16_t>(record + kFadeFrames); };
    const auto sx = [](int32_t value) { return static_cast<uint32_t>(value); };
    const auto as_float = [](int32_t value) { return static_cast<float>(value); };
    const auto title = [](uint32_t table, int32_t page) {
        return static_cast<int32_t>(load<int16_t>(table + 2 * static_cast<uint32_t>(page)));
    };
    // The page slide's offset in units for `steps` (the slide byte, shifted by a whole page for the other page).
    const auto page_offset = [&](int32_t steps) { return as_float(steps) * kPageShift / kPageShiftSteps; };

    call_game(kClearLayerFlags);
    call_game(kPlacePanelCells, 4u);
    const int8_t phase = byte(kPhase);
    if (phase == kPhaseOpening) {
        call_game(kOpeningTick, record);
        return 0;
    }
    if (phase != kPhaseUpper && phase != kPhaseLower) return 0;

    const int32_t cells = 4 * byte(kShownPage);
    int32_t side = load<int8_t>(load<uint32_t>(context.address + 12) + 10);
    if (load<int8_t>(load<uint32_t>(kSessionRecord) + 2) > 1) side = 2;
    call_game(kSideClass, sx(side));
    const int32_t page = cells / 4;
    const int32_t nextCells = cells + 4, previousCells = cells - 4;

    // The upper panel.
    if (byte(kPhase) == kPhaseUpper || byte(kPanelSlide) != kPanelSteps) {
        if (byte(kPhase) == kPhaseUpper && byte(kPanelSlide) > 0) set_byte(kPanelSlide, byte(kPanelSlide) - 1);
        call_game(kLayerAlloc, 2u, 28u, sx(6 - 4 * byte(kPanelSlide)), 18873u);
        call_game(kLayerAlloc, 2u, 8u, sx(11 - 4 * byte(kPanelSlide)), 18855u);
        const auto upper_y = [&] { return -(as_float(byte(kPanelSlide)) * kSlideStep) + 416.0f; };
        if (byte(kCursorPage) == byte(kShownPage) && byte(kPhase) == kPhaseUpper && byte(kCursorRow) < 3) {
            call_game(kDrawUnitSprite, 18856, 512.0f, upper_y(), kBarDepth);
            call_game(kDrawUnitSprite, 18982, 536.0f, upper_y(), kBarDepth);
        } else {
            call_game(kDrawUnitSprite, 18856, 560.0f, upper_y(), kBarDepth);
            call_game(kDrawUnitSprite, 18981, 584.0f, upper_y(), kBarDepth);
        }
        call_game(kSetDrawRect, 128.0f, 56.0f, 176.0f, 112.0f);
        if (byte(kPageSlide) == 0) {
            call_game(kUpperRows, record, sx(cells), 0u, sx(-(4 * byte(kPanelSlide))));
            call_game(kLayerAlloc, 2u, 16u, sx(7 - 4 * byte(kPanelSlide)), sx(title(kPageTitles, page)));
        } else {
            call_game(kUpperRows, record, sx(cells), sx(4 * byte(kPageSlide)), 0u);
            call_game(kDrawClipped, title(kPageTitles, page), page_offset(byte(kPageSlide)) + 128.0f, 56.0f,
                      kBarDepth, kOne);
            if (byte(kPageSlide) < 0) {
                call_game(kUpperRows, record, sx(nextCells), sx(4 * (byte(kPageSlide) + kSlideStart)), 0u);
                call_game(kDrawClipped, title(kPageTitles + 2, page),
                          page_offset(byte(kPageSlide) + kSlideStart) + 128.0f, 56.0f, kBarDepth, kOne);
                set_byte(kPageSlide, byte(kPageSlide) + 1);
            } else {
                call_game(kUpperRows, record, sx(previousCells), sx(4 * (byte(kPageSlide) - kSlideStart)), 0u);
                call_game(kDrawClipped, title(kPageTitles, page - 1),
                          page_offset(byte(kPageSlide) - kSlideStart) + 128.0f, 56.0f, kBarDepth, kOne);
                set_byte(kPageSlide, byte(kPageSlide) - 1);
            }
        }
    }

    // The lower panel.
    if (byte(kPhase) == kPhaseLower || byte(kPanelSlide) != 0) {
        if (byte(kPhase) == kPhaseLower && byte(kPanelSlide) < kPanelSteps) {
            set_byte(kPanelSlide, byte(kPanelSlide) + 1);
        }
        const auto lower_y = [&](float base) { return kSlideStep * as_float(kPanelSteps - byte(kPanelSlide)) + base; };
        call_game(kDrawSpriteAlpha, 18876, 272.0f, lower_y(80.0f), kOne, kOne, kPanelDepth, kOne);
        call_game(kDrawSpriteAlpha, 18855, 56.0f, lower_y(128.0f), kOne, kOne, kPanelDepth, kOne);
        call_game(kDrawUnitSprite, 18856, 560.0f, lower_y(416.0f), kBarDepth);
        call_game(kDrawUnitSprite, 18981, 584.0f, lower_y(416.0f), kBarDepth);
        constexpr float kLowerLeft = 120.0f;
        call_game(kSetDrawRect, kLowerLeft, 96.0f, 168.0f, 152.0f);
        if (byte(kPageSlide) == 0) {
            call_game(kLowerRows, record, sx(cells), 0u, sx(4 * (kPanelSteps - byte(kPanelSlide))));
            call_game(kDrawSpriteAlpha, title(kPageTitles, page), kLowerLeft, lower_y(96.0f), kOne, kOne,
                      kPanelDepth, kOne);
        } else {
            call_game(kLowerRows, record, sx(cells), sx(4 * byte(kPageSlide)), 0u);
            call_game(kDrawClipped, title(kPageTitles, page), page_offset(byte(kPageSlide)) + kLowerLeft, 96.0f,
                      kPanelDepth, kOne);
            if (byte(kPageSlide) < 0) {
                call_game(kLowerRows, record, sx(nextCells), sx(4 * (byte(kPageSlide) + kSlideStart)), 0u);
                call_game(kDrawClipped, title(kPageTitles + 2, page),
                          page_offset(byte(kPageSlide) + kSlideStart) + kLowerLeft, 96.0f, kPanelDepth, kOne);
                set_byte(kPageSlide, byte(kPageSlide) + 1);
            } else {
                call_game(kLowerRows, record, sx(previousCells), sx(4 * (byte(kPageSlide) - kSlideStart)), 0u);
                call_game(kDrawClipped, title(kPageTitles, page - 1),
                          page_offset(byte(kPageSlide) - kSlideStart) + kLowerLeft, 96.0f, kPanelDepth, kOne);
                set_byte(kPageSlide, byte(kPageSlide) - 1);
            }
        }
    }

    // The pulsing page arrows and panel hint, while nothing moves.
    if (byte(kPageSlide) == 0 && game_mod(byte(kPanelSlide), kPanelSteps) == 0 && byte(kCloseRequest) == 0) {
        constexpr int32_t kPulsePhase = 30;
        const bool upperPhase = byte(kPhase) == kPhaseUpper;
        if (cells > 0) {
            call_game(kDrawSpriteAlpha, 18821, 24.0f, 248.0f, kOne, kOne, kPanelDepth,
                      selection_pulse(context, kPulsePhase));
        }
        if (page < kLastPage) {
            call_game(kDrawSpriteAlpha, 18822, 592.0f, 248.0f, kOne, kOne, kPanelDepth,
                      selection_pulse(context, kPulsePhase));
        }
        if (upperPhase) {
            call_game(kDrawSpriteAlpha, 18820, 88.0f, 408.0f, kOne, kOne, kPanelDepth,
                      selection_pulse(context, kPulsePhase));
        } else {
            call_game(kDrawSpriteAlpha, 18823, 88.0f, 72.0f, kOne, kOne, kPanelDepth,
                      selection_pulse(context, kPulsePhase));
        }
    }

    // A close request: back to the cursor's page, or to phase 1.
    bool readPad = true;
    if (byte(kCloseRequest) != 0) {
        if (byte(kPhase) == kPhaseUpper && byte(kShownPage) == byte(kCursorPage)) {
            set_byte(kCloseRequest, 0);
        } else if (byte(kPhase) == kPhaseLower) {
            set_byte(kPhase, kPhaseUpper);
        } else if (byte(kPanelSlide) != 0) {
            // Wait for the panel to settle.
        } else if (byte(kPageSlide) != 0) {
            readPad = false;
        } else if (byte(kCursorPage) >= byte(kShownPage)) {
            set_byte(kPageSlide, kSlideStart);
            set_byte(kShownPage, byte(kShownPage) + 1);
        } else {
            set_byte(kPageSlide, -kSlideStart);
            set_byte(kShownPage, byte(kShownPage) - 1);
        }
    }

    // The pad, once everything has settled.
    if (readPad && byte(kPageSlide) == 0 && game_mod(byte(kPanelSlide), kPanelSteps) == 0 && fade_frames() == 0 &&
        byte(kCloseRequest) != 1) {
        // Dreamcast pad bits (Ra, La, Da, Ua) of the side's pad in the pressed mask; the second pad's are 16 higher.
        constexpr uint32_t kRight = 7, kLeft = 6, kDown = 5, kUp = 4;
        const uint32_t pads = sx(side + 1);
        const auto pressed = [&](uint32_t bit) {
            return (load<uint32_t>(context.address + kPressed) & match::pad_buttons(pads, bit)) != 0;
        };
        if (pressed(kRight) && byte(kShownPage) < kLastPage) {
            set_byte(kPageSlide, kSlideStart);
            set_byte(kShownPage, byte(kShownPage) + 1);
            call_game(kPlaySound, kTurnSound);
        } else if (pressed(kLeft) && byte(kShownPage) > 0) {
            set_byte(kPageSlide, -kSlideStart);
            set_byte(kShownPage, byte(kShownPage) - 1);
            call_game(kPlaySound, kTurnSound);
        } else if (pressed(kDown) && byte(kPhase) == kPhaseUpper && byte(kPanelSlide) == 0) {
            set_byte(kPhase, kPhaseLower);
            call_game(kPlaySound, kTurnSound);
        } else if (pressed(kUp) && byte(kPhase) == kPhaseLower && byte(kPanelSlide) == kPanelSteps) {
            set_byte(kPhase, kPhaseUpper);
            call_game(kPlaySound, kTurnSound);
        } else if (call_game<int32_t>(kButton4Free, sx(side)) != 0) {
            if ((byte(kShownPage) == byte(kCursorPage) && byte(kPhase) == kPhaseUpper) || byte(kCursorRow) > 2) {
                constexpr uint32_t kButton4 = 0x4, kOtherHeld = 1795;
                const bool alone = (load<uint32_t>(context.address + kPressed) & kButton4) != 0 &&
                                   (load<uint32_t>(context.address + kHeld) & kOtherHeld) == 0;
                set_byte(kLeaveFlag, alone ? 0 : 1);
                call_game(kPlaySound, kCloseSoundA);
                call_game(kPlaySound, kCloseSoundB);
                store<int16_t>(record + kFadeFrames, 1);
            } else {
                set_byte(kCloseRequest, 1);
                call_game(kPlaySound, kCloseSoundA);
                call_game(kPlaySound, kCloseSoundB);
            }
        }
    }

    // The closing fade.
    if (fade_frames() == 0) return 0;
    constexpr float kFadeCorner = -8.0f, kFadeSteps = 18.0f;
    call_game(kDrawSpriteAlpha, 17856, kFadeCorner, kFadeCorner, 82.0f, 62.0f, kFadeDepth,
              as_float(fade_frames()) / kFadeSteps);
    store<int16_t>(record + kFadeFrames, static_cast<int16_t>(fade_frames() + 1));
    return fade_frames() >= kFadeLength ? 1 : 0;
}

// hud_rank_three_stat_columns: the group tables. For each of the 8 groups of four teams (their cells at +15, two
// bytes per team, the team id in the second byte) it rebuilds the standings from the group's six results (+111,
// 18 bytes per group: per match the two scores and a result byte - 1 the first team won, 2 the second, other a
// draw; 0 not played) up to the matchday and group the screen shows (bytes +1 and +0, or all when +1 is 3 or
// more). The teams of each match come from 0C192D14. Each team's 8-byte standing (+256) counts wins, losses and
// draws (bytes 0..2) and its goals for and against (s16 +4, +6). Points (3 per win, 1 per draw, starting from the
// table at 0C12E744), goals (0C12E754) and goal difference (0C12E764) are ranked (rank_words_descending) and
// combined into the final order: points first, then goal difference, then goals. The first two teams are copied
// to the qualified list (cells at +79 and at 0C2DB3DD, the ten-byte names from +512 to 0C2DB3FD), two bitfields
// of the halfword 0C2DB49E are refreshed from 0C2DB4CE/0C2DB4CF, and each team's 13-byte schedule entry
// (0C25AC20, by team id) gets its opponents, scores and results per round and its position in the group.
void rank_three_stat_columns(uint32_t record) {
    constexpr uint32_t kRankWords = 0x0C084988;          // rank_words_descending(words, ranks, count)
    constexpr uint32_t kPointsStart = 0x0C12E744, kGoalsStart = 0x0C12E754, kDifferenceStart = 0x0C12E764;
    constexpr uint32_t kMatchTeams = 0x0C192D14;         // s8 pairs: the two teams (0..3) of each match
    constexpr uint32_t kQualifiedCells = 0x0C2DB3DD;     // two bytes per qualified team
    constexpr uint32_t kQualifiedNames = 0x0C2DB3FD;     // ten bytes per qualified team
    constexpr uint32_t kFlagsHalfword = 0x0C2DB49E, kFlagSource = 0x0C2DB4CD;
    constexpr uint32_t kSchedules = 0x0C25AC20;          // 13 bytes per team id
    constexpr uint32_t kCells = 15, kQualifiedRecordCells = 79, kResults = 111, kStandings = 256, kNames = 512;
    constexpr uint32_t kStandingBytes = 8, kNameBytes = 10, kScheduleBytes = 13, kGroupResultBytes = 18;
    constexpr int32_t kGroups = 8, kTeams = 4, kMatches = 6, kQualifiers = 2;
    constexpr int32_t kAllMatchdays = 3;
    constexpr uint32_t kWin = 3, kDraw = 1;
    // Locals of the original frame that rank_words_descending reads and writes (the positions are kept there as
    // well: a team no rank matches keeps what the frame held).
    constexpr uint32_t kPositions = 84, kDifferenceRanks = 88, kGoalsRanks = 104, kOrderScores = 120;
    constexpr uint32_t kDifference = 136, kGoals = 152, kPoints = 168;

    const SavedMacl savedMacl;     // the original saves MACL on entry and restores it on exit
    GuestFrame frame(216);         // r8..r13, pr, MACL and 184 bytes of locals
    const auto s8 = [](uint32_t address) { return static_cast<int32_t>(load<int8_t>(address)); };
    const auto u8 = [](uint32_t address) { return static_cast<uint32_t>(load<uint8_t>(address)); };
    const auto word = [&](uint32_t local, int32_t team) { return frame[local] + 4 * static_cast<uint32_t>(team); };
    const auto add_word = [](uint32_t address, uint32_t amount) {
        store<uint32_t>(address, load<uint32_t>(address) + amount);
    };
    const auto bump_byte = [](uint32_t address) {
        store<int8_t>(address, static_cast<int8_t>(load<int8_t>(address) + 1));
    };

    int32_t shownGroup = 8, shownMatchday = 6;
    if (s8(record + 1) < kAllMatchdays) {
        shownMatchday = s8(record + 1);
        shownGroup = s8(record + 0);
    }
    const int32_t shownLimit = 8 * shownMatchday + shownGroup;

    uint32_t standing = record + kStandings;
    do {
        store<uint16_t>(standing + 6, 0);
        store<uint16_t>(standing + 4, 0);
        store<uint8_t>(standing + 2, 0);
        store<uint8_t>(standing + 1, 0);
        store<uint8_t>(standing + 0, 0);
        standing += kStandingBytes;
    } while (standing < record + kNames);

    for (int32_t group = 0; group < kGroups; ++group) {
        copy_struct_words(frame[kPoints], kPointsStart, 16);
        copy_struct_words(frame[kGoals], kGoalsStart, 16);
        copy_struct_words(frame[kDifference], kDifferenceStart, 16);
        const uint32_t results = record + kResults + kGroupResultBytes * static_cast<uint32_t>(group);
        const auto standing_of = [&](int32_t team) {
            return record + kStandings + kStandingBytes * static_cast<uint32_t>(team + 4 * group);
        };

        for (int32_t match = 0; match < kMatches; ++match) {
            const uint32_t result = results + 3 * static_cast<uint32_t>(match);
            if (s8(result + 2) == 0) continue;
            if (!(shownLimit > 8 * (match / 2) + group)) continue;
            const uint32_t teams = kMatchTeams + 2 * static_cast<uint32_t>(match);
            if (s8(result + 2) == 1) {
                add_word(word(kPoints, s8(teams)), kWin);
                bump_byte(standing_of(s8(teams)) + 0);
                bump_byte(standing_of(s8(teams + 1)) + 1);
            } else if (s8(result + 2) == 2) {
                add_word(word(kPoints, s8(teams + 1)), kWin);
                bump_byte(standing_of(s8(teams)) + 1);
                bump_byte(standing_of(s8(teams + 1)) + 0);
            } else {
                add_word(word(kPoints, s8(teams)), kDraw);
                add_word(word(kPoints, s8(teams + 1)), kDraw);
                bump_byte(standing_of(s8(teams)) + 2);
                bump_byte(standing_of(s8(teams + 1)) + 2);
            }
            add_word(word(kGoals, s8(teams)), u8(result + 0));
            add_word(word(kGoals, s8(teams + 1)), u8(result + 1));
            add_word(word(kDifference, s8(teams)), u8(result + 0) - u8(result + 1));
            add_word(word(kDifference, s8(teams + 1)), u8(result + 1) - u8(result + 0));
        }

        const uint32_t groupStandings = record + kStandings + 32 * static_cast<uint32_t>(group);
        for (int32_t team = 0; team < kTeams; ++team) {
            store<uint16_t>(groupStandings + kStandingBytes * team + 4,
                            static_cast<uint16_t>(load<uint32_t>(word(kGoals, team))));
        }
        for (int32_t team = 0; team < kTeams; ++team) {
            store<uint16_t>(groupStandings + kStandingBytes * team + 6,
                            static_cast<uint16_t>(load<uint32_t>(word(kGoals, team)) -
                                                  load<uint32_t>(word(kDifference, team))));
        }

        call_game(kRankWords, frame[kPoints], frame[kOrderScores], 4u);
        call_game(kRankWords, frame[kDifference], frame[kDifferenceRanks], 4u);
        call_game(kRankWords, frame[kGoals], frame[kGoalsRanks], 4u);
        for (int32_t team = 0; team < kTeams; ++team) {
            const uint32_t byDifference = 4 * (3 - load<uint32_t>(word(kDifferenceRanks, team)));
            const uint32_t byPoints = 16 * (3 - load<uint32_t>(word(kOrderScores, team)));
            store<uint32_t>(word(kOrderScores, team),
                            byDifference + byPoints - load<uint32_t>(word(kGoalsRanks, team)) + 3);
        }
        call_game(kRankWords, frame[kOrderScores], frame[kPoints], 4u);   // the final order, over the points
        const auto order = [&](int32_t team) { return load<int32_t>(word(kPoints, team)); };

        int32_t qualified = 0;
        for (int32_t place = 0; place < kTeams; ++place) {
            for (int32_t team = 0; team < kTeams; ++team) {
                if (order(team) != place || qualified >= kQualifiers) continue;
                const uint32_t slot = static_cast<uint32_t>(2 * group + qualified);
                const uint32_t cell = record + kCells + 2 * static_cast<uint32_t>(4 * group + team);
                store<int8_t>(record + kQualifiedRecordCells + 2 * slot, load<int8_t>(cell));
                store<int8_t>(record + kQualifiedRecordCells + 2 * slot + 1, load<int8_t>(cell + 1));
                store<int8_t>(kQualifiedCells + 2 * slot, load<int8_t>(cell));
                store<int8_t>(kQualifiedCells + 2 * slot + 1, load<int8_t>(cell + 1));
                const uint32_t name = record + kNames + kNameBytes * static_cast<uint32_t>(4 * group + team);
                for (uint32_t i = 0; i < kNameBytes; ++i) {
                    store<int8_t>(kQualifiedNames + kNameBytes * slot + i, load<int8_t>(name + i));
                }
                ++qualified;
            }
        }
        bitfield_store_u16(kFlagsHalfword, 6, u8(kFlagSource + 1));
        bitfield_store_u16(kFlagsHalfword, 1542, u8(kFlagSource + 2));

        // The schedule entries: [0..2] the opponents per round, [3..5] the team's goals, [6..8] the opponent's,
        // [9..11] the result as seen by the team, [12] its group position (modulo 4).
        const uint32_t groupCells = record + kCells + 8 * static_cast<uint32_t>(group);
        const int8_t id0 = load<int8_t>(groupCells + 1), id1 = load<int8_t>(groupCells + 3);
        const int8_t id2 = load<int8_t>(groupCells + 5), id3 = load<int8_t>(groupCells + 7);
        const auto entry_of = [](int8_t id) {
            return kSchedules + static_cast<uint32_t>(multiply_s16(kScheduleBytes, static_cast<uint32_t>(id)));
        };
        const uint32_t entry0 = entry_of(id0);
        store<int8_t>(entry0 + 0, id1);
        store<int8_t>(entry0 + 1, id2);
        store<int8_t>(entry0 + 2, id3);
        const uint32_t entry1 = entry_of(id1);
        store<int8_t>(entry1 + 0, id0);
        store<int8_t>(entry1 + 1, id3);
        store<int8_t>(entry1 + 2, id2);
        const uint32_t entry2 = entry_of(id2);
        store<int8_t>(entry2 + 0, id3);
        store<int8_t>(entry2 + 1, id0);
        store<int8_t>(entry2 + 2, id1);
        const uint32_t entry3 = entry_of(id3);
        store<int8_t>(entry3 + 0, id2);
        store<int8_t>(entry3 + 1, id1);
        store<int8_t>(entry3 + 2, id0);

        // Positions: teams with the same order value share a place, the next ones move down.
        int8_t shared = 0;
        for (int32_t place = 0; place < kTeams; ++place) {
            bool seen = false;
            int8_t position = static_cast<int8_t>(place + shared);
            for (int32_t team = 0; team < kTeams; ++team) {
                if (order(team) != place) continue;
                if (!seen) {
                    seen = true;
                } else {
                    shared = static_cast<int8_t>(shared + 1);
                    position = static_cast<int8_t>(position + 1);
                }
                store<int8_t>(frame[kPositions] + static_cast<uint32_t>(team), position);
            }
        }
        const auto position_of = [&](uint32_t team) {
            return static_cast<int8_t>(load<int8_t>(frame[kPositions] + team) % 4);
        };
        store<int8_t>(entry_of(id0) + 12, position_of(0));
        store<int8_t>(entry1 + 12, position_of(1));
        store<int8_t>(entry2 + 12, position_of(2));
        store<int8_t>(entry3 + 12, position_of(3));

        // Each match into both teams' entries, `round` being its column.
        uint32_t next = results;
        const auto record_match = [&](uint32_t first, uint32_t second, uint32_t round) {
            const int8_t firstGoals = load<int8_t>(next + 0);
            store<int8_t>(second + 6 + round, firstGoals);
            store<int8_t>(first + 3 + round, firstGoals);
            const int8_t secondGoals = load<int8_t>(next + 1);
            store<int8_t>(second + 3 + round, secondGoals);
            store<int8_t>(first + 6 + round, secondGoals);
            store<int8_t>(first + 9 + round, load<int8_t>(next + 2));
            store<int8_t>(second + 9 + round, static_cast<int8_t>(load<int8_t>(next + 2) == 1 ? 2 : 1));
            next += 3;
        };
        record_match(entry0, entry1, 0);
        record_match(entry2, entry3, 0);
        record_match(entry_of(id0), entry2, 1);
        record_match(entry1, entry3, 1);
        record_match(entry_of(id0), entry3, 2);
        record_match(entry1, entry2, 2);
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0896C0, hud_draw_team_cell_row, game::hud::draw_team_cell_row)
VS2_GAME_FUNCTION(0x0C08A440, hud_draw_side_menu_rows, game::hud::draw_side_menu_rows)
VS2_GAME_FUNCTION(0x0C08B040, hud_rank_three_stat_columns, game::hud::rank_three_stat_columns)
