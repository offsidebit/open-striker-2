// The group stage menu: its tables and the screen that shows them, drawn on the 8-unit HUD grid.
//
// The menu record is the group record (competition::Group in records.h): a cursor (group, matchday and matchCursor:
// group, matchday row and match column), 32 team cells (four per group: an icon kind and the team id), the group
// results (per group, per match the two scores and a result byte), the qualified teams' cells, a standing per team
// and ten player bytes (a name) per team. The rows table at 0C192BD8 gives, per row, the four cell offsets it shows.
// The pages shown are not bounded by this code, so their cells and results are reached by address.
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "abi.h"
#include "competition/functions.h"
#include "competition/records.h"
#include "gfx/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "input/functions.h"
#include "libc/runtime.h"
#include "match/functions.h"
#include "match/pad.h"
#include "player/ai/functions.h"
#include "player/functions.h"
#include "save/settings_record.h"
#include "sound/functions.h"

namespace vs2::game::hud {
namespace {

using competition::Group;
using competition::GroupStanding;
using competition::MatchResult;
using competition::TeamCell;

constexpr float kCellSize = 8.0f;
constexpr float kOne = 1.0f;
constexpr float kIconDepth = 0x1.023638p-9f;  // 0.00197 as the game stores it (0x3B011B1C)
constexpr float kFrameDepth = 0x1.0385c4p-9f;  // 0.00198 as the game stores it (0x3B01C2E2)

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
void draw_team_cell_row(ContextPointer context, uint32_t record, int32_t cellBase, uint32_t row, uint32_t column,
                        uint32_t topRow) {
    constexpr uint32_t kRowCells = 0x0C192BD8;  // s8 cell offsets, four per row
    constexpr uint32_t kRowLabels = 0x0C12E5E8;  // s16 sprite ids: labels, then the selected labels
    constexpr uint32_t kCells = offsetof(Group, cells), kEntries = offsetof(Group, results);
    constexpr uint32_t kRowCellCount = 4, kItems = 2, kIconsPerItem = 2;
    constexpr int32_t kEmptyKind = 112;
    constexpr uint32_t kBarOffset = 23, kBarWidth = 51;
    constexpr int32_t kBarSelected = 18782, kBarPlain = 18778;
    constexpr int32_t kMarkPlain = 18979, kMarkNumbers = 18954;
    constexpr int32_t kFrameTop = 18827, kFrameMiddle = 18826, kFrameRight = 18828, kFrameBottom = 18777;
    constexpr float kFrameMiddleWidth = 14.0f, kFrameRightOffset = 120.0f;

    const Group& cursor = in_game_memory<Group>(record);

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

        const bool selected = cursor.group == page && cursor.matchday == static_cast<int32_t>(row) &&
                              cursor.matchCursor == static_cast<int32_t>(item) && !bothEmpty;
        int32_t barFrame = kBarPlain;
        float barAlpha = kOne;
        if (selected) {
            barFrame = kBarSelected;
            barAlpha = selection_pulse(context);
        }
        call::hud_draw_framed_bar(barColumn, itemRow, kBarWidth, barFrame, barAlpha, selected ? 1u : 0u);

        const uint32_t iconRow = itemRow + 1;
        uint32_t iconColumn = barColumn + 1, stripColumn = barColumn + 7;
        for (uint32_t icon = 0; icon < kIconsPerItem; ++icon, stripColumn += 27, iconColumn += 43) {
            const uint32_t kind = static_cast<uint32_t>(secondKinds[2 * item + icon]);
            call::hud_draw_cell_icon(iconColumn, iconRow, kind, selected ? 1u : 0u);
            call::hud_draw_icon_strip(stripColumn, iconRow, kind);
        }

        const float markY = static_cast<float>(static_cast<int32_t>(itemRow + 2)) * kCellSize;
        const bool plainMark =
            entryFlag == 0 || (cursor.matchday == static_cast<int32_t>(row) && cursor.group == page &&
                               kinds[2 * item] == kEmptyKind && kinds[2 * item + 1] == kEmptyKind);
        if (plainMark) {
            const float markX = static_cast<float>(static_cast<int32_t>(barColumn + 23)) * kCellSize;
            call::hud_draw_sprite_alpha(kMarkPlain, markX, markY, kOne, kOne, kIconDepth, kOne);
        } else {
            const float markX = static_cast<float>(static_cast<int32_t>(barColumn + 24)) * kCellSize;
            call::hud_draw_sprite_alpha(kMarkNumbers, markX, markY, kOne, kOne, kIconDepth, kOne);
            uint32_t numberColumn = barColumn + 19;
            for (const uint32_t number : numbers) {
                call::hud_draw_cell_number(numberColumn, iconRow, number);
                numberColumn += 10;
            }
        }
    }

