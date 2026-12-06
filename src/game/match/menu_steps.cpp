// Steps of the match menu screens: the options page (cursor, fade in/out), the panel drawn over the menu by its
// sub-screens (fade and the phase it leads to), the main menu panel (two cursors, the entry picked by button 4) and
// the per-mode option pages (rows, turn order, title).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;    // hud_draw_unit_sprite(asset, x, y, z)
constexpr uint32_t kPlayEffect = 0x0C11603E;        // snd_play_se_command_2(effect)
constexpr uint32_t kPlayEffect3 = 0x0C116052;       // snd_play_se_command_3(effect)
constexpr uint32_t kCueCommand12 = 0x0C115F88;      // snd_cue_cmd_12(value)
constexpr uint32_t kButton2Free = 0x0C115842;       // input_button_2_free(port)
constexpr uint32_t kButton4Free = 0x0C1157E0;       // input_button_4_free(port)
constexpr uint32_t kCursorVertical = 0x0C10DDBA;    // menu_cursor_vertical_step(port, rows)
constexpr uint32_t kOptionsStep = 0x0C110218;       // menu_options_step(port)
constexpr uint32_t kDrawPanelCells = 0x0C10F5E4;    // hud_draw_panel_cells(cursor)
constexpr uint32_t kClearLayerFlag = 0x0C122C3C;    // sprite_layer_clear_flag0_all(layer)
constexpr uint32_t kPlaceFourCells = 0x0C0A5E44;    // hud_place_panel_four_cells()
constexpr uint32_t kDrawThreeEntry = 0x0C0A6CEC;    // menu_draw_three_entry_panel()
constexpr uint32_t kDrawTwoEntry = 0x0C0A6E3C;      // menu_draw_two_entry_panel()
constexpr uint32_t kDrawMain = 0x0C0A6A40;          // menu_draw_main()
constexpr uint32_t kReleaseAll = 0x0C0EC45C;        // asset_group_release_all(group)
constexpr uint32_t kSetPhase = 0x0C0A4A48;          // match_set_phase(phase)
constexpr uint32_t kInitStateBlock = 0x0C0ABC8A;    // match_init_state_block()
constexpr uint32_t kBeginSideTurn = 0x0C0ABD80;     // match_begin_side_turn(flag)

constexpr uint32_t kFadeMode = 0x0C29DD24;     // s8: 0 = live, 1 = fading out, 3 = sub-screen closing
constexpr uint32_t kFadeCount = 0x0C29DD20;    // the fade counter
constexpr uint32_t kCursor = 0x0C2DB4A0, kSecondCursor = 0x0C2DB4A1, kPanelRepeat = 0x0C2DB4B0;
constexpr uint32_t kOptionsRepeat = 0x0C345FA4;
constexpr uint32_t kSubScreen = 0x0C25B75C;    // s8: 0 main, 1 three entries, 2 two entries
constexpr uint32_t kVoiceDelay = 0x0C25B75D;   // u8 frames since the cursor moved
constexpr uint32_t kPhaseByte = 0x0C25B764;
constexpr uint32_t kVoiceTables = 0x0C192FF8;
constexpr uint32_t kTeamFlagA = 0x0C1A08A8, kTeamFlagB = 0x0C1A08A9;

constexpr uint32_t kCtxHeld = 60, kCtxPressed = 68, kCtxRepeat = 72, kCtxState = 52;
constexpr uint32_t kStateStep = 6, kStateChoice = 8, kStateTimer = 24;
constexpr uint32_t kPanelAsset = 17856;
constexpr int32_t kFadeFrames = 12;

uint32_t ctx_word(ContextPointer context, uint32_t offset) { return load<uint32_t>(context.address + offset); }
uint32_t match_state(ContextPointer context) { return ctx_word(context, kCtxState); }
void count_up_s16(uint32_t address) { store<int16_t>(address, static_cast<int16_t>(load<int16_t>(address) + 1)); }

}  // namespace

