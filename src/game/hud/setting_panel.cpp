// A three-level setting with an on/off switch, kept in the HUD asset block at
// 0C2D8198: the level (0..2) at +0x11A, a frame counter at +0x11B and the
// switch as bit 0x80 of the flags at +0x118 (bit 0x40 of the flags selects
// whether the pad edits the switch or the level). Which game option it is
// has not been established; the sprite frames are the game's.
//
// The pad masks are those of the controller (+0x44 pressed this frame, +0x3C
// held), each player's buttons shifted left by 16 bits per player index.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "hud/records.h"
#include "match/match_record.h"
#include "libc/runtime.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kPanel = 0x0C2D8198;
constexpr uint32_t kFlags = kPanel + 0x118;          // u16
constexpr uint32_t kLevel = kPanel + 0x11A;          // u8, 0..2
constexpr uint32_t kCounter = kPanel + 0x11B;        // u8, frames shown
constexpr uint16_t kEditSwitch = 0x40, kSwitchOn = 0x80;
constexpr uint32_t kMaxLevel = 2;

constexpr uint32_t kPressedButtons = 0x44, kHeldButtons = 0x3C;    // controller words
constexpr uint32_t kButtonOn = 0x80, kButtonOff = 0x40;            // per-player bits
constexpr uint32_t kButtonDown = 0x10, kButtonUp = 0x20;
constexpr uint32_t kHeldA = 0x400, kHeldB = 0x200;
constexpr uint32_t kPlayerShift = 16;

constexpr uint32_t kPlaySoundEffect = 0x0C11603E;    // snd_play_se_a(effect)
constexpr uint32_t kSoundLevel = 292, kSoundSwitch = 293;

// Match states (s16 at +0x08 of the match state) in which the level skips 1.
bool skips_middle_level(int16_t state) { return !(state == 0 || state == 5 || state == 7 || state == 6 || state == 8); }

// Drawing.
constexpr uint32_t kGetLayerScale = 0x0C122638;      // sprite_layer_get_scale(layer)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;    // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;     // hud_draw_unit_sprite(asset, x, y, z)
constexpr uint32_t kLayout = 0x0C1A2A98;             // 6 bytes per frame: +4 width - 1, +5 height - 1
constexpr uint32_t kLayoutEntrySize = 6;
constexpr uint32_t kFrameIndexMask = 0xBFFF;
constexpr uint32_t kShowAfter = 8;

constexpr uint32_t kFrameTitle = 17869, kFrameTitleLevel0 = 17879;
constexpr uint32_t kFrameLevel1Left = 17885, kFrameLevel1Right = 17886;
constexpr uint32_t kFrameLeft = 17872, kFrameRight = 17873;
constexpr uint32_t kFrameSwitch = 17871, kFrameSwitchLevel2 = 17884;

constexpr float kTop = 176.0f;
constexpr float kDepthScale = 0x1.999998p-1f;        // 0.8 as the game stores it (0x3F4CCCCC)
constexpr float kTitleX = 280.0f, kLeftX = 256.0f, kArrowsY = 208.0f, kSwitchX = 288.0f;
constexpr float kLayoutUnit = 8.0f;

uint32_t layout_entry(uint32_t frame) {
    return kLayout + kLayoutEntrySize * (static_cast<uint16_t>(frame) & kFrameIndexMask);
}

float layer_depth() { return call_game<float>(kGetLayerScale, 0u) * kDepthScale; }

}  // namespace