    const float frameY = static_cast<float>(static_cast<int32_t>(rowTop + topRow + 15)) * kCellSize;
    const float frameX = static_cast<float>(static_cast<int32_t>(column + 6)) * kCellSize;
    call::hud_draw_sprite_alpha(kFrameTop, frameX, frameY, kOne, kOne, kFrameDepth, kOne);
    const float innerX = frameX + kCellSize;
    call::hud_draw_sprite_alpha(kFrameMiddle, innerX, frameY, kFrameMiddleWidth, kOne, kFrameDepth, kOne);
    call::hud_draw_sprite_alpha(kFrameRight, frameX + kFrameRightOffset, frameY, kOne, kOne, kFrameDepth, kOne);
    call::hud_draw_sprite_alpha(kFrameBottom, innerX, frameY + kCellSize, kFrameMiddleWidth, kCellSize, kFrameDepth,
              kOne);

    const uint32_t label = kRowLabels + 2 * row;
    if (cursor.matchday == static_cast<int32_t>(row) && cursor.group == page) {
        const float pulse = selection_pulse(context);
        call::hud_draw_sprite_alpha(static_cast<int32_t>(load<int16_t>(label + 6)), frameX + kCellSize,
                  frameY + kCellSize, kOne, kOne, kIconDepth, pulse);
    } else {
        call::hud_draw_sprite_alpha(static_cast<int32_t>(load<int16_t>(label)), frameX + kCellSize, frameY + kCellSize,
                  kOne, kOne, kIconDepth, kOne);
    }
}

// hud_draw_side_menu_rows: one frame of the side menu screen of `record` (the group record: groupShown is the page
// shown, byte5 a flag set on leaving, pageSlide counts from -20 or 20 towards 0, panelSlide runs 0..15, frame is the
// closing frame count, byte12 the phase and closeRequest a pending close). Returns 1 on the frame the closing fade
// ends, else 0.
//
// Phase 0 is the opening (screen_opening_phase_tick). In phases 1 and 2 two panels slide in or out by 32 units per
// step of panelSlide: the upper one (phase 1 slides it in: panelSlide counts down) holds the page's rows
// (ai_set_three_rows) and title, the lower one (phase 2: panelSlide counts up to 15) the same rows drawn by
// group_table_draw. While the page slides (pageSlide not 0), the old and the new page are both drawn, shifted by 48
// / 20 units per step, clipped to the panel. When nothing moves the page arrows and the panel switch hint pulse.
// Then the pad of the side (side_controller_class) is read: right and left turn the page (up to page 7 and down to
// page 0), down in phase 1 with the panel in goes to phase 2, up in phase 2 with it out back to phase 1 (each with
// sound 293); button 4 (input_button_4_free) closes the menu (sounds 286 and 285), starting the closing fade when
// the cursor's page is the one shown in phase 1 or the cursor's row is past 2 - byte5 then says whether button 4
// came alone (bit 2, the pad's A button, pressed and none of 0x703 held) - and otherwise only raising the close
// request, which a later frame resolves (back to the cursor's page, or to phase 1). The fade (sprite 17856 over the
// screen, opacity frames / 18) runs for 30 frames.
int32_t draw_side_menu_rows(ContextPointer context, uint32_t record) {
    constexpr uint32_t kSessionRecord = 0x0C2DA628;  // u32: a record whose byte +2 is a mode
    constexpr uint32_t kPageTitles = 0x0C12E5F4;  // s16 sprite ids per page
    constexpr uint32_t kPressed = 0x44, kHeld = 0x3C;
    constexpr int8_t kPhaseOpening = 0, kPhaseUpper = 1, kPhaseLower = 2, kPanelSteps = 15;
    constexpr int8_t kSlideStart = 20, kLastPage = 7;
    constexpr uint32_t kTurnSound = 293, kCloseSoundA = 286, kCloseSoundB = 285;
    constexpr int32_t kFadeLength = 30;
    constexpr float kSlideStep = 32.0f, kPageShift = 48.0f, kPageShiftSteps = 20.0f;
    constexpr float kBarDepth = 0x1.0385c4p-9f;  // 0.00198 (0x3B01C2E2)
    constexpr float kPanelDepth = 0x1.04d55p-9f;  // 0.00199 (0x3B026AA8)
    constexpr float kFadeDepth = 0x1.003ee8p-9f;  // 0.001955 (0x3B001F74)

    Group& menu = in_game_memory<Group>(record);
    int8_t& pageSlide = menu.pageSlide;
    int8_t& panelSlide = menu.panelSlide;
    int8_t& closeRequest = menu.closeRequest;
    const auto set_byte = [](int8_t& field, int32_t value) { field = static_cast<int8_t>(value); };
    const auto sx = [](int32_t value) { return static_cast<uint32_t>(value); };
    const auto as_float = [](int32_t value) { return static_cast<float>(value); };
    const auto title = [](uint32_t table, int32_t page) {
        return static_cast<int32_t>(load<int16_t>(table + 2 * static_cast<uint32_t>(page)));
    };
    // The page slide's offset in units for `steps` (the slide byte, shifted by a whole page for the other page).
    const auto page_offset = [&](int32_t steps) { return as_float(steps) * kPageShift / kPageShiftSteps; };

    call::sprite_layer_clear_flags_all();
    call::hud_place_panel_cells(4u);
    const int8_t phase = menu.byte12;
    if (phase == kPhaseOpening) {
        call::screen_opening_phase_tick(record);
        return 0;
    }
    if (phase != kPhaseUpper && phase != kPhaseLower) return 0;

    const int32_t cells = 4 * menu.groupShown;
    int32_t side = load<int8_t>(load<uint32_t>(context.address + 12) + 10);
    if (load<int8_t>(load<uint32_t>(kSessionRecord) + 2) > 1) side = 2;
    call::side_controller_class(sx(side));
    const int32_t page = cells / 4;
    const int32_t nextCells = cells + 4, previousCells = cells - 4;

    // The upper panel.
    if (menu.byte12 == kPhaseUpper || panelSlide != kPanelSteps) {
        if (menu.byte12 == kPhaseUpper && panelSlide > 0) set_byte(panelSlide, panelSlide - 1);
        call::sprite_layer_alloc(2u, 28u, sx(6 - 4 * panelSlide), 18873u);
        call::sprite_layer_alloc(2u, 8u, sx(11 - 4 * panelSlide), 18855u);
        const auto upper_y = [&] { return -(as_float(panelSlide) * kSlideStep) + 416.0f; };
        if (menu.group == menu.groupShown && menu.byte12 == kPhaseUpper && menu.matchday < 3) {
            call::hud_draw_unit_sprite(18856, 512.0f, upper_y(), kBarDepth);
            call::hud_draw_unit_sprite(18982, 536.0f, upper_y(), kBarDepth);
        } else {
            call::hud_draw_unit_sprite(18856, 560.0f, upper_y(), kBarDepth);
            call::hud_draw_unit_sprite(18981, 584.0f, upper_y(), kBarDepth);
        }
        call::gfx_set_draw_rect(128.0f, 56.0f, 176.0f, 112.0f);
        if (pageSlide == 0) {
            call::ai_set_three_rows(record, sx(cells), 0u, sx(-(4 * panelSlide)));
            call::sprite_layer_alloc(2u, 16u, sx(7 - 4 * panelSlide), sx(title(kPageTitles, page)));
        } else {
            call::ai_set_three_rows(record, sx(cells), sx(4 * pageSlide), 0u);
            call::gfx_draw_asset_clipped(title(kPageTitles, page), page_offset(pageSlide) + 128.0f, 56.0f,
                                         kBarDepth,
                      kOne);
            if (pageSlide < 0) {
                call::ai_set_three_rows(record, sx(nextCells), sx(4 * (pageSlide + kSlideStart)), 0u);
                call::gfx_draw_asset_clipped(title(kPageTitles + 2, page),
                          page_offset(pageSlide + kSlideStart) + 128.0f, 56.0f, kBarDepth, kOne);
                set_byte(pageSlide, pageSlide + 1);
            } else {
                call::ai_set_three_rows(record, sx(previousCells), sx(4 * (pageSlide - kSlideStart)), 0u);
                call::gfx_draw_asset_clipped(title(kPageTitles, page - 1),
                          page_offset(pageSlide - kSlideStart) + 128.0f, 56.0f, kBarDepth, kOne);
                set_byte(pageSlide, pageSlide - 1);
            }
        }
    }

    // The lower panel.
    if (menu.byte12 == kPhaseLower || panelSlide != 0) {
        if (menu.byte12 == kPhaseLower && panelSlide < kPanelSteps) {
            set_byte(panelSlide, panelSlide + 1);
        }
        const auto lower_y = [&](float base) { return kSlideStep * as_float(kPanelSteps - panelSlide) + base; };
        call::hud_draw_sprite_alpha(18876, 272.0f, lower_y(80.0f), kOne, kOne, kPanelDepth, kOne);
        call::hud_draw_sprite_alpha(18855, 56.0f, lower_y(128.0f), kOne, kOne, kPanelDepth, kOne);
        call::hud_draw_unit_sprite(18856, 560.0f, lower_y(416.0f), kBarDepth);
        call::hud_draw_unit_sprite(18981, 584.0f, lower_y(416.0f), kBarDepth);
        constexpr float kLowerLeft = 120.0f;
        call::gfx_set_draw_rect(kLowerLeft, 96.0f, 168.0f, 152.0f);
        if (pageSlide == 0) {
            call::group_table_draw(record, sx(cells), 0u, sx(4 * (kPanelSteps - panelSlide)));
            call::hud_draw_sprite_alpha(title(kPageTitles, page), kLowerLeft, lower_y(96.0f), kOne, kOne, kPanelDepth,
                      kOne);
        } else {
            call::group_table_draw(record, sx(cells), sx(4 * pageSlide), 0u);
            call::gfx_draw_asset_clipped(title(kPageTitles, page), page_offset(pageSlide) + kLowerLeft, 96.0f,
                      kPanelDepth, kOne);
            if (pageSlide < 0) {
                call::group_table_draw(record, sx(nextCells), sx(4 * (pageSlide + kSlideStart)), 0u);
                call::gfx_draw_asset_clipped(title(kPageTitles + 2, page),
                          page_offset(pageSlide + kSlideStart) + kLowerLeft, 96.0f, kPanelDepth, kOne);
                set_byte(pageSlide, pageSlide + 1);
            } else {
                call::group_table_draw(record, sx(previousCells), sx(4 * (pageSlide - kSlideStart)), 0u);
                call::gfx_draw_asset_clipped(title(kPageTitles, page - 1),
                          page_offset(pageSlide - kSlideStart) + kLowerLeft, 96.0f, kPanelDepth, kOne);
                set_byte(pageSlide, pageSlide - 1);
            }
        }
    }

    // The pulsing page arrows and panel hint, while nothing moves.
    if (pageSlide == 0 && game_mod(panelSlide, kPanelSteps) == 0 && closeRequest == 0) {
        constexpr int32_t kPulsePhase = 30;
        const bool upperPhase = menu.byte12 == kPhaseUpper;
        if (cells > 0) {
            call::hud_draw_sprite_alpha(18821, 24.0f, 248.0f, kOne, kOne, kPanelDepth,
                      selection_pulse(context, kPulsePhase));
        }
        if (page < kLastPage) {
            call::hud_draw_sprite_alpha(18822, 592.0f, 248.0f, kOne, kOne, kPanelDepth,
                      selection_pulse(context, kPulsePhase));
        }
        if (upperPhase) {
            call::hud_draw_sprite_alpha(18820, 88.0f, 408.0f, kOne, kOne, kPanelDepth,
                      selection_pulse(context, kPulsePhase));
        } else {
            call::hud_draw_sprite_alpha(18823, 88.0f, 72.0f, kOne, kOne, kPanelDepth,
                      selection_pulse(context, kPulsePhase));
        }
    }

    // A close request: back to the cursor's page, or to phase 1.
    bool readPad = true;
    if (closeRequest != 0) {
        if (menu.byte12 == kPhaseUpper && menu.groupShown == menu.group) {
            set_byte(closeRequest, 0);
        } else if (menu.byte12 == kPhaseLower) {
            set_byte(menu.byte12, kPhaseUpper);
        } else if (panelSlide != 0) {
            // Wait for the panel to settle.
        } else if (pageSlide != 0) {
            readPad = false;
        } else if (menu.group >= menu.groupShown) {
            set_byte(pageSlide, kSlideStart);
            set_byte(menu.groupShown, menu.groupShown + 1);
        } else {
            set_byte(pageSlide, -kSlideStart);
            set_byte(menu.groupShown, menu.groupShown - 1);
        }
    }

    // The pad, once everything has settled.
    if (readPad && pageSlide == 0 && game_mod(panelSlide, kPanelSteps) == 0 && menu.frame == 0 &&
        closeRequest != 1) {
        // Dreamcast pad bits (Ra, La, Da, Ua) of the side's pad in the pressed mask; the second pad's are 16 higher.
        constexpr uint32_t kRight = 7, kLeft = 6, kDown = 5, kUp = 4;
        const uint32_t pads = sx(side + 1);
        const auto pressed = [&](uint32_t bit) {
            return (load<uint32_t>(context.address + kPressed) & match::pad_buttons(pads, bit)) != 0;
        };
        if (pressed(kRight) && menu.groupShown < kLastPage) {
            set_byte(pageSlide, kSlideStart);
            set_byte(menu.groupShown, menu.groupShown + 1);
            call::snd_play_se_command_2(kTurnSound);
        } else if (pressed(kLeft) && menu.groupShown > 0) {
            set_byte(pageSlide, -kSlideStart);
            set_byte(menu.groupShown, menu.groupShown - 1);
            call::snd_play_se_command_2(kTurnSound);
        } else if (pressed(kDown) && menu.byte12 == kPhaseUpper && panelSlide == 0) {
            set_byte(menu.byte12, kPhaseLower);
            call::snd_play_se_command_2(kTurnSound);
        } else if (pressed(kUp) && menu.byte12 == kPhaseLower && panelSlide == kPanelSteps) {
            set_byte(menu.byte12, kPhaseUpper);
            call::snd_play_se_command_2(kTurnSound);
        } else if (call::input_button_4_free(sx(side)) != 0) {
            if ((menu.groupShown == menu.group && menu.byte12 == kPhaseUpper) || menu.matchday > 2) {
                constexpr uint32_t kButton4 = 0x4, kOtherHeld = 1795;
                const bool alone = (load<uint32_t>(context.address + kPressed) & kButton4) != 0 &&
                                   (load<uint32_t>(context.address + kHeld) & kOtherHeld) == 0;
                set_byte(menu.byte5, alone ? 0 : 1);
                call::snd_play_se_command_2(kCloseSoundA);
                call::snd_play_se_command_2(kCloseSoundB);
                menu.frame = 1;
            } else {
                set_byte(closeRequest, 1);
                call::snd_play_se_command_2(kCloseSoundA);
                call::snd_play_se_command_2(kCloseSoundB);
            }
        }
    }

    // The closing fade.
    if (menu.frame == 0) return 0;
    constexpr float kFadeCorner = -8.0f, kFadeSteps = 18.0f;
    call::hud_draw_sprite_alpha(17856, kFadeCorner, kFadeCorner, 82.0f, 62.0f, kFadeDepth,
              as_float(menu.frame) / kFadeSteps);
    menu.frame = static_cast<int16_t>(menu.frame + 1);
    return menu.frame >= kFadeLength ? 1 : 0;
}

// hud_rank_three_stat_columns: the group tables. For each of the 8 groups of four teams (their cells, the team id
// in the second byte) it rebuilds the standings from the group's six results (per match the two scores and a result
// byte - 1 the first team won, 2 the second, other a draw; 0 not played) up to the matchday and group the screen
// shows (matchday and group, or all when matchday is 3 or more). The teams of each match come from 0C192D14; they
// are not bounded here, so their standings are reached by address. Each team's standing counts wins, losses and
// draws and its goals for and against. Points (3 per win, 1 per draw, starting from the table at 0C12E744), goals
// (0C12E754) and goal difference (0C12E764) are ranked (rank_words_descending) and combined into the final order:
// points first, then goal difference, then goals. The first two teams are copied to the qualified list (the group
// record's qualified cells and the Qualified record's cells, the ten player bytes to the Qualified record's), two
// bitfields of the Qualified record's settingsBits are refreshed from 0C2DB4CE/0C2DB4CF, and each team's 13-byte
// schedule entry (0C25AC20, by team id) gets its opponents, scores and results per round and its group position.
void rank_three_stat_columns(uint32_t record) {
    constexpr uint32_t kPointsStart = 0x0C12E744, kGoalsStart = 0x0C12E754, kDifferenceStart = 0x0C12E764;
    constexpr uint32_t kMatchTeams = 0x0C192D14;  // s8 pairs: the two teams (0..3) of each match
    constexpr uint32_t kFlagsHalfword = competition::kQualifiedAddress + offsetof(competition::Qualified, settingsBits);
    constexpr uint32_t kSchedules = 0x0C25AC20;  // 13 bytes per team id
    constexpr uint32_t kStandingBytes = sizeof(GroupStanding), kNameBytes = 10, kScheduleBytes = 13;
    constexpr int32_t kGroups = 8, kTeams = 4, kMatches = 6, kQualifiers = 2;
    constexpr int32_t kAllMatchdays = 3;
    constexpr int32_t kWin = 3, kDraw = 1;

    Group& groups = in_game_memory<Group>(record);
    const auto s8 = [](uint32_t address) { return static_cast<int32_t>(load<int8_t>(address)); };
    const auto bump_byte = [](uint32_t address) {
        store<int8_t>(address, static_cast<int8_t>(load<int8_t>(address) + 1));
    };

    int32_t shownGroup = 8, shownMatchday = 6;
    if (groups.matchday < kAllMatchdays) {
        shownMatchday = groups.matchday;
        shownGroup = groups.group;
    }
    const int32_t shownLimit = 8 * shownMatchday + shownGroup;

    for (GroupStanding& standing : groups.standings) {
        standing.conceded = 0;
        standing.scored = 0;
        standing.draws = 0;
        standing.losses = 0;
        standing.wins = 0;
    }

    for (int32_t group = 0; group < kGroups; ++group) {
        int32_t points[kTeams], goals[kTeams], difference[kTeams];
        for (int32_t team = 0; team < kTeams; ++team) {
            const uint32_t offset = 4 * static_cast<uint32_t>(team);
            points[team] = load<int32_t>(kPointsStart + offset);
            goals[team] = load<int32_t>(kGoalsStart + offset);
            difference[team] = load<int32_t>(kDifferenceStart + offset);
        }
        const MatchResult* const results = groups.results[group];
        const auto standing_of = [&](int32_t team) {
            return record + offsetof(Group, standings) + kStandingBytes * static_cast<uint32_t>(team + 4 * group);
        };

        for (int32_t match = 0; match < kMatches; ++match) {
            const MatchResult& result = results[match];
            if (static_cast<int8_t>(result.outcome) == 0) continue;
            if (!(shownLimit > 8 * (match / 2) + group)) continue;
            const uint32_t teams = kMatchTeams + 2 * static_cast<uint32_t>(match);
            if (static_cast<int8_t>(result.outcome) == 1) {
                points[s8(teams)] += kWin;
                bump_byte(standing_of(s8(teams)) + 0);
                bump_byte(standing_of(s8(teams + 1)) + 1);
            } else if (static_cast<int8_t>(result.outcome) == 2) {
                points[s8(teams + 1)] += kWin;
                bump_byte(standing_of(s8(teams)) + 1);
                bump_byte(standing_of(s8(teams + 1)) + 0);
            } else {
                points[s8(teams)] += kDraw;
                points[s8(teams + 1)] += kDraw;
                bump_byte(standing_of(s8(teams)) + 2);
                bump_byte(standing_of(s8(teams + 1)) + 2);
            }
            goals[s8(teams)] += static_cast<int32_t>(result.goalsFor);
            goals[s8(teams + 1)] += static_cast<int32_t>(result.goalsAgainst);
            difference[s8(teams)] += static_cast<int32_t>(uint32_t{result.goalsFor} - result.goalsAgainst);
            difference[s8(teams + 1)] += static_cast<int32_t>(uint32_t{result.goalsAgainst} - result.goalsFor);
        }

        GroupStanding* const groupStandings = &groups.standings[4 * group];
        for (int32_t team = 0; team < kTeams; ++team) {
            groupStandings[team].scored = static_cast<int16_t>(goals[team]);
        }
        for (int32_t team = 0; team < kTeams; ++team) {
            groupStandings[team].conceded = static_cast<int16_t>(goals[team] - difference[team]);
        }

        int32_t byPoints[kTeams], byDifference[kTeams], byGoals[kTeams], scores[kTeams];
        player::rank_descending(points, byPoints, kTeams);
        player::rank_descending(difference, byDifference, kTeams);
        player::rank_descending(goals, byGoals, kTeams);
        for (int32_t team = 0; team < kTeams; ++team) {
            scores[team] = 16 * (3 - byPoints[team]) + 4 * (3 - byDifference[team]) + 3 - byGoals[team];
        }
        int32_t finalRank[kTeams];
        player::rank_descending(scores, finalRank, kTeams);
        const auto order = [&](int32_t team) { return finalRank[team]; };

        int32_t qualified = 0;
        for (int32_t place = 0; place < kTeams; ++place) {
            for (int32_t team = 0; team < kTeams; ++team) {
                if (order(team) != place || qualified >= kQualifiers) continue;
                const int32_t slot = 2 * group + qualified;
                const TeamCell& cell = groups.cells[4 * group + team];
                groups.qualified[slot].mark = cell.mark;
                groups.qualified[slot].team = cell.team;
                competition::qualified().cells[slot].mark = cell.mark;
                competition::qualified().cells[slot].team = cell.team;
                const int8_t* const name = groups.playerBytes[4 * group + team];
                for (uint32_t i = 0; i < kNameBytes; ++i) {
                    competition::qualified().playerBytes[slot][i] = name[i];
                }
                ++qualified;
            }
        }
        bitfield_store_u16(kFlagsHalfword, 6, static_cast<uint8_t>(save::settings().modeSettings[1].settingB));
        bitfield_store_u16(kFlagsHalfword, 1542, static_cast<uint8_t>(save::settings().modeSettings[1].settingC));

        // The schedule entries: [0..2] the opponents per round, [3..5] the team's goals, [6..8] the opponent's,
        // [9..11] the result as seen by the team, [12] its group position (modulo 4).
        const TeamCell* const groupCells = &groups.cells[4 * group];
        const int8_t id0 = groupCells[0].team, id1 = groupCells[1].team;
        const int8_t id2 = groupCells[2].team, id3 = groupCells[3].team;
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
        int8_t positions[kTeams] = {};   // every team has a place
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
                positions[team] = position;
            }
        }
        const auto position_of = [&](uint32_t team) {
            return static_cast<int8_t>(positions[team] % 4);
        };
        store<int8_t>(entry_of(id0) + 12, position_of(0));
        store<int8_t>(entry1 + 12, position_of(1));
        store<int8_t>(entry2 + 12, position_of(2));
        store<int8_t>(entry3 + 12, position_of(3));

        // Each match into both teams' entries, `round` being its column.
        const MatchResult* next = results;
        const auto record_match = [&](uint32_t first, uint32_t second, uint32_t round) {
            const int8_t firstGoals = static_cast<int8_t>(next->goalsFor);
            store<int8_t>(second + 6 + round, firstGoals);
            store<int8_t>(first + 3 + round, firstGoals);
            const int8_t secondGoals = static_cast<int8_t>(next->goalsAgainst);
            store<int8_t>(second + 3 + round, secondGoals);
            store<int8_t>(first + 6 + round, secondGoals);
            store<int8_t>(first + 9 + round, static_cast<int8_t>(next->outcome));
            store<int8_t>(second + 9 + round, static_cast<int8_t>(static_cast<int8_t>(next->outcome) == 1 ? 2 : 1));
            ++next;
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
