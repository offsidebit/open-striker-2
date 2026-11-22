// The main menu's picture: the backdrop, the frame sprites and the five
// entries of the vertical menu whose cursor is the s8 at 0C2DB4A0
// (menu_cursor.cpp moves it).
//
// Each entry is one or two sprites (an s16 pair per entry, 0xFFFF for none),
// from one table for the selected entry and another for the others, centred
// on the 80-column (8-pixel) grid with the widths of the sprite layout table.
// The selected entry pulses: its opacity follows the match state's frame
// count over a 60-frame period.
//
// The selection step moves the cursor with up/down on either pad (with
// auto-repeat and wrap-around), speaks the entry's name once it has been
// highlighted for 32 frames, and takes button 4 as confirm and button 2 as
// back. Either answer starts a fade: a full-screen quad drawn over the menu
// with its opacity rising by 1/8 per frame (counted in 0C29DD20); after ten
// frames the confirmed entry's action runs, or the menu is left. While the
// memory-card request 0C345FA6 is pending, its flow runs instead and, once done,
// the match state goes to mode 7.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match_record.h"
#include "pad.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kCursor = 0x0C2DB4A0;            // s8: the selected entry
constexpr uint32_t kSelectedSprites = 0x0C19302C;   // two s16 sprites per entry
constexpr uint32_t kPlainSprites = 0x0C193018;      // two s16 sprites per entry
constexpr uint32_t kLayoutTable = 0x0C1A2A98;       // 6 bytes per sprite: +4 width in grid columns
constexpr uint32_t kLayoutEntrySize = 6;
constexpr uint32_t kLayoutIndexMask = 0xBFFF;       // the sprite number without its 0x4000 flag
constexpr uint32_t kNoSprite = 0xFFFF;

constexpr uint32_t kPlacePanelCells = 0x0C0ECB9C;   // hud_place_panel_cells(layer)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(sprite, x, y, sx, sy, z, alpha)
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;    // hud_draw_unit_sprite(sprite, x, y, z)
constexpr uint32_t kDrawCorners = 0x0C0CC788;       // hud_table_draw_corners(kind)
constexpr uint32_t kDrawSpriteScaled = 0x0C0ED124;  // hud_draw_sprite_scaled(sprite, x, y, z, alpha)
// hud_draw_bordered_panel(centre, edge, border, x, y, width, height, alpha, z)
constexpr uint32_t kDrawBorderedPanel = 0x0C0ED2E0;

constexpr int32_t kGridColumns = 80;
constexpr float kColumnWidth = 8.0f;
constexpr float kMenuDepth = 0x1.0385c4p-9f;        // 0.00198
constexpr float kBackdropDepth = 0x1.04d55p-9f;     // 0.00199

uint32_t layout_width(uint32_t sprite) {
    return load<uint8_t>(kLayoutTable + kLayoutEntrySize * (sprite & kLayoutIndexMask) + 4);
}

// x of a run `columns` wide centred on the grid (halved towards zero, as the
// original's signed division).
float centred_x(int32_t columns) { return static_cast<float>(columns / 2) * kColumnWidth; }

}  // namespace