// match_menu_options_step: while 0C29DD24 is 0, runs the option page of pad 2 (auto-repeat counter 0C345FA4, cursor,
// row change; button 2 backs out) and starts the fade-out on a choice; while it is set, draws the fading panel for 12
// frames, then either finishes the page (fade 1: the match state's step 1, timer 2) or goes back to 0. Tail-jumps to
// hud_draw_panel_cells (cursor) unless the page finished.
void menu_options_step(ContextPointer context) {
    constexpr uint32_t kRepeatMask = 0x00F000F0;
    {
        GuestFrame frame(32);   // r8..r13, fr15 and pr
        if (load<int8_t>(kFadeMode) == 0) {
            if ((ctx_word(context, kCtxHeld) & kRepeatMask) != 0)
                store<int8_t>(kOptionsRepeat, static_cast<int8_t>(load<int8_t>(kOptionsRepeat) + 1));
            else
                store<uint8_t>(kOptionsRepeat, 0);
            if ((kRepeatMask & ctx_word(context, kCtxPressed)) != 0) store<uint8_t>(kOptionsRepeat, 0);
            const int32_t repeat = load<int8_t>(kOptionsRepeat);
            if (repeat > 8) store<uint8_t>(kOptionsRepeat, static_cast<uint8_t>(((repeat - 8) & 7) + 8));
            call_game(kCursorVertical, 2, 5);
            int32_t result = call_game<int32_t>(kOptionsStep, 2);
            if (call_game<uint32_t>(kButton2Free, 2) != 0) result = -1;
            if (result == 1) {
                call_game(kPlayEffect, 282);
                call_game(kPlayEffect, 283);
            } else if (result == -1) {
                call_game(kPlayEffect, 290);
            }
            if (result == 1 || result == -1) {
                store<uint8_t>(kFadeMode, 1);
                store<uint32_t>(kFadeCount, 0);
            }
        } else {
            const int8_t fade = load<int8_t>(kFadeMode);
            const float part = static_cast<float>(load<int32_t>(kFadeCount)) / 12.0f;
            const float alpha = fade == 1 ? part : 1.0f - part;
            call_game(kDrawSpriteAlpha, kPanelAsset, -1.0f, -1.0f, 80.0f, 60.0f, 0x1.003ee8p-9f, alpha);
            const int32_t count = load<int32_t>(kFadeCount) + 1;
            store<int32_t>(kFadeCount, count);
            if (count > kFadeFrames) {
                if (load<int8_t>(kFadeMode) == 1) {
                    call_game(kClearLayerFlag, 4);
                    store<int16_t>(match_state(context) + kStateStep, 1);
                    store<int32_t>(match_state(context) + kStateTimer, 2);
                    store<uint8_t>(kCursor, 0);
                    store<uint32_t>(kPanelRepeat, 0);
                    store<uint8_t>(kFadeMode, 0);
                    store<uint32_t>(kFadeCount, 2);
                    return;
                }
                store<uint8_t>(kFadeMode, 0);
            }
        }
    }
    tail_call_game(kDrawPanelCells, static_cast<int32_t>(load<int8_t>(kCursor)));
}

