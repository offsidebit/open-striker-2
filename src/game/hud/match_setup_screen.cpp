// The session (league) match setup screen, hud_match_setup_screen @0C081DE8, run once a frame by
// scene_match_setup_release (competition/session_scene.cpp) with the session record. The record's byte +0 is the
// screen's state:
//   0  the table: the ranking (12 rows from a scroll position, cursor row +4, first column +5) with points, goal
//      difference and the head-to-head cells, the pad moves the cursor and the columns, three buttons (button 4, the
//      pressed bits 0x400 and 0x200) choose; once a choice
//      is made (+7, +13 counts the closing frames to 20) the screen closes: 0 starts the next match, 1 and 2 switch
//      to the other states;
//   1  the side controller rows (hud_draw_side_controller_rows, a tail jump);
//   2  the VMU file screen (save), back to state 0 when it ends.
// States 0 and 1 first fade in by +13 (alpha +13 / 18).
//
// The record is laid out like the other competition records (competition/session_scene.cpp): s8 team count +1,
// cursor row +4, first shown column +5, +6, choice +7, s16 pairing index +10, side exchange flag +12, frame counter
// +13, flag +14, the head-to-head cells from +17 (117 bytes a team, 3 a cell {goals for, goals against, result}),
// the pairs from +4580, per team {mark, team code} from +6064 (mark 'p': nobody plays the team), the ranking (team
// indices best first) from +6182 and per team 10 bytes from +6278 (one per listed player).
//
// The original is two routines: the state switch (a 24-byte frame) and, for state 0, the table at 0C081F2A, a tail
// branch after the switch popped its frame (r13..r8, fr15..fr12, pr, MACL and 80 bytes of locals). The table's two
// float offsets (stack +60 and +12) are always 0.0; they are kept as variables so every float operation stays.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kClearSpriteFlags = 0x0C122CC0;         // sprite_layer_clear_flags_all()
constexpr uint32_t kPlacePanelCells = 0x0C0ECB9C;          // hud_place_panel_cells(count)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;          // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;           // hud_draw_unit_sprite(asset, x, y, z)
constexpr uint32_t kDrawSideControllerRows = 0x0C082F28;   // hud_draw_side_controller_rows(record) (state 1)
constexpr uint32_t kVmuEntryStep = 0x0C1202AE;             // vmu_file_screen_entry_step(0) -> 2, 3/4 when done
constexpr uint32_t kModeSettingRowDecode = 0x0C083B40;     // hud_mode_setting_row_decode(record)
constexpr uint32_t kResetMatchVars = 0x0C11904C;           // match_reset_vars(keep)
constexpr uint32_t kReleaseAssetGroup = 0x0C0EC45C;        // asset_group_release_all(group)
constexpr uint32_t kPlayTrack = 0x0C115FE4;                // snd_play_track(track)
constexpr uint32_t kAssetSlotUpdate = 0x0C0EC33C;          // asset_slot_update(group)
constexpr uint32_t kSideControllerClass = 0x0C085CD8;      // side_controller_class(pad)
constexpr uint32_t kDrawSpriteGridDiv = 0x0C083FC2;        // hud_draw_sprite_grid_div(value, kind, x, y)
constexpr uint32_t kPlayEffect = 0x0C11603E;               // snd_play_se_command_2(effect)
constexpr uint32_t kButton4Free = 0x0C1157E0;              // input_button_4_free(pad)
constexpr uint32_t kAssignMatchSides = 0x0C085898;         // competition_assign_match_sides(first cell, second cell)
constexpr uint32_t kDrawBorderedPanel = 0x0C0ED2E0;        // hud_draw_bordered_panel(asset, centre, x, y, w, h, ...)
constexpr uint32_t kDrawSideRowsStyled = 0x0C0E97EE;       // hud_draw_side_rows_styled(x, y, a, style)
constexpr uint32_t kInitSlotRecord = 0x0C0ABC3A;           // match_init_slot_record(side)
constexpr uint32_t kSetUpSides = 0x0C0855FA;               // match_set_up_sides(first, second, swap flag, mode)
constexpr uint32_t kClearListedFlags = 0x0C085A70;         // player_clear_listed_flags() (context)
constexpr uint32_t kCueCommand12 = 0x0C115F88;             // snd_cue_cmd_12(argument)