// menu_main_draw: draws the main menu.
void draw_main_menu(ContextPointer context) {
    constexpr uint32_t kPanelLayer = 4;
    constexpr uint32_t kBackdrop = 17858, kBanner = 21014, kTitle = 20062;
    constexpr uint32_t kCornerSprites[] = {20111, 20112, 20113, 20114};
    constexpr float kCornerX[] = {496.0f, 520.0f, 432.0f, 456.0f};
    constexpr float kCornerY = 424.0f, kTitleY = 24.0f;
    constexpr float kFirstEntryY = 112.0f, kEntrySpacing = 48.0f;
    constexpr int32_t kEntries = 5;
    constexpr float kOpacity = 0x1.999998p-1f;      // 0.8
    constexpr int32_t kPulsePeriod = 60, kPulseMiddle = 30;
    constexpr float kPulseRange = 50.0f, kPulseFloor = 0x1.999998p-2f;    // 0.4
    constexpr uint32_t kStateFrames = 0x2C;

    // Saved r8, r10..r13, fr12..fr15, pr and a local.
    GuestFrame frame(44);
    call_game(kPlacePanelCells, kPanelLayer);
    call_game(kDrawSpriteAlpha, kBackdrop, -1.0f, -1.0f, 81.0f, 61.0f, kBackdropDepth, 0x1.999998p-3f);   // 0.2
    call_game(kDrawUnitSprite, kBanner, 40.0f, 416.0f, kMenuDepth);
    call_game(kDrawCorners, 0);
    for (uint32_t i = 0; i < 4; ++i) call_game(kDrawUnitSprite, kCornerSprites[i], kCornerX[i], kCornerY, kMenuDepth);
    call_game(kDrawUnitSprite, kTitle, centred_x(kGridColumns - static_cast<int32_t>(layout_width(kTitle))), kTitleY,
              kMenuDepth);

    float y = kFirstEntryY;
    for (int32_t entry = 0; entry < kEntries; ++entry, y += kEntrySpacing) {
        float opacity = kOpacity;
        uint32_t pair;
        if (load<int8_t>(kCursor) == entry) {
            pair = kSelectedSprites + 4 * static_cast<uint32_t>(entry);
            const int32_t frames = load<int32_t>(MatchContext(context).match_state() + kStateFrames);
            const float phase = static_cast<float>(game_mod(frames, kPulsePeriod) - kPulseMiddle);
            opacity = opacity * (std::fabs(phase) / kPulseRange + kPulseFloor);
        } else {
            pair = kPlainSprites + 4 * static_cast<uint32_t>(entry);
        }
        const int32_t first = load<int16_t>(pair);
        const int32_t second = load<int16_t>(pair + 2);
        const uint32_t firstSprite = static_cast<uint32_t>(first) & 0xFFFF;
        const uint32_t secondSprite = static_cast<uint32_t>(second) & 0xFFFF;

        if (firstSprite == kNoSprite) {
            if (secondSprite == kNoSprite) continue;
            const float x = centred_x(kGridColumns - static_cast<int32_t>(layout_width(secondSprite)));
            store<float>(frame[0], x);
            call_game(kDrawSpriteScaled, second, x, y, kMenuDepth, opacity);
        } else if (secondSprite == kNoSprite) {
            const float x = centred_x(kGridColumns - static_cast<int32_t>(layout_width(firstSprite)));
            call_game(kDrawSpriteScaled, first, x, y, kMenuDepth, opacity);
        } else {
            // Both sprites side by side, one column apart.
            const int32_t width = static_cast<int32_t>(layout_width(firstSprite) + layout_width(secondSprite));
            const float x = centred_x(kGridColumns - 1 - width);
            store<float>(frame[0], x);
            call_game(kDrawSpriteScaled, first, x, y, kMenuDepth, opacity);
            const float secondX =
                kColumnWidth * static_cast<float>(static_cast<int32_t>(layout_width(firstSprite) + 1)) + x;
            store<float>(frame[0], secondX);
            call_game(kDrawSpriteScaled, second, secondX, y, kMenuDepth, opacity);
        }
    }
}