// hud_setting_panel_input: pad handling for `player`. In switch mode the on/off buttons
// set or clear the switch; otherwise down/up step the level within 0..2
// (skipping level 1 outside match states 0 and 5..8). Each change plays a
// sound. Returns 0 while both held buttons are down, else 1.
int32_t setting_panel_input(ContextPointer context, uint32_t player) {
    // Saved r10..r13 and pr.
    GuestFrame frame(20);
    const uint32_t shift = player << 4;
    const auto pressed = [&](uint32_t button) {
        return (load<uint32_t>(context.address + kPressedButtons) & logical_shift(button, shift)) != 0;
    };
    const auto state = [&] { return HudMatchState(match::MatchContext(context).match_state()).setting_state(); };

    if ((load<uint16_t>(kFlags) & kEditSwitch) != 0) {
        if (pressed(kButtonOn) && (load<uint16_t>(kFlags) & kSwitchOn) != 0) {
            store<int16_t>(kFlags, static_cast<int16_t>(load<int16_t>(kFlags) & 0xFF7F));
            call_game(kPlaySoundEffect, kSoundSwitch);
        }
        if (pressed(kButtonOff) && (load<uint16_t>(kFlags) & kSwitchOn) == 0) {
            store<int16_t>(kFlags, static_cast<int16_t>(load<int16_t>(kFlags) | kSwitchOn));
            call_game(kPlaySoundEffect, kSoundSwitch);
        }
    } else {
        if (pressed(kButtonDown) && static_cast<int32_t>(load<uint8_t>(kLevel)) > 0) {
            store<int8_t>(kLevel, static_cast<int8_t>(load<int8_t>(kLevel) - 1));
            if (skips_middle_level(state()) && load<uint8_t>(kLevel) == 1) {
                store<int8_t>(kLevel, static_cast<int8_t>(load<int8_t>(kLevel) - 1));
            }
            call_game(kPlaySoundEffect, kSoundLevel);
        }
        if (pressed(kButtonUp) && !(load<uint8_t>(kLevel) >= kMaxLevel)) {
            store<int8_t>(kLevel, static_cast<int8_t>(load<int8_t>(kLevel) + 1));
            if (skips_middle_level(state()) && load<uint8_t>(kLevel) == 1) {
                store<int8_t>(kLevel, static_cast<int8_t>(load<int8_t>(kLevel) + 1));
            }
            call_game(kPlaySoundEffect, kSoundLevel);
        }
    }

    const uint32_t held = load<uint32_t>(context.address + kHeldButtons);
    if ((held & logical_shift(kHeldA, shift)) != 0 && (held & logical_shift(kHeldB, shift)) != 0) {
        return 0;
    }
    return 1;
}

// hud_setting_panel_draw: once the panel has been up for more than 8 frames, draws its
// title (a variant at level 0), then - in match states 0 and 5..8 - the two
// arrows of the level row, and finally the switch (a variant at level 2),
// each row below the previous one by its layout height.
void setting_panel_draw(ContextPointer context) {
    if (!(static_cast<int32_t>(load<uint8_t>(kCounter)) > static_cast<int32_t>(kShowAfter))) return;
    uint32_t switchFrame;
    float y = kTop, switchDepth;
    {
        // Saved r10..r13, fr12..fr15, pr and a local.
        GuestFrame frame(40);
        const uint32_t title = load<int8_t>(kLevel) == 0 ? kFrameTitleLevel0 : kFrameTitle;
        call_game(kDrawSpriteAlpha, title, kTitleX, y, 1.0f, 1.0f, layer_depth(), 1.0f);
        const float titleHeight = static_cast<float>(static_cast<int32_t>(LayoutEntry(layout_entry(title)).height() + 1));
        const int16_t state = HudMatchState(match::MatchContext(context).match_state()).setting_state();
        y = kLayoutUnit * titleHeight + y;

        if (!skips_middle_level(state)) {
            uint32_t left, right;
            if (load<uint8_t>(kLevel) == 1) {
                right = kFrameLevel1Right;
                left = kFrameLevel1Left;
            } else {
                left = kFrameLeft;
                right = kFrameRight;
            }
            call_game(kDrawUnitSprite, right, kLeftX, kArrowsY, layer_depth());
            const float depth = layer_depth();
            const uint32_t entry = layout_entry(right);
            const float width = static_cast<float>(static_cast<int32_t>(LayoutEntry(entry).width() + 1));
            call_game(kDrawUnitSprite, left, kLayoutUnit * width + kLeftX, kArrowsY, depth);
            const float height = static_cast<float>(static_cast<int32_t>(LayoutEntry(entry).height() + 1));
            y = kLayoutUnit * height + y;
        }
        switchFrame = load<uint8_t>(kLevel) == kMaxLevel ? kFrameSwitchLevel2 : kFrameSwitch;
        switchDepth = layer_depth();    // read before the frame is popped; only the draw is a tail call
    }
    tail_call_game(kDrawSpriteAlpha, switchFrame, kSwitchX, y, 1.0f, 1.0f, switchDepth, 1.0f);
}