constexpr uint32_t kSessionRecordPointer = 0x0C2DA628;
constexpr uint32_t kModeRecordPointer = 0x0C2DAFA0;
constexpr uint32_t kRepeatCounter = 0x0C345FA4;            // s8 frames a direction is held (auto-repeat)
constexpr uint32_t kSpriteVariant = 0x0C2DB4B4;            // nonzero: the alternative label sprites
constexpr uint32_t kGroupIndex = 0x0C349F2A, kGroupTable = 0x0C1A191C;
constexpr uint32_t kTeamFlagAssets = 0x0C12DBA0;           // s16 per team code
constexpr uint32_t kTeamNameAssets = 0x0C12DB00;           // s16 per team code
constexpr uint32_t kRankAssets = 0x0C12DC04;               // s16 per ranking place

// Record fields.
constexpr uint32_t kState = 0, kTeams = 1, kCursor = 4, kFirstColumn = 5, kByte6 = 6, kChoice = 7;
constexpr uint32_t kPairIndex = 10, kSwap = 12, kFrames = 13, kFlag14 = 14;
constexpr uint32_t kCells = 17, kRowBytes = 117, kCellBytes = 3;
constexpr uint32_t kPairs = 4580, kMarks = 6064, kRanking = 6182, kPlayerBytes = 6278, kPlayerRow = 10;
constexpr int32_t kUnattended = 'p';

// Context (r14) fields.
constexpr uint32_t kPadObject = 12, kClockObject = 52, kHeld = 60, kPressed = 68, kPlayers = 108;

constexpr float kOne = 1.0f;
constexpr float kDepth = 0x1.04d55p-9f;          // 0x3B026AA8
constexpr float kNameDepth = 0x1.042d88p-9f;     // 0x3B0216C4
constexpr float kBarDepth = 0x1.057d14p-9f;      // 0x3B02BE8A
constexpr float kFadeDepth = 0x1.023638p-9f;     // 0x3B011B1C (state 0, also the closing caption)
constexpr float kFadeDepth1 = 0x1.003ee8p-9f;    // 0x3B001F74 (state 1)
constexpr float kPanelDepth = 0x1.02ddfcp-9f;    // 0x3B016EFE
constexpr float kCaptionDepth = 0x1.018e72p-9f;  // 0x3B00C739
constexpr float kButtonDepth = 0x1.00e6aep-9f;   // 0x3B007357
constexpr float kPulseBase = 0x1.999998p-2f;     // 0x3ECCCCCC (0.4 rounded down)
constexpr float kPanelAlpha = 0x1.666666p-1f;    // 0x3F333333

int32_t byte_at(uint32_t address) { return load<int8_t>(address); }
uint32_t asset_at(uint32_t table, int32_t index) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(table + 2 * static_cast<uint32_t>(index))));
}

void draw(uint32_t asset, float x, float y, float z, float alpha) {
    call_game(kDrawSpriteAlpha, asset, x, y, kOne, kOne, z, alpha);
}

// A pad's bits in the context's button words: pad numbers 1 and 2 (bit 0 / bit 1 of pad + 1) at the low and the
// high half.
uint32_t pad_mask(uint32_t pad, uint32_t bits) {
    const uint32_t p = pad + 1;
    return ((p & 1) != 0 ? bits : 0) | ((p & 2) != 0 ? bits << 16 : 0);
}

// The number of pairings of a round robin of `teams`: n (n - 1) / 2, halved rounding towards zero.
int32_t pairing_count(int32_t teams) {
    const int32_t product = static_cast<int32_t>(static_cast<uint32_t>(teams) * static_cast<uint32_t>(teams - 1));
    return (product + (product < 0 ? 1 : 0)) >> 1;
}

// The blinking alpha: the clock (context +52 -> +44) plus `shift` modulo 60, minus 30, |.| / 50 + 0.4.
float pulse_alpha(uint32_t context, uint32_t shift) {
    const uint32_t clock = load<uint32_t>(load<uint32_t>(context + kClockObject) + 44);
    const int32_t phase = game_mod(static_cast<int32_t>(clock + shift), 60) - 30;
    return std::fabs(static_cast<float>(phase)) / 50.0f + kPulseBase;
}