namespace {

// The selection step's state.
constexpr uint32_t kSecondCursor = 0x0C2DB4A1;      // s8: the menu's second cursor byte
constexpr uint32_t kHoldTimer = 0x0C2DB4B0;       // u32: frames up/down has been held
constexpr uint32_t kChoice = 0x0C29DD24;            // u8: one of the MenuChoice values
constexpr uint32_t kFadeFrame = 0x0C29DD20;         // s32: frames of the fade drawn so far
constexpr uint32_t kHighlightFrames = 0x0C25B75D;   // u8: frames on the current entry, up to 64
constexpr uint32_t kPendingRequest = 0x0C345FA6;    // u8: a memory-card request is outstanding
constexpr uint32_t kEntryVoices = 0x0C193004;       // u32 per entry: sound spoken for the entry
constexpr uint32_t kLoadBuffer = 0x0C2D8268;        // word passed to the asset loader
constexpr uint32_t kPortFlags = 0x0C1A076C;         // two bytes, cleared with the ports' saved blocks

enum MenuChoice : int8_t { kChoosing = 0, kConfirmed = 1, kLeaving = 2 };

// Controller (the context) button masks, both pads in each word (pad 1 sixteen bits up).
constexpr uint32_t kRepeatReset = 0x48;             // u32: up/down here restarts the auto-repeat
                                                    // (probably released this frame)
constexpr uint32_t kUp = 0x00100010, kDown = 0x00200020, kUpOrDown = 0x00300030;

// Match state fields.
constexpr uint32_t kSubstate = 0x06;                // s16
constexpr uint32_t kStateWord8 = 0x08;              // s16
constexpr uint32_t kSubstateTimer = 0x18;           // s32

constexpr uint32_t kMemoryCardFlowStep = 0x0C11E920;   // vmu_flow_phase_step(phase): non-zero once done
constexpr uint32_t kSetPhase = 0x0C0A4A48;          // match_set_phase(mode)
constexpr uint32_t kAssetSlotUpdate = 0x0C0EC33C;   // asset_slot_update(group)
constexpr uint32_t kPlaySoundA = 0x0C11603E;        // snd_play_se_command_2(effect)
constexpr uint32_t kPlaySoundB = 0x0C116052;        // snd_play_se_command_3(effect)
constexpr uint32_t kSoundCue = 0x0C115F88;          // snd_cue_cmd_12(value)
constexpr uint32_t kButton2Free = 0x0C115842;       // input_button_2_free(pad)
constexpr uint32_t kButton4Free = 0x0C1157E0;       // input_button_4_free(pad)
constexpr uint32_t kAssetLoad = 0x0C122F6C;         // asset_load(asset, buffer)
constexpr uint32_t kClearLayerFlag = 0x0C122C3C;    // sprite_layer_clear_flag0_all(layer)
constexpr uint32_t kCopyPortBlock = 0x0C110D84;     // sub_0c110d84(port): copies the port's saved bytes
constexpr uint32_t kReleaseGroup = 0x0C0EC45C;      // asset_group_release_all(group)
constexpr uint32_t kDrawMainMenu = 0x0C0A79D8;      // menu_main_draw()

constexpr int8_t kLastEntry = 4;
constexpr uint32_t kEitherPad = 2;
constexpr uint32_t kMoveSound = 292, kBackSound = 290, kConfirmSound = 289;
constexpr uint32_t kCueValue = 127;

// How the selection step leaves: a plain return or one of its tail calls.
enum class SelectExit { kReturn, kUpdateAssets, kBackCue, kDrawMenu };

void move_cursor(int32_t entry) {
    store<int8_t>(kCursor, static_cast<int8_t>(entry));
    store<uint8_t>(kHighlightFrames, 0);
    call_game(kPlaySoundA, kMoveSound);
}

// Cursor movement and the two answer buttons, while nothing is chosen yet.
void browse(ContextPointer context) {
    constexpr uint8_t kHighlightCap = 64, kSpeakAfter = 32;
    constexpr uint32_t kRepeatLimit = 16, kRepeatRestart = 8, kRepeatStep = 15;
    const auto pressed = [&context](uint32_t mask) {
        return (load<uint32_t>(context.address + kPressedButtons) & mask) != 0;
    };
    const auto held = [&context](uint32_t mask) {
        return (load<uint32_t>(context.address + kHeldButtons) & mask) != 0;
    };
    // A fresh press moves at once; holding moves each time the timer comes round to 15.
    const auto stepping = [&](uint32_t mask) {
        if (pressed(mask)) return true;
        return held(mask) && load<uint32_t>(kHoldTimer) == kRepeatStep;
    };

    if (!(load<uint8_t>(kHighlightFrames) >= kHighlightCap)) {
        store<uint8_t>(kHighlightFrames, static_cast<uint8_t>(load<uint8_t>(kHighlightFrames) + 1));
    }
    if (load<uint8_t>(kHighlightFrames) == kSpeakAfter) {
        const int32_t entry = load<int8_t>(kCursor);
        call_game(kPlaySoundB, load<uint32_t>(kEntryVoices + 4 * static_cast<uint32_t>(entry)));
    }

    // Auto-repeat: counts while up or down is held, then cycles 9..16.
    if (held(kUpOrDown)) store<uint32_t>(kHoldTimer, load<uint32_t>(kHoldTimer) + 1);
    if ((load<uint32_t>(context.address + kRepeatReset) & kUpOrDown) != 0) store<uint32_t>(kHoldTimer, 0);
    if (load<uint32_t>(kHoldTimer) > kRepeatLimit) {
        store<uint32_t>(kHoldTimer, (load<uint32_t>(kHoldTimer) & 0xF) + kRepeatRestart);
    }

    // Up, then down (seeing the cursor after up); a fresh press at either end wraps.
    if (load<int8_t>(kCursor) > 0 && stepping(kUp)) {
        move_cursor(load<int8_t>(kCursor) - 1);
    } else if (pressed(kUp)) {
        move_cursor(kLastEntry);
    }
    if (!(load<int8_t>(kCursor) >= kLastEntry) && stepping(kDown)) {
        move_cursor(load<int8_t>(kCursor) + 1);
    } else if (pressed(kDown)) {
        move_cursor(0);
    }

    // Both buttons are tested; confirm wins when both are pressed.
    if (call_game<int32_t>(kButton2Free, kEitherPad) != 0) {
        store<int8_t>(kChoice, kLeaving);
        call_game(kPlaySoundA, kBackSound);
        call_game(kSoundCue, kCueValue);
    }
    if (call_game<int32_t>(kButton4Free, kEitherPad) != 0) {
        store<int8_t>(kChoice, kConfirmed);
        call_game(kPlaySoundA, kConfirmSound);
    }
}

// The fade after an answer: the quad over the menu, its opacity frames / 8.
void draw_fade() {
    constexpr uint32_t kQuadSprite = 17856;
    constexpr float kQuadOrigin = -1.0f, kQuadWidth = 81.0f, kQuadHeight = 61.0f;
    constexpr float kQuadDepth = 0x1.003EE8p-9f;    // 0.001955 as the game stores it (0x3B001F74)
    constexpr float kFadeFrames = 8.0f;
    constexpr int8_t kCueingEntry = 3;               // entry 3's fade sends the sound cue every frame
    const float opacity = static_cast<float>(load<int32_t>(kFadeFrame)) / kFadeFrames;
    call_game(kDrawSpriteAlpha, kQuadSprite, kQuadOrigin, kQuadOrigin, kQuadWidth, kQuadHeight, kQuadDepth, opacity);
    if (load<int8_t>(kCursor) == kCueingEntry) call_game(kSoundCue, kCueValue);
    store<int32_t>(kFadeFrame, load<int32_t>(kFadeFrame) + 1);
}

// The confirmed entry's action.
void run_entry(ContextPointer context) {
    constexpr uint32_t kEntry0Asset = 602, kEntry0Layer = 4;
    constexpr int16_t kEntry0Substate = 3, kEntry1Substate = 4, kEntry2Substate = 5;
    constexpr int8_t kEntry1Cursor = 2;
    constexpr uint32_t kEntry2Cue = 240;
    constexpr uint32_t kEntry3Mode = 12, kEntry3Group = 12;
    const auto state = [&context] { return MatchContext(context).match_state(); };
    switch (load<int8_t>(kCursor)) {
        case 0:
            store<int16_t>(state() + kSubstate, kEntry0Substate);
            store<int8_t>(kCursor, 0);
            store<uint32_t>(kHoldTimer, 0);
            call_game(kAssetLoad, kEntry0Asset, load<uint32_t>(kLoadBuffer));
            call_game(kClearLayerFlag, kEntry0Layer);
            break;
        case 1:
            store<int16_t>(state() + kSubstate, kEntry1Substate);
            store<uint32_t>(kHoldTimer, 0);
            store<int8_t>(kCursor, kEntry1Cursor);
            store<int8_t>(kSecondCursor, kEntry1Cursor);
            store<uint8_t>(kPortFlags, 0);
            store<uint8_t>(kPortFlags + 1, 0);
            call_game(kCopyPortBlock, 0u);
            call_game(kCopyPortBlock, 1u);
            break;
        case 2:
            store<int16_t>(state() + kSubstate, kEntry2Substate);
            store<int8_t>(kCursor, 0);
            store<uint32_t>(kHoldTimer, 0);
            call_game(kSoundCue, kEntry2Cue);
            break;
        case 3:
            call_game(kSetPhase, kEntry3Mode);
            call_game(kReleaseGroup, kEntry3Group);
            store<int8_t>(kCursor, 0);
            store<uint32_t>(kHoldTimer, 0);
            break;
        default:    // entry 4 (and any other value): raise the memory-card request
            store<uint8_t>(kPendingRequest, 1);
            break;
    }
}

SelectExit select_step(ContextPointer context) {
    constexpr uint32_t kRequestPhase = 0, kNextMode = 7;
    constexpr int16_t kNextStateWord8 = 10;
    constexpr int32_t kFadeLength = 9;               // the answer acts once more frames than this are drawn
    constexpr uint32_t kMenuGroup = 12;
    if (load<int8_t>(kPendingRequest) != 0) {
        if (call_game<uint32_t>(kMemoryCardFlowStep, kRequestPhase) == 0) return SelectExit::kReturn;
        call_game(kSetPhase, kNextMode);
        store<int16_t>(MatchContext(context).match_state() + kStateWord8, kNextStateWord8);
        store<uint32_t>(MatchContext(context).match_state() + kSubstateTimer, 0);
        return SelectExit::kUpdateAssets;
    }

    if (load<int8_t>(kChoice) == kChoosing) {
        browse(context);
    } else {
        draw_fade();
    }
    if (!(load<int32_t>(kFadeFrame) > kFadeLength)) return SelectExit::kDrawMenu;

    if (load<int8_t>(kChoice) != kConfirmed) {
        // Back: leave through the memory-card request.
        store<int8_t>(kChoice, kChoosing);
        store<int32_t>(kFadeFrame, 0);
        store<uint8_t>(kPendingRequest, 1);
        call_game(kReleaseGroup, kMenuGroup);
        return SelectExit::kBackCue;
    }
    run_entry(context);
    store<uint8_t>(kHighlightFrames, 0);
    store<int32_t>(kFadeFrame, 0);
    store<int8_t>(kChoice, kLeaving);
    return SelectExit::kReturn;
}

}  // namespace