// match_menu_draw_step: the panel a menu sub-screen draws over the menu. Fades in with the match state's timer
// (+24) squared, or out over 12 frames once 0C29DD24 is 3; after 13 frames picks the next phase by the state's
// choice (+8): 10 releases group 25 and goes to phase 9 with cue 12 (127), 9 releases group 25 and goes to phase 8,
// 0..6 go to phase 10, any other closes the sub-screen (0C29DD24 = 3) or, once closed, starts phase 1 at step 6.
void menu_draw_step(ContextPointer context) {
    uint32_t tail = 0;
    int32_t tailArgument = 0;
    {
        const SavedMacl savedMacl;
        GuestFrame frame(24);   // r13, fr15, fr14, pr, macl and one local word
        store<uint32_t>(frame[0], match_state(context));
        const uint32_t timer = load<uint32_t>(match_state(context) + kStateTimer);
        const float squared = static_cast<float>(static_cast<int32_t>(multiply_32(timer, timer)));
        float alpha = squared / 144.0f / 2.0f + 0.5f;
        if (load<int8_t>(kFadeMode) == 3) {
            call_game(kPlaceFourCells);
            const float part = static_cast<float>(load<int32_t>(match_state(context) + kStateTimer)) / 12.0f;
            alpha = -part + 1.0f;
        } else {
            const int8_t screen = load<int8_t>(kSubScreen);
            if (screen == 1)
                call_game(kDrawThreeEntry);
            else if (screen == 2)
                call_game(kDrawTwoEntry);
            call_game(kDrawMain);
        }
        call_game(kDrawSpriteAlpha, kPanelAsset, -1.0f, -1.0f, 81.0f, 61.0f, 0x1.00e6aep-9f, alpha);
        const uint32_t state = match_state(context);
        const int32_t count = load<int32_t>(state + kStateTimer) + 1;
        store<int32_t>(state + kStateTimer, count);
        if (!(count - 1 > kFadeFrames)) return;
        const int16_t choice = load<int16_t>(match_state(context) + kStateChoice);
        if (choice == 10) {
            call_game(kReleaseAll, 25);
            call_game(kSetPhase, 9);
            tail = kCueCommand12;
            tailArgument = 127;
        } else if (choice == 9) {
            call_game(kReleaseAll, 25);
            tail = kSetPhase;
            tailArgument = 8;
        } else if (choice >= 0 && choice <= 6) {
            tail = kSetPhase;
            tailArgument = 10;
        } else {
            if (load<int8_t>(kFadeMode) == 0) {
                store<uint8_t>(kFadeMode, 3);
                store<uint32_t>(match_state(context) + kStateTimer, 0);
            } else {
                call_game(kSetPhase, 1);
                store<int16_t>(match_state(context) + kStateStep, 6);
                store<uint8_t>(kPhaseByte, 6);
                store<int32_t>(match_state(context) + kStateTimer, 1439);
            }
            tail = kPlaceFourCells;
        }
    }
    if (tail == kPlaceFourCells)
        tail_call_game(kPlaceFourCells);
    else
        tail_call_game(tail, tailArgument);
}