// hud_draw_setting_row_entry: draws one entry of the setting panel's rows at (x, y): a
// marker chosen by `column` and `row` from the 2 x 2 table at 0C16D8E2,
// shifted right by the column's offset (0C16D8F4: 8 or 16 units), then the
// row's label (table 0C16D8EA) and, one label height below it, the label's
// second line (two entries further). The three tables are copied to locals
// first, as the original does, and read from there. The first argument is
// not used.
void draw_setting_row_entry(uint32_t /*unused*/, uint32_t column, uint32_t row, float x, float y, float z) {
    constexpr uint32_t kMarkerFrames = 0x0C16D8E2;     // s16[2][2]
    constexpr uint32_t kLabelFrames = 0x0C16D8EA;      // s16[4]: first lines, then second lines
    constexpr uint32_t kColumnOffsets = 0x0C16D8F4;    // float[2]
    constexpr uint32_t kTableBytes = 8;
    constexpr uint32_t kOffsetsLocal = 16, kLabelsLocal = 24, kMarkersLocal = 32;
    constexpr uint32_t kSecondLine = 4;                // bytes from a first line to its second line

    // fr12..fr15, pr and 40 bytes of locals.
    GuestFrame frame(60);
    for (uint32_t i = 0; i < kTableBytes; ++i) {
        store<uint8_t>(frame[kMarkersLocal] + i, load<uint8_t>(kMarkerFrames + i));
        store<uint8_t>(frame[kLabelsLocal] + i, load<uint8_t>(kLabelFrames + i));
        store<uint8_t>(frame[kOffsetsLocal] + i, load<uint8_t>(kColumnOffsets + i));
    }
    const auto frame_at = [](uint32_t address) { return static_cast<uint32_t>(load<int16_t>(address)); };

    const uint32_t marker = frame_at(frame[kMarkersLocal] + 4 * column + 2 * row);
    call_game(kDrawSpriteAlpha, marker, load<float>(frame[kOffsetsLocal] + 4 * column) + x, y, 1.0f, 1.0f, z, 1.0f);
    const uint32_t label = frame[kLabelsLocal] + 2 * row;
    call_game(kDrawSpriteAlpha, frame_at(label), x, y, 1.0f, 1.0f, z, 1.0f);
    const uint32_t labelLayout = layout_entry(load<uint16_t>(label));
    const float labelHeight = static_cast<float>(static_cast<int32_t>(LayoutEntry(labelLayout).height()));
    call_game(kDrawSpriteAlpha, frame_at(label + kSecondLine), x, kLayoutUnit * labelHeight + y, 1.0f, 1.0f, z, 1.0f);
}