// menu_main_select_step: one frame of the main menu (see the top of the file).
void main_menu_select_step(ContextPointer context) {
    constexpr uint32_t kNextAssetGroup = 25;
    SelectExit exit;
    {
        // Saved r8..r13, fr15 and pr.
        GuestFrame frame(32);
        exit = select_step(context);
    }
    switch (exit) {
        case SelectExit::kReturn: return;
        case SelectExit::kUpdateAssets: tail_call_game(kAssetSlotUpdate, kNextAssetGroup); return;
        case SelectExit::kBackCue: tail_call_game(kSoundCue, kCueValue); return;
        case SelectExit::kDrawMenu: tail_call_game(kDrawMainMenu); return;
    }
}

// The two panels drawn over the menu by its sub-screens (sub_0c0a7110, sub_0c0a74d0): both use the menu's second
// cursor byte, a bordered panel of sprites 17857 (centre) and 17863 (edges) at opacity 0.95, and the main menu's
// pulse for the selected entry, scaled by 0.85.
namespace {

constexpr uint32_t kPanelCentre = 17857, kPanelEdge = 17863;
constexpr float kPanelBorder = 4.0f;
constexpr float kPanelOpacity = 0x1.e66666p-1f;     // 0.95
constexpr float kEntryDepth = 0x1.02ddfcp-9f;       // 0.001975 (0x3B016EFE)
constexpr float kEntryOpacity = 0x1.b33332p-1f;     // 0.85 as the game stores it (0x3F599999)
constexpr float kEntrySpacing = 32.0f;

// The opacity of entry `entry`: 0.85, pulsing like the main menu's (|frames % 60 - 30| / 50 + 0.4 times as much)
// while the second cursor is on it.
float entry_opacity(ContextPointer context) {
    constexpr int32_t kPulsePeriod = 60, kPulseMiddle = 30;
    constexpr float kPulseRange = 50.0f, kPulseFloor = 0x1.999998p-2f;    // 0.4
    constexpr uint32_t kStateFrames = 0x2C;
    const int32_t frames = load<int32_t>(MatchContext(context).match_state() + kStateFrames);
    const float phase = static_cast<float>(game_mod(frames, kPulsePeriod) - kPulseMiddle);
    return kEntryOpacity * (std::fabs(phase) / kPulseRange + kPulseFloor);
}

}  // namespace