// match_menu_panel_step: the main menu panel (sub-screen 0C25B75C 0: six entries on cursor 0C2DB4A0; 1 / 2: three or
// two entries on cursor 0C2DB4A1). Plays the entry's voice 32 frames after the cursor last moved, moves the cursor
// on pad 2 with wrap and auto-repeat (counter 0C2DB4B0), and on button 4 records the choice in the match state's +8
// (entries 2/3 open sub-screen 1/2; 0, 1, 4 and the sub-screen entries start the match turn). Button 2 leaves a
// sub-screen. Draws the panel and the button hints and, after 10800 idle frames, moves on with choice 11.
void menu_panel_step(ContextPointer context) {
    constexpr uint32_t kRepeatMask = 0x00300030, kUpMask = 0x00100010, kDownMask = 0x00200020;
    constexpr uint32_t kTurnBlockers = 1795, kTurnButton = 4;
    constexpr uint8_t kVoiceAt = 32, kVoiceLimit = 64;
    constexpr int32_t kIdleFrames = 10800;
    GuestFrame frame(40);   // r8..r13, fr15, fr14, pr and one local word (the row count, later a flag byte)
    const uint32_t count = frame[0];
    if (load<uint8_t>(kVoiceDelay) < kVoiceLimit)
        store<int8_t>(kVoiceDelay, static_cast<int8_t>(load<int8_t>(kVoiceDelay) + 1));
    if (load<uint8_t>(kVoiceDelay) == kVoiceAt) {
        const uint32_t table = kVoiceTables + 4 * signed_index(load<int8_t>(kSubScreen));
        const int8_t entry = load<int8_t>(kSubScreen) == 0 ? load<int8_t>(kCursor) : load<int8_t>(kSecondCursor);
        call_game(kPlayEffect3, load<uint32_t>(load<uint32_t>(table) + 4 * signed_index(entry)));
    }
    int32_t cursor;
    if (load<int8_t>(kSubScreen) == 0) {
        store<uint32_t>(count, 6);
        cursor = load<int8_t>(kCursor);
    } else {
        cursor = load<int8_t>(kSecondCursor);
        if (load<int8_t>(kSubScreen) == 1) {
            store<uint32_t>(count, 3);
            call_game(kDrawThreeEntry);
        } else {
            store<uint32_t>(count, 2);
            call_game(kDrawTwoEntry);
        }
    }
    if ((ctx_word(context, kCtxHeld) & kRepeatMask) != 0) store<uint32_t>(kPanelRepeat, load<uint32_t>(kPanelRepeat) + 1);
    if ((kRepeatMask & ctx_word(context, kCtxRepeat)) != 0) store<uint32_t>(kPanelRepeat, 0);
    if (load<uint32_t>(kPanelRepeat) > 16) store<uint32_t>(kPanelRepeat, (load<uint32_t>(kPanelRepeat) & 15) + 8);
    const auto pressed = [&](uint32_t mask) { return (ctx_word(context, kCtxPressed) & mask) != 0; };
    const auto repeating = [&](uint32_t mask) {
        return (mask & ctx_word(context, kCtxHeld)) != 0 && load<uint32_t>(kPanelRepeat) == 15;
    };
    const auto moved = [&]() {
        store<uint8_t>(kVoiceDelay, 0);
        call_game(kPlayEffect, 292);
    };
    // Up: step back, or wrap to the last row on a fresh press.
    if (cursor > 0 && (pressed(kUpMask) || repeating(kUpMask))) {
        --cursor;
        moved();
    } else if (pressed(kUpMask)) {
        cursor = load<int32_t>(count) - 1;
        moved();
    }
    // Down: step on, or wrap to the first row on a fresh press.
    if (cursor < load<int32_t>(count) - 1 && (pressed(kDownMask) || repeating(kDownMask))) {
        ++cursor;
        moved();
    } else if (pressed(kDownMask)) {
        cursor = 0;
        moved();
    }
    if (load<int8_t>(kSubScreen) == 0)
        store<uint8_t>(kCursor, static_cast<uint8_t>(cursor));
    else
        store<uint8_t>(kSecondCursor, static_cast<uint8_t>(cursor));

    const auto choose = [&](int16_t choice) { store<int16_t>(match_state(context) + kStateChoice, choice); };
    if (call_game<uint32_t>(kButton4Free, 2) != 0) {
        store<uint8_t>(count, 0);
        bool flagged = false;   // the steps that end by setting the flag byte and counting up the step
        if (load<int8_t>(kSubScreen) == 0) {
            switch (cursor) {
            case 2:
            case 3:
                store<uint8_t>(kSubScreen, cursor == 2 ? 1 : 2);
                store<uint8_t>(kVoiceDelay, 0);
                store<uint32_t>(kFadeCount, 0);
                call_game(kPlayEffect, 289);
                break;
            case 0:
            case 1:
                choose(static_cast<int16_t>(cursor));
                flagged = true;
                break;
            case 4:
            case 5:
                if (cursor == 4) {
                    choose(9);
                    store<uint8_t>(count, 1);
                } else {
                    choose(10);
                    call_game(kPlayEffect, 285);
                    call_game(kPlayEffect, 286);
                }
                count_up_s16(match_state(context) + kStateStep);
                store<uint32_t>(match_state(context) + kStateTimer, 0);
                break;
            default:
                break;
            }
        } else {
            if (load<int8_t>(kSubScreen) == 1) {
                if (cursor == 0)
                    choose(2);
                else if (cursor == 1)
                    choose(3);
                else if (cursor == 2)
                    choose(4);
            } else if (cursor == 0) {
                choose(5);
            } else {
                choose(6);
                if (load<int8_t>(kTeamFlagA) == 1) store<uint8_t>(kTeamFlagB, 0);
                if (load<int8_t>(kTeamFlagB) == 1) store<uint8_t>(kTeamFlagA, 0);
            }
            flagged = true;
        }
        if (flagged) {
            store<uint8_t>(count, 1);
            count_up_s16(match_state(context) + kStateStep);
        }
        if (load<int8_t>(count) == 1) {
            const bool turnButton =
                (ctx_word(context, kCtxPressed) & kTurnButton) != 0 && (ctx_word(context, kCtxHeld) & kTurnBlockers) == 0;
            call_game(kInitStateBlock);
            call_game(kBeginSideTurn, turnButton ? 0 : 1);
            call_game(kPlayEffect, 286);
            call_game(kPlayEffect, 285);
            store<uint32_t>(kFadeCount, 0);
        }
    } else if (load<int8_t>(kSubScreen) != 0 && call_game<uint32_t>(kButton2Free, 2) != 0) {
        store<uint8_t>(kSecondCursor, 0);
        store<uint8_t>(kSubScreen, 0);
        call_game(kPlayEffect, 290);
        store<uint32_t>(kFadeCount, 0);
    } else if (load<int32_t>(kFadeCount) < 256) {
        store<int32_t>(kFadeCount, load<int32_t>(kFadeCount) + 1);
    }

    call_game(kDrawMain);
    call_game(kDrawSpriteAlpha, kPanelAsset, -1.0f, -1.0f, 81.0f, 61.0f, 0x1.04d55p-9f, 0.5f);
    constexpr float kHintY = 424.0f, kHintDepth = 0x1.0385c4p-9f;
    if (load<int8_t>(kSubScreen) == 0) {
        call_game(kDrawUnitSprite, 21117, 512.0f, kHintY, kHintDepth);
        call_game(kDrawUnitSprite, 21119, 536.0f, kHintY, kHintDepth);
    } else {
        call_game(kDrawUnitSprite, 21117, 432.0f, kHintY, kHintDepth);
        call_game(kDrawUnitSprite, 21119, 456.0f, kHintY, kHintDepth);
        call_game(kDrawUnitSprite, 21118, 496.0f, kHintY, kHintDepth);
        call_game(kDrawUnitSprite, 21120, 520.0f, kHintY, kHintDepth);
    }
    const int32_t idle = load<int32_t>(match_state(context) + kStateTimer) + 1;
    store<int32_t>(match_state(context) + kStateTimer, idle);
    if (idle > kIdleFrames) {
        choose(11);
        store<uint32_t>(match_state(context) + kStateTimer, 0);
        store<uint8_t>(kFadeMode, 0);
        count_up_s16(match_state(context) + kStateStep);
    }
}