// The original reaches the panel's rows (the code at 0C1132BC) by a jump
// after popping its frame; that code is no function of its own in the
// recompiled game, so it is written out here. At `y` it draws a second
// bordered panel, then two row entries: with the switch on (flag 0x80) the
// second row of column 0 and the first of column 1, otherwise the first row
// of column 0 and the second of column 1.
namespace {
void draw_setting_panel_rows(float y) {
    constexpr uint32_t kFramePanel = 17857, kFramePanelEdge = 17868;
    constexpr uint32_t kDrawBorderedPanel = 0x0C0ED2E0;
    constexpr uint32_t kDrawRowEntry = 0x0C0ECC18;         // hud_draw_setting_row_entry(unused, column, row, x, y, z)
    constexpr float kPanelDepth = 0x1.bd70a2p-1f;          // 0.87 (0x3F5EB851)
    constexpr float kBorder = 0x1.999998p+0f;              // 1.6 (0x3FCCCCCC)
    constexpr float kPanelX = 224.0f, kPanelYOffset = 8.0f, kPanelWidth = 192.0f, kPanelHeight = 48.0f;
    constexpr float kAlpha = 0.9f, kEntriesYOffset = 16.0f, kColumn0X = 240.0f, kColumn1X = 344.0f;

    // Saved r12, r13, fr12..fr15, pr and a local.
    GuestFrame frame(28);
    const float panelDepth = call_game<float>(kGetLayerScale, 0u) * kPanelDepth;
    call_game(kDrawBorderedPanel, kFramePanel, kFramePanelEdge, kBorder, kPanelX, y + kPanelYOffset, kPanelWidth,
              kPanelHeight, kAlpha, panelDepth);
    const float entriesY = y + kEntriesYOffset;
    const uint32_t firstRow = (load<uint16_t>(kFlags) & kSwitchOn) != 0 ? 1 : 0;
    call_game(kDrawRowEntry, 0u, 0u, firstRow, kColumn0X, entriesY, layer_depth());
    call_game(kDrawRowEntry, 0u, 1u, 1 - firstRow, kColumn1X, entriesY, layer_depth());
}
}  // namespace