// A direction: just pressed while the repeat counter is 0, or held at the counter's repeat step 15.
bool direction(uint32_t context, uint32_t mask) {
    if ((load<uint32_t>(context + kPressed) & mask) != 0 && byte_at(kRepeatCounter) == 0) return true;
    return (load<uint32_t>(context + kHeld) & mask) != 0 && byte_at(kRepeatCounter) == 15;
}

// The auto-repeat counter: counts while a direction is held, restarts on a press, wraps 9..15 back into 8..15.
void update_repeat_counter(uint32_t context, uint32_t pad) {
    const uint32_t mask = pad_mask(pad, 0xF0);
    if ((load<uint32_t>(context + kHeld) & mask) != 0)
        store<uint8_t>(kRepeatCounter, static_cast<uint8_t>(byte_at(kRepeatCounter) + 1));
    else
        store<uint8_t>(kRepeatCounter, 0);
    if ((load<uint32_t>(context + kPressed) & mask) != 0) store<uint8_t>(kRepeatCounter, 0);
    if (byte_at(kRepeatCounter) > 8) {
        int32_t over = byte_at(kRepeatCounter) - 8;
        over = over >= 0 ? (over & 7) : -((-over) & 7);
        store<uint8_t>(kRepeatCounter, static_cast<uint8_t>(over + 8));
    }
}

uint32_t team_at(uint32_t record, int32_t place) {
    return record + kRanking + static_cast<uint32_t>(place);
}
uint32_t cell_address(uint32_t record, int32_t team, int32_t opponent) {
    return record + kCells + static_cast<uint32_t>(team * static_cast<int32_t>(kRowBytes)) +
           static_cast<uint32_t>(opponent * static_cast<int32_t>(kCellBytes));
}

// The head-to-head cell sprite of a result code.
uint32_t result_sprite(int32_t result) {
    switch (result) {
    case 1: return 19772;
    case 4: return 19789;
    case 2: return 19769;
    case 5: return 19785;
    case 6: return byte_at(kSpriteVariant) == 0 ? 19791 : 19795;
    case 7: return byte_at(kSpriteVariant) == 0 ? 19787 : 19794;
    case 3: return 19768;
    default: return 19770;
    }
}

void play(uint32_t effect) { call_game(kPlayEffect, effect); }
void play_confirm() {
    play(286);
    play(285);
}