// match_menu_cursor_step: an option page of the match menu. The page (match state's choice +8: 6, else choice mod 7)
// picks the row count (0C1A027C), the row list (0C1A02A8) and the title sprite (0C1A026E). Runs the cursor and the row
// change on the pad port (2 for choices 5 and 6, else the options record's s8 +10, whose pad gets the bordered panel
// unless it is -2 or the pad word is 000F06FE / 2047). A choice (1; on page 5 also button 8 or 0x80000, which pick the
// turn order in 0C1A08F0) starts the match turn and phase 3; button 2 (-1) goes back to step 7 of the state; else
// draws the rows, the panel, the button hints and the title centred at y 32 (pages 5 and 6 add sprite 21069).
void menu_cursor_step(ContextPointer context) {
    constexpr uint32_t kPadPortGet = 0x0C1233B4;     // pad_port_get(port)
    constexpr uint32_t kBorderedPanel = 0x0C114058;  // hud_draw_bordered_unit_panel()
    constexpr uint32_t kRowChange = 0x0C10FA20;      // menu_option_row_change(port, row)
    constexpr uint32_t kRowsDraw = 0x0C10E144;       // hud_options_rows_draw(row); reads the port in r13
    constexpr uint32_t kRowCounts = 0x0C1A027C, kRowLists = 0x0C1A02A8, kTitles = 0x0C1A026E;
    constexpr uint32_t kOptionsRepeat2 = 0x0C345FA4, kPageCount = 0x0C1A08EC, kTurnOrder = 0x0C1A08F0;
    constexpr uint32_t kTeamRecord = 0x0C2DB3D8;
    constexpr uint32_t kGlyphs = 0x0C1A2A98, kGlyphBytes = 6, kGlyphWidth = 4, kGlyphIdMask = 0xFFFFBFFFu;
    constexpr uint32_t kCtxOptions = 12, kStateMode = 4;
    constexpr uint32_t kBlankPad = 0x000F06FE, kBlankPad2 = 2047;
    constexpr int32_t kSharedPort = 2, kNoPort = -2;
    constexpr float kHintY = 424.0f, kHintDepth = 0x1.0385c4p-9f, kTitleY = 32.0f, kCell = 8.0f;
    const SavedMacl savedMacl;
    const SavedCalleeSavedFloats savedFloats;
    GuestFrame frame(60);   // r8..r13, fr12..fr15, pr, macl and three local words
    // The original keeps its values in r8..r13 and fr12..fr15 across its calls; the callees save those registers on
    // the stack, where the values stay after they return. They are mirrored here at each call.
    Sh4Ctx& cpu = g_cpu;
    const LentRegister keep8(8, kCursor), keep9(9, cpu.r[9]), keep10(10, 2), keep11(11, cpu.r[11]), keep12(12, 0),
        keep13(13, cpu.r[13]);
    const auto choice = [&]() { return load<int16_t>(match_state(context) + kStateChoice); };
    const auto shared_page = [&]() { return choice() == 5 || choice() == 6; };
    int32_t port;
    if (shared_page()) {
        port = kSharedPort;
        cpu.r[13] = static_cast<uint32_t>(port);
    } else {
        port = load<int8_t>(ctx_word(context, kCtxOptions) + 10);
        cpu.r[13] = static_cast<uint32_t>(port);
        const uint32_t pad = call_game<uint32_t>(kPadPortGet, port);
        if (port != kNoPort) {
            const uint32_t word = load<uint32_t>(pad);
            if (word != kBlankPad && word != kBlankPad2) call_game(kBorderedPanel);
        }
    }
    const int32_t page = choice() == 6 ? 6 : game_mod(choice(), 7);
    store<int32_t>(frame[4], page);
    const uint32_t rows = load<uint8_t>(kRowCounts + static_cast<uint32_t>(page));
    const uint32_t portBits = static_cast<uint32_t>(port + 1);
    store<uint32_t>(frame[0], portBits);
    const auto repeat_mask = [&]() {
        const uint32_t low = multiply_32(load<uint32_t>(frame[0]) & 1, 240);
        return low | multiply_32(load<uint32_t>(frame[0]) & 2, 0x00780000);
    };
    if ((repeat_mask() & ctx_word(context, kCtxHeld)) != 0)
        store<int8_t>(kOptionsRepeat2, static_cast<int8_t>(load<int8_t>(kOptionsRepeat2) + 1));
    else
        store<uint8_t>(kOptionsRepeat2, 0);
    if ((repeat_mask() & ctx_word(context, kCtxPressed)) != 0) store<uint8_t>(kOptionsRepeat2, 0);
    const int32_t repeat = load<int8_t>(kOptionsRepeat2);
    if (repeat > 8) store<uint8_t>(kOptionsRepeat2, static_cast<uint8_t>(((repeat - 8) & 7) + 8));
    cpu.r[11] = 1;
    call_game(kCursorVertical, port, rows);
    store<uint32_t>(kPageCount, load<uint32_t>(kPageCount) + 1);
    const uint32_t list = load<uint32_t>(kRowLists + 4 * static_cast<uint32_t>(load<int32_t>(frame[4])));
    const int32_t row = load<int8_t>(static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(kCursor))) + list);
    store<int32_t>(frame[8], row);
    int32_t result = call_game<int32_t>(kRowChange, port, row);
    cpu.r[9] = static_cast<uint32_t>(result);
    if (call_game<uint32_t>(kButton2Free, port) != 0) result = -1;
    if (choice() == 5) {
        if ((ctx_word(context, kCtxPressed) & 8) != 0) {
            result = 1;
            store<uint8_t>(kTurnOrder, 0);
        }
        if ((ctx_word(context, kCtxPressed) & 0x00080000) != 0) {
            store<uint8_t>(kTurnOrder, 1);
            result = 1;
        }
    } else {
        const uint32_t bits = load<uint32_t>(frame[0]);
        const uint32_t mask = ((bits & 2) << 18) | ((bits & 1) << 3);
        if ((mask & ctx_word(context, kCtxPressed)) != 0) result = 1;
    }

    cpu.r[9] = static_cast<uint32_t>(result);
    if (result == 1) {
        if (shared_page()) {
            const bool firstSide = load<int8_t>(kTeamFlagA) == 0;   // read before the state block is reset
            cpu.r[13] = kBeginSideTurn;
            call_game(kInitStateBlock);
            if (firstSide) {
                call_game(kBeginSideTurn, 0);
                if (load<int8_t>(kTeamFlagB) == 1 && choice() == 5)
                    store<int16_t>(match_state(context) + kStateChoice, 7);
            } else if (load<int8_t>(kTeamFlagB) == 0) {
                call_game(kBeginSideTurn, 1);
                if (choice() == 5) store<int16_t>(match_state(context) + kStateChoice, 7);
            } else {
                call_game(kBeginSideTurn, static_cast<int32_t>(load<int8_t>(kTurnOrder) & 1));
                if (choice() == 5) store<int16_t>(match_state(context) + kStateChoice, 8);
            }
        }
        call_game(kPlayEffect, 282);
        call_game(kPlayEffect, 283);
        call_game(kClearLayerFlag, 4);
        call_game(kSetPhase, 3);
        call_game(kReleaseAll, 25);
        store<uint8_t>(kCursor, 0);
        store<uint32_t>(kPanelRepeat, 0);
        if (choice() == 1) store<int8_t>(load<uint32_t>(kTeamRecord) + 14, load<int8_t>(kSecondCursor));
        return;
    }
    if (result == -1) {
        store<int16_t>(match_state(context) + kStateMode, 7);
        store<int16_t>(match_state(context) + kStateStep, 0);
        store<int32_t>(match_state(context) + kStateTimer, 2);
        call_game(kClearLayerFlag, 4);
        call_game(kPlayEffect, 290);
        store<uint32_t>(kPanelRepeat, 0);
        return;
    }

    call_game(kRowsDraw, load<int32_t>(frame[8]));   // reads the port in r13
    cpu.fr.f[15] = -1.0f;
    call_game(kDrawSpriteAlpha, 17862, -1.0f, -1.0f, 81.0f, 61.0f, 0x1.057d14p-9f, 0x1.666666p-1f);
    cpu.r[11] = kDrawUnitSprite;
    cpu.fr.f[14] = kHintY;
    cpu.fr.f[15] = kHintDepth;
    call_game(kDrawUnitSprite, 21118, 496.0f, kHintY, kHintDepth);
    call_game(kDrawUnitSprite, 21120, 520.0f, kHintY, kHintDepth);
    if (load<int32_t>(frame[8]) == 0) {
        call_game(kDrawUnitSprite, 21117, 432.0f, kHintY, kHintDepth);
        call_game(kDrawUnitSprite, 21119, 456.0f, kHintY, kHintDepth);
    }
    // The title: sprite ids index 6-byte glyph records (bit 14 masked off) whose byte +4 is the width in 8-pixel
    // cells; each sprite advances the pen by its width plus one cell.
    const int32_t title = load<int16_t>(kTitles + 2 * static_cast<uint32_t>(load<int32_t>(frame[4])));
    const auto glyph = [&](int32_t sprite) {
        return kGlyphs + kGlyphBytes * (static_cast<uint32_t>(static_cast<uint16_t>(sprite)) & kGlyphIdMask);
    };
    const auto width = [&](uint32_t address) { return static_cast<int32_t>(load<uint8_t>(address + kGlyphWidth)); };
    const auto centred = [&](int32_t span) {
        return static_cast<float>(40 - span / 2) * kCell;
    };
    cpu.r[13] = static_cast<uint32_t>(title);
    cpu.r[9] = kGlyphIdMask;
    cpu.fr.f[12] = kTitleY;
    cpu.fr.f[13] = kCell;
    float x;
    int32_t sprite = title;
    if (shared_page()) {
        const uint32_t entry = glyph(title);
        store<uint32_t>(frame[4], entry);
        const int32_t span = width(entry) + static_cast<int32_t>(load<uint8_t>(kGlyphs + 28114)) +
                             width(kGlyphs + 28098) + 2;
        x = centred(span);
        cpu.fr.f[14] = x;
        call_game(kDrawUnitSprite, title, x, kTitleY, kHintDepth);
        x = kCell * static_cast<float>(width(load<uint32_t>(frame[4])) + 1) + x;
        sprite = 21069;
        cpu.r[13] = static_cast<uint32_t>(sprite);
    } else {
        x = centred(width(glyph(title)) + width(kGlyphs + 28098) + 1);
    }
    cpu.fr.f[14] = x;
    call_game(kDrawUnitSprite, sprite, x, kTitleY, kHintDepth);
    cpu.r[13] = glyph(sprite) - kGlyphs;   // the record offset, 6 * (sprite & ~0x4000)
    x = kCell * static_cast<float>(width(glyph(sprite)) + 1) + x;
    cpu.fr.f[14] = x;
    call_game(kDrawUnitSprite, 21067, x, kTitleY, kHintDepth);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C110668, match_menu_cursor_step, game::match::menu_cursor_step)
VS2_GAME_FUNCTION(0x0C0A7110, match_menu_panel_step, game::match::menu_panel_step)
VS2_GAME_FUNCTION(0x0C11050E, match_menu_options_step, game::match::menu_options_step)
VS2_GAME_FUNCTION(0x0C0A74D0, match_menu_draw_step, game::match::menu_draw_step)