// hud_draw_setting_panel_frame: the frame of the setting panel, drawn every frame while it is
// up. A backdrop fades in with the square of the frame counter (alpha
// counter^2 / 64 * 0.9, at most 0.9); after 8 frames the bordered panel
// follows, 6 rows high in switch mode (flags 0x30), 19 in match states 0 and
// 5..8 and 18 minus the layout byte at 0C1A4D6B otherwise. In switch mode a
// cursor is centred on the row; with flag 0x02 or 0x04 the row's two arrows
// are drawn first and the cursor placed after them. A footer follows, and
// with flag 0x40 the panel's rows are drawn below it (a tail call).
void draw_setting_panel_frame(ContextPointer context) {
    constexpr uint32_t kFrameBackdrop = 17859, kFramePanel = 17857, kFramePanelEdge = 17868;
    constexpr uint32_t kFrameArrowOn = 17877, kFrameArrowOff = 17878, kFrameArrowRight = 17882;
    constexpr uint32_t kFrameCursor = 17883, kFrameFooter = 17880;
    constexpr uint32_t kDrawBorderedPanel = 0x0C0ED2E0;    // hud_draw_bordered_panel (see sprite_frames.cpp)
    constexpr uint32_t kSwitchModeFlags = 0x30, kRowFlags = 0x36, kArrowOnFlag = 0x02, kRowsFlag = 0x40;
    constexpr uint32_t kRowLayout = kLayout + 8994;        // layout entry of the row (frame 1499)
    constexpr uint32_t kArrowLeftWidth = kLayout + 8992;   // u8
    constexpr uint32_t kRowsAdjust = 0x0C1A4D6B;           // u8
    constexpr float kMaxAlpha = 0.9f, kFadeDivisor = 64.0f, kCursorDepth = 0x1.b33332p-1f;    // 0.85 (0x3F599999)
    constexpr float kBorder = 0x1.999998p+0f;              // 1.6 (0x3FCCCCCC)
    constexpr float kPanelX = 224.0f, kPanelY = 128.0f, kPanelWidth = 192.0f;
    constexpr float kPanelDepth = 0x1.bf0202p-10f;         // 0x3ADF8101
    constexpr float kArrowsY = 0x1.199998p+7f;             // 140.8 (0x430CCCCC)
    constexpr float kArrowsDepth = 0x1.b4bb58p-10f;        // 0x3ADA5DAC
    constexpr float kSwitchRows = 6.0f, kStateRows = 19.0f, kDefaultRows = 18.0f;
    constexpr float kCursorY = 136.0f, kFooterX = 232.0f, kFooterY = 160.0f, kFooterWidth = 22.0f;
    constexpr int32_t kRowWidthUnits = 80, kArrowsWidthUnits = 40;

    bool drawRows;
    float rowsY;
    {
        // Saved r10..r13, fr12..fr15, pr, MACL and 8 bytes of locals; MACL is
        // popped before the tail call.
        const SavedMacl savedMacl;
        GuestFrame frame(48);
        const uint32_t counter = load<uint8_t>(kCounter);
        const float counterSquared = static_cast<float>(static_cast<int32_t>(multiply_32(counter, counter)));
        float alpha = counterSquared / kFadeDivisor * kMaxAlpha;
        if (alpha > kMaxAlpha) alpha = kMaxAlpha;
        const float backdropDepth = call_game<float>(kGetLayerScale, 0u) * kMaxAlpha;
        call_game(kDrawSpriteAlpha, kFrameBackdrop, -1.0f, 0.0f, 82.0f, 62.0f, backdropDepth, alpha);
        if (!(static_cast<int32_t>(load<uint8_t>(kCounter)) > static_cast<int32_t>(kShowAfter))) return;

        float rows;
        if ((load<uint16_t>(kFlags) & kSwitchModeFlags) != 0) {
            rows = kSwitchRows;
        } else if (!skips_middle_level(HudMatchState(match::MatchContext(context).match_state()).setting_state())) {
            rows = kStateRows;
        } else {
            rows = -static_cast<float>(static_cast<int32_t>(load<uint8_t>(kRowsAdjust))) + kDefaultRows;
        }
        const float height = rows * kLayoutUnit;
        call_game(kDrawBorderedPanel, kFramePanel, kFramePanelEdge, kBorder, kPanelX, kPanelY, kPanelWidth, height,
                  kMaxAlpha, kPanelDepth);
        rowsY = kPanelY + height;

        float cursorX = 0.0f;
        bool drawCursor = true;
        if ((load<uint16_t>(kFlags) & kSwitchModeFlags) != 0) {
            const int32_t width = LayoutEntry(kRowLayout).width();
            cursorX = static_cast<float>((kRowWidthUnits - width) / 2) * kLayoutUnit;
        } else if ((load<uint16_t>(kFlags) & kRowFlags) != 0) {
            const uint32_t arrow = (load<uint16_t>(kFlags) & kArrowOnFlag) != 0 ? kFrameArrowOn : kFrameArrowOff;
            const uint32_t entry = layout_entry(arrow);
            const int32_t total = LayoutEntry(entry).width() + load<uint8_t>(kArrowLeftWidth) +
                                  LayoutEntry(kRowLayout).width() + 1;
            float x = kLayoutUnit * static_cast<float>(kArrowsWidthUnits - total / 2) + -kLayoutUnit;
            call_game(kDrawUnitSprite, arrow, x, kArrowsY, kArrowsDepth);
            x = kLayoutUnit * static_cast<float>(static_cast<int32_t>(LayoutEntry(entry).width())) + x;
            call_game(kDrawUnitSprite, kFrameArrowRight, x, kArrowsY, kArrowsDepth);
            cursorX = kLayoutUnit * static_cast<float>(static_cast<int32_t>(LayoutEntry(entry).width() + 1)) + x;
        } else {
            drawCursor = false;
        }
        if (drawCursor) {
            const float cursorDepth = call_game<float>(kGetLayerScale, 0u) * kCursorDepth;
            call_game(kDrawSpriteAlpha, kFrameCursor, cursorX, kCursorY, 1.0f, 1.0f, cursorDepth, 1.0f);
        }
        call_game(kDrawSpriteAlpha, kFrameFooter, kFooterX, kFooterY, kFooterWidth, 1.0f, layer_depth(), 1.0f);
        drawRows = (load<uint16_t>(kFlags) & kRowsFlag) != 0;
    }
    if (drawRows) draw_setting_panel_rows(rowsY);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C11368C, hud_setting_panel_input, game::hud::setting_panel_input)
VS2_GAME_FUNCTION(0x0C1137E4, hud_setting_panel_draw, game::hud::setting_panel_draw)
VS2_GAME_FUNCTION(0x0C1133CC, hud_draw_setting_panel_frame, game::hud::draw_setting_panel_frame)
VS2_GAME_FUNCTION(0x0C0ECC18, hud_draw_setting_row_entry, game::hud::draw_setting_row_entry)