// menu_draw_three_entry_panel: a panel of three entries, one sprite each (0C192FBE for the selected one, 0C192FB8
// otherwise, s16 per entry), centred on the grid 32 units apart from y = 260. The panel is as wide as the layout width
// of sprite 4688 plus two columns, centred one column further left, at y = 252 and 112 high.
void draw_three_entry_panel(ContextPointer context) {
    constexpr uint32_t kPanelSizeSprite = 4688;     // its layout width sizes the panel
    constexpr uint32_t kSelectedSprites = 0x0C192FBE, kPlainSprites = 0x0C192FB8;
    constexpr float kPanelY = 252.0f, kPanelHeight = 112.0f, kFirstEntryY = 260.0f;
    constexpr int32_t kEntries = 3;
    // Saved r8..r13, fr12..fr15 and pr.
    GuestFrame frame(44);
    const int32_t panelColumns = static_cast<int32_t>(layout_width(kPanelSizeSprite));
    const float panelX = static_cast<float>((kGridColumns - panelColumns) / 2 - 1) * kColumnWidth;
    const float panelWidth = static_cast<float>(panelColumns + 2) * kColumnWidth;
    call_game(kDrawBorderedPanel, kPanelCentre, kPanelEdge, kPanelBorder, panelX, kPanelY, panelWidth, kPanelHeight,
              kPanelOpacity, kMenuDepth);
    float y = kFirstEntryY;
    for (int32_t entry = 0; entry < kEntries; ++entry, y += kEntrySpacing) {
        const bool selected = load<int8_t>(kSecondCursor) == entry;
        const float opacity = selected ? entry_opacity(context) : kEntryOpacity;
        const uint32_t sprites = selected ? kSelectedSprites : kPlainSprites;
        const int32_t sprite = load<int16_t>(sprites + 2 * static_cast<uint32_t>(entry));
        const float x = centred_x(kGridColumns - static_cast<int32_t>(layout_width(static_cast<uint32_t>(sprite))));
        call_game(kDrawSpriteScaled, sprite, x, y, kEntryDepth, opacity);
    }
}