// The table (0C081F2A): draws the screen, handles the pad and, once the closing count reaches 20, acts on the
// choice. Returns 1 when the screen is done (a match was set up, or an unknown choice), else 0.
uint32_t table_screen(uint32_t record, ContextPointer context) {
    SavedMacl macl;
    GuestFrame frame(128);
    const uint32_t ctx = context.address;

    uint32_t pad = static_cast<uint32_t>(byte_at(load<uint32_t>(ctx + kPadObject) + 10));
    if (byte_at(load<uint32_t>(kSessionRecordPointer) + 2) > 1) pad = 2;
    call_game(kSideControllerClass, pad);
    const float offset_x = 0.0f, offset_y = 0.0f;

    update_repeat_counter(ctx, pad);

    // Header.
    draw(19779, 128.0f, 40.0f, kDepth, kOne);
    const float header_y = offset_y + 104.0f;
    const float shift = offset_x * 10.0f;
    draw(19751, -shift + 32.0f, header_y, kDepth, kOne);
    draw(19750, 498.0f - shift, header_y, kDepth, kOne);
    draw(19741, 564.0f - shift, header_y, kDepth, kOne);
    call_game(kDrawUnitSprite, 19802u, 40.0f, 416.0f, kDepth);
    if (byte_at(kSpriteVariant) == 0)
        call_game(kDrawUnitSprite, 19803u, 96.0f, 416.0f, kDepth);
    else
        call_game(kDrawUnitSprite, 19804u, 96.0f, 416.0f, kDepth);

    // Button labels while no choice is made: with the next match (pairings left) or without.
    if (byte_at(record + kFrames) == 0) {
        const uint32_t session = load<uint32_t>(kSessionRecordPointer);
        const int32_t index = load<int16_t>(session + kPairIndex);
        if (index < pairing_count(byte_at(session + kTeams))) {
            draw(19760, 368.0f, 416.0f, kDepth, kOne);
            draw(19761, 392.0f, 416.0f, kDepth, kOne);
            draw(19765, 432.0f, 416.0f, kDepth, kOne);
            draw(19762, 456.0f, 416.0f, kDepth, kOne);
            draw(19766, 544.0f, 416.0f, kDepth, kOne);
            draw(19763, 568.0f, 416.0f, kDepth, kOne);
        } else {
            draw(19760, 440.0f, 416.0f, kDepth, kOne);
            draw(19761, 464.0f, 416.0f, kDepth, kOne);
            draw(19765, 504.0f, 416.0f, kDepth, kOne);
            draw(19762, 528.0f, 416.0f, kDepth, kOne);
        }
    }

    // The first shown row: cursor - 6, at most teams - 12, at least 0. Scroll arrows blink where more rows or
    // columns are.
    int32_t first = byte_at(record + kCursor) - 6;
    if (first > byte_at(record + kTeams) - 12) first = byte_at(record + kTeams) - 12;
    if (first < 0) first = 0;
    if (byte_at(record + kCursor) > 6 && byte_at(record + kTeams) > 12)
        call_game(kDrawSpriteAlpha, 19777u, 24.0f, 112.0f, kOne, kOne, kDepth, pulse_alpha(ctx, 30));
    {
        const int32_t teams = byte_at(record + kTeams);
        if (teams > 12 && byte_at(record + kCursor) < teams - 6)
            call_game(kDrawSpriteAlpha, 19774u, 24.0f, 416.0f, kOne, kOne, kDepth, pulse_alpha(ctx, 30));
    }
    if (byte_at(record + kFirstColumn) > 0)
        call_game(kDrawSpriteAlpha, 19775u, 144.0f, 88.0f, kOne, kOne, kDepth, pulse_alpha(ctx, 30));
    if (byte_at(record + kFirstColumn) < byte_at(record + kTeams) - 10)
        call_game(kDrawSpriteAlpha, 19776u, 480.0f, 88.0f, kOne, kOne, kDepth, pulse_alpha(ctx, 30));

    // Column heads: the flags of the 10 shown columns' teams (half alpha for unattended teams), blanks past the end.
    const float column_x = offset_x * 22.0f;
    const float column_y = offset_y + 96.0f;
    for (int32_t column = 0; column < 10; ++column) {
        loop_back_edge(0x0C0823AC);
        const float x = static_cast<float>(column) * 32.0f;
        const int32_t place = byte_at(record + kFirstColumn) + column;
        if (place >= byte_at(record + kTeams)) {
            draw(19755, (x + column_x) + 160.0f, column_y, kDepth, kOne);
            continue;
        }
        const uint32_t team_cell = record + kMarks + 2 * static_cast<uint32_t>(byte_at(team_at(record, place)));
        const float alpha = byte_at(team_cell) == kUnattended ? 0.5f : kOne;
        draw(asset_at(kTeamFlagAssets, byte_at(team_cell + 1)), (x + column_x) + 160.0f, column_y, kDepth, alpha);
    }

    const float name_x = column_x + 88.0f;
    const float mark_x = column_x + 24.0f;
    const float bar_x = column_x + 160.0f;
    const float tail_x = 496.0f - shift;

    // The 12 shown rows.
    for (int32_t line = 0; line < 12; ++line) {
        loop_back_edge(0x0C0824F2);
        const int32_t row = line + first;
        const uint32_t row_cell = record + kMarks + 2 * static_cast<uint32_t>(byte_at(team_at(record, row)));
        const int32_t code = byte_at(row_cell + 1);
        const int32_t mark = byte_at(row_cell);

        if (row < byte_at(record + kTeams)) {
            // Points (win 3, shoot-out win 2, penalty win or draw 1) and goal difference against every team.
            int32_t points = 0, difference = 0;
            for (int32_t opponent = 0; opponent < byte_at(record + kTeams); ++opponent) {
                loop_back_edge(0x0C082530);
                if (byte_at(team_at(record, row)) == opponent) continue;
                switch (byte_at(cell_address(record, byte_at(team_at(record, row)), opponent) + 2)) {
                case 1: points += 3; break;
                case 6: points += 2; break;
                case 4: points += 1; break;
                case 2: case 7: case 5: break;
                case 3: points += 1; break;
                default: break;
                }
                const uint32_t cell = cell_address(record, byte_at(team_at(record, row)), opponent);
                difference += static_cast<int32_t>(load<uint8_t>(cell)) - static_cast<int32_t>(load<uint8_t>(cell + 1));
            }

            const uint32_t name = kTeamNameAssets + 2 * static_cast<uint32_t>(code);
            const float step = static_cast<float>(line);
            if (mark != kUnattended) {
                const float alpha = pulse_alpha(ctx, 0) / (kOne + kOne) + 0.5f;
                const float y = 24.0f * step + offset_y;
                call_game(kDrawSpriteAlpha, static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(name))), name_x,
                          y + 128.0f, kOne, kOne, kNameDepth, alpha);
            } else {
                const float y = 24.0f * step + offset_y;
                call_game(kDrawSpriteAlpha, static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(name))), name_x,
                          y + 128.0f, kOne, kOne, kNameDepth, 0.5f);
            }

            const float line_y = step * 24.0f;
            call_game(kDrawSpriteAlpha, asset_at(kRankAssets, row), 32.0f, line_y + 128.0f, kOne, kOne, kNameDepth,
                      kOne);
            const float numbers_y = (line_y + offset_y) + 132.0f;
            call_game(kDrawSpriteGridDiv, static_cast<uint32_t>(points), 0u, -shift + 534.0f, numbers_y);
            call_game(kDrawSpriteGridDiv, static_cast<uint32_t>(difference), 1u, 592.0f - shift, numbers_y);

            if (row == byte_at(record + kCursor) && byte_at(record + kFrames) == 0) {
                // The cursor row: a blinking marker and two bars, the first as long as the shown columns.
                const float y = 24.0f * step + offset_y + 128.0f;
                call_game(kDrawSpriteAlpha, 19759u, mark_x, y, kOne, kOne, kDepth, pulse_alpha(ctx, 0));
                float alpha, width;
                if (byte_at(record + kTeams) < 10) {
                    alpha = pulse_alpha(ctx, 0);
                    width = static_cast<float>(byte_at(record + kTeams)) * 4.0f;
                } else {
                    alpha = pulse_alpha(ctx, 0);
                    width = 40.0f;
                }
                call_game(kDrawSpriteAlpha, 17864u, bar_x, 24.0f * step + offset_y + 128.0f, width, 3.0f, kBarDepth,
                          alpha);
                const float alpha2 = pulse_alpha(ctx, 0);
                call_game(kDrawSpriteAlpha, 17864u, tail_x, 24.0f * step + offset_y + 128.0f, 15.0f, 3.0f,
                          kBarDepth, alpha2);
            } else {
                draw(19757, mark_x, 24.0f * static_cast<float>(line) + offset_y + 128.0f, kDepth, kOne);
            }
        } else {
            draw(19757, mark_x, 24.0f * static_cast<float>(line) + offset_y + 128.0f, kDepth, kOne);
        }
        draw(19756, tail_x, 24.0f * static_cast<float>(line) + offset_y + 128.0f, kDepth, kOne);

        // The row's 10 shown head-to-head cells: the diagonal, blanks past the end, else the result's sprite.
        const float cells_y = 24.0f * static_cast<float>(line) + offset_y + 128.0f;
        for (int32_t column = 0;;) {
            uint32_t sprite;
            if (row == byte_at(record + kFirstColumn) + column) {
                sprite = row < byte_at(record + kTeams) ? 19771 : 19793;
            } else if (column + byte_at(record + kFirstColumn) >= byte_at(record + kTeams) ||
                       row >= byte_at(record + kTeams)) {
                sprite = 19755;
            } else {
                const int32_t opponent = byte_at(team_at(record, byte_at(record + kFirstColumn) + column));
                sprite = result_sprite(byte_at(cell_address(record, byte_at(team_at(record, row)), opponent) + 2));
            }
            draw(sprite, (32.0f * static_cast<float>(column) + column_x) + 160.0f, cells_y, kDepth, kOne);
            ++column;
            if (column >= 10) break;
            loop_back_edge(0x0C0828C8);
        }
    }

    if (byte_at(record + kFrames) == 0) {
        // Up / down move the cursor, left / right the columns, with auto-repeat.
        if (direction(ctx, pad_mask(pad, 0x10)) && byte_at(record + kCursor) > 0) {
            store<uint8_t>(record + kCursor, static_cast<uint8_t>(byte_at(record + kCursor) - 1));
            play(292);
        }
        if (direction(ctx, pad_mask(pad, 0x20)) && byte_at(record + kCursor) < byte_at(record + kTeams) - 1) {
            store<uint8_t>(record + kCursor, static_cast<uint8_t>(byte_at(record + kCursor) + 1));
            play(292);
        }
        if (direction(ctx, pad_mask(pad, 0x40)) && byte_at(record + kFirstColumn) > 0) {
            store<uint8_t>(record + kFirstColumn, static_cast<uint8_t>(byte_at(record + kFirstColumn) - 1));
            play(292);
        }
        if (direction(ctx, pad_mask(pad, 0x80)) && byte_at(record + kFirstColumn) < byte_at(record + kTeams) - 10) {
            store<uint8_t>(record + kFirstColumn, static_cast<uint8_t>(byte_at(record + kFirstColumn) + 1));
            play(292);
        }

        if (call_game<uint32_t>(kButton4Free, pad) != 0) {
            // Play the next match: choice 0 (3 unless the clock object's word +10 is 8).
            play_confirm();
            const bool flag = (load<uint32_t>(ctx + kPressed) & 4) == 0 || (load<uint32_t>(ctx + kHeld) & 1795) != 0;
            store<uint8_t>(record + kFlag14, flag ? 1 : 0);
            const bool eight = load<int16_t>(load<uint32_t>(ctx + kClockObject) + 10) == 8;
            store<uint8_t>(record + kChoice, eight ? 0 : 3);
            store<uint8_t>(record + kFrames, 1);
        } else if ((load<uint32_t>(ctx + kPressed) & pad_mask(pad, 0x400)) != 0) {
            play_confirm();
            store<uint8_t>(record + kChoice, 1);
            store<uint8_t>(record + kFrames, 1);
        } else if (load<uint8_t>(record + kState) == 0 && (load<uint32_t>(ctx + kPressed) & pad_mask(pad, 0x200)) != 0) {
            const uint32_t session = load<uint32_t>(kSessionRecordPointer);
            const int32_t index = load<int16_t>(session + kPairIndex);
            if (index < pairing_count(byte_at(load<uint32_t>(kSessionRecordPointer) + kTeams))) {
                play_confirm();
                store<uint8_t>(record + kChoice, 2);
                store<uint8_t>(record + kFrames, 1);
            }
        }
    } else if (byte_at(record + kChoice) != 0) {
        store<uint8_t>(record + kFrames, static_cast<uint8_t>(byte_at(record + kFrames) + 1));
    } else {
        // Choice 0: the next match's panel slides in (frames 1..10), then waits for the button.
        if (byte_at(record + kFrames) != 10)
            store<uint8_t>(record + kFrames, static_cast<uint8_t>(byte_at(record + kFrames) + 1));
        const uint32_t pair = record + kPairs + 2 * static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(record + kPairIndex)));
        call_game(kAssignMatchSides, record + kMarks + 2 * static_cast<uint32_t>(byte_at(pair)),
                  record + kMarks + 2 * static_cast<uint32_t>(byte_at(pair + 1)));
        const int32_t left = 10 - byte_at(record + kFrames);
        call_game(kDrawBorderedPanel, 17857u, 17858u, 4.0f, static_cast<float>(left * 32) + 88.0f, 96.0f, 464.0f,
                  296.0f, kPanelAlpha, kPanelDepth);
        call_game(kDrawSideRowsStyled, static_cast<uint32_t>((10 - byte_at(record + kFrames)) * 8 + 16), 25u, 37u, 2u);
        call_game(kDrawSpriteAlpha, 19752u, static_cast<float>((10 - byte_at(record + kFrames)) * 64) + 292.0f,
                  261.0f, kOne, kOne, kFadeDepth, kOne);
        call_game(kDrawSpriteAlpha, 19748u, static_cast<float>((10 - byte_at(record + kFrames)) * 64) + 252.0f,
                  128.0f, kOne, kOne, kCaptionDepth, kOne);
        if (byte_at(record + kFrames) == 10) {
            draw(19760, 552.0f, 416.0f, kButtonDepth, kOne);
            draw(19761, 576.0f, 416.0f, kButtonDepth, kOne);
            if (call_game<uint32_t>(kButton4Free, pad) != 0) {
                play_confirm();
                store<uint8_t>(record + kFrames, static_cast<uint8_t>(byte_at(record + kFrames) + 1));
            }
        }
    }

    if (byte_at(record + kFrames) < 20) return 0;
    switch (byte_at(record + kChoice)) {
    case 0: {
        if (load<uint8_t>(record + kState) != 0) return 1;
        // Start the match: both side slot records, the pair's two sides, and each listed player's byte +14 from the
        // teams' player bytes (side 0 / 1 exchanged by +12).
        const uint32_t pair = record + kPairs + 2 * static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(record + kPairIndex)));
        const int32_t second = byte_at(pair + 1);
        const int32_t first_team = byte_at(pair);
        call_game(kInitSlotRecord, 0u);
        call_game(kInitSlotRecord, 1u);
        store<uint8_t>(load<uint32_t>(ctx + kPadObject) + 11, 0);
        call_game(kSetUpSides, record + kMarks + 2 * static_cast<uint32_t>(first_team),
                  record + kMarks + 2 * static_cast<uint32_t>(second), record + kSwap,
                  static_cast<uint32_t>(byte_at(record + kFlag14)));
        call_game(kClearListedFlags);
        uint32_t first_bytes = record + kPlayerBytes + static_cast<uint32_t>(first_team * static_cast<int32_t>(kPlayerRow));
        uint32_t second_bytes = record + kPlayerBytes + static_cast<uint32_t>(second * static_cast<int32_t>(kPlayerRow));
        const uint32_t players = ctx + kPlayers;
        for (uint32_t player = 0; player < 10; ++player) {
            loop_back_edge(0x0C082E80);
            uint32_t first_player, second_player;
            if (load<uint8_t>(record + kSwap) != 0) {
                first_player = load<uint32_t>(players + 4 * (player + 11) + 4);
                second_player = load<uint32_t>(players + 4 * player + 4);
            } else {
                first_player = load<uint32_t>(players + 4 * player + 4);
                second_player = load<uint32_t>(players + 44 + 4 * player + 4);
            }
            store<uint8_t>(first_player + 14, load<uint8_t>(first_bytes++));
            store<uint8_t>(second_player + 14, load<uint8_t>(second_bytes++));
        }
        return 1;
    }
    case 1:
        store<uint8_t>(record + kState, 1);
        break;
    case 2:
        call_game(kReleaseAssetGroup, 44u);
        store<uint8_t>(record + kState, 2);
        break;
    default:
        call_game(kCueCommand12, 127u);
        return 1;
    }
    store<uint8_t>(record + kByte6, 0);
    store<uint8_t>(record + kFrames, 0);
    return 0;
}

}  // namespace

// hud_match_setup_screen: the state switch (see the top of the file). Returns 1 when the screen is done, 0 while it
// runs; state 1 returns what hud_draw_side_controller_rows does.
uint32_t match_setup_screen(uint32_t record, ContextPointer context) {
    int32_t state;
    {
        GuestFrame frame(24);   // r13, fr15..fr12, pr
        if (byte_at(record + kState) != 2) {
            call_game(kClearSpriteFlags);
            call_game(kPlacePanelCells, 4u);
        }
        state = byte_at(record + kState);
        if (state == 0 || state == 1) {
            // Fade in by the frame counter.
            if (byte_at(record + kFrames) > 0) {
                const float alpha = static_cast<float>(byte_at(record + kFrames)) / 18.0f;
                call_game(kDrawSpriteAlpha, 17856u, -8.0f, -8.0f, 82.0f, 62.0f,
                          state == 0 ? kFadeDepth : kFadeDepth1, alpha);
            }
        } else if (state == 2) {
            const uint32_t step = call_game<uint32_t>(kVmuEntryStep, 0u);
            if (step == 2) {
                call_game(kModeSettingRowDecode, load<uint32_t>(kModeRecordPointer));
            } else if (step == 4 || step == 3) {
                call_game(kResetMatchVars, 0u);
                store<uint8_t>(record + kState, 0);
                store<uint8_t>(record + kFrames, 0);
                const uint32_t group = load<uint8_t>(kGroupTable + load<uint8_t>(kGroupIndex));
                call_game(kReleaseAssetGroup, group);
                call_game(kPlayTrack, 32u);
                call_game(kAssetSlotUpdate, 44u);
            }
            return 0;
        } else {
            return 1;
        }
    }
    if (state == 0) return table_screen(record, context);
    return tail_call_game<uint32_t>(kDrawSideControllerRows, record);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C081DE8, hud_match_setup_screen, game::hud::match_setup_screen)