// menu_draw_two_entry_panel: a panel of two entries, each a sprite (0C192FC8 for the selected one, 0C192FC4 otherwise,
// s16 per entry) followed one column after its layout width by sprite 21056 (selected) or 21045, from y = 296, 32 units
// apart. The panel is 176 x 80 at y = 288; its x and the entries' x are centred by the layout widths of sprites 4672
// and 4679 plus one column (the entries 16 units in).
void draw_two_entry_panel(ContextPointer context) {
    constexpr uint32_t kFirstSizeSprite = 4672, kSecondSizeSprite = 4679;
    constexpr uint32_t kSelectedSprites = 0x0C192FC8, kPlainSprites = 0x0C192FC4;
    constexpr int32_t kSelectedTail = 21056, kPlainTail = 21045;
    constexpr int32_t kCentreColumn = 38;
    constexpr float kPanelY = 288.0f, kPanelWidth = 176.0f, kPanelHeight = 80.0f, kFirstEntryY = 296.0f;
    constexpr float kEntryIndent = 16.0f;
    constexpr int32_t kEntries = 2;
    // Saved r8..r13, fr12..fr15, pr and a local (the base opacity).
    GuestFrame frame(48);
    const int32_t columns = static_cast<int32_t>(layout_width(kFirstSizeSprite) + layout_width(kSecondSizeSprite)) + 1;
    const float panelX = static_cast<float>(kCentreColumn - columns / 2) * kColumnWidth;
    call_game(kDrawBorderedPanel, kPanelCentre, kPanelEdge, kPanelBorder, panelX, kPanelY, kPanelWidth, kPanelHeight,
              kPanelOpacity, kMenuDepth);
    const float x = panelX + kEntryIndent;
    float y = kFirstEntryY;
    for (int32_t entry = 0; entry < kEntries; ++entry, y += kEntrySpacing) {
        const bool selected = load<int8_t>(kSecondCursor) == entry;
        const int32_t tail = selected ? kSelectedTail : kPlainTail;
        const uint32_t sprites = selected ? kSelectedSprites : kPlainSprites;
        const int32_t sprite = load<int16_t>(sprites + 2 * static_cast<uint32_t>(entry));
        const float opacity = selected ? entry_opacity(context) : kEntryOpacity;
        call_game(kDrawSpriteScaled, sprite, x, y, kEntryDepth, opacity);
        const int32_t width = static_cast<int32_t>(layout_width(static_cast<uint32_t>(sprite)) + 1);
        call_game(kDrawSpriteScaled, tail, kColumnWidth * static_cast<float>(width) + x, y, kEntryDepth, opacity);
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0A79D8, menu_main_draw, game::match::draw_main_menu)
VS2_GAME_FUNCTION(0x0C0A7C64, menu_main_select_step, game::match::main_menu_select_step)
VS2_GAME_FUNCTION(0x0C0A6CEC, menu_draw_three_entry_panel, game::match::draw_three_entry_panel)
VS2_GAME_FUNCTION(0x0C0A6E3C, menu_draw_two_entry_panel, game::match::draw_two_entry_panel)
