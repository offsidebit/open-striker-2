// The bordered stat panel screen (hud_draw_bordered_stat_panel, 0C08BB5A): one frame of a short animation driven by
// the counter at panel +10 (the panel's frame number). The eight stat rows slide in during the first 160 frames,
// the panel then waits for the button at 360, the border and the setting rows are shown at 371 when the panel's marks
// are not all in place, and the closing sprite counts down from 361 to 382, after which the panel advances its stage
// byte (+12) and the function returns 1.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::hud {
namespace {

constexpr float float_from_bits(uint32_t bits) { return __builtin_bit_cast(float, bits); }

constexpr uint32_t kClearFlagsAll = 0x0C122CC0;       // sprite_layer_clear_flags_all()
constexpr uint32_t kPlaceCells = 0x0C0ECB9C;          // hud_place_panel_cells(layer)
constexpr uint32_t kUnitSprite = 0x0C0ED110;          // hud_draw_unit_sprite(asset, x, y, z)
constexpr uint32_t kSpriteAlpha = 0x0C0ECE54;         // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)
constexpr uint32_t kSideControllerClass = 0x0C085CD8;
constexpr uint32_t kThreeStatPanel = 0x0C08B850;      // hud_draw_three_stat_panel(panel, row, offset)
constexpr uint32_t kMarksDiffer = 0x0C08BFA4;         // hud_stat_panel_offset_check(panel)
constexpr uint32_t kBorderedPanel = 0x0C0ED2E0;       // hud_draw_bordered_panel(asset, x, y, w, h, ..)
constexpr uint32_t kSettingRow = 0x0C0ECC18;          // hud_draw_setting_row_entry(a, b, c, x, y, z)
constexpr uint32_t kButton4Free = 0x0C1157E0;         // input_button_4_free(side)
constexpr uint32_t kPlaySound = 0x0C11603E;           // snd_play_se_command_2(effect)
constexpr uint32_t kStatusPointer = 0x0C2DA628;       // word: address of the current screen's status record

// Panel record fields.
constexpr uint32_t kFrameNumber = 10, kStage = 12, kRowPhase = 14;
constexpr uint32_t kControllerMask = 68;              // context +68: held-button bits, four per side

constexpr int32_t kRowCount = 8, kRowStagger = 20, kRowMax = 160;
constexpr int32_t kWaitFrame = 360, kPanelFrame = 371, kLastFrame = 382, kClosingStart = 361;
constexpr uint32_t kSoundA = 286, kSoundB = 285, kSoundRow = 287;
constexpr uint32_t kBorderAsset = 17857;
constexpr uint32_t kClosingSprite = 17856;

constexpr float kZIntro = float_from_bits(0x3B026AA8), kZWait = float_from_bits(0x3B01C2E2);
constexpr float kZPanel = float_from_bits(0x3B011B1C), kZIcons = float_from_bits(0x3B00C739);
constexpr float kZRows = float_from_bits(0x3B007357), kZClosing = float_from_bits(0x3B016EFE);

int32_t frame_number(uint32_t panel) { return load<int16_t>(panel + kFrameNumber); }

void play(uint32_t effect) { call_game(kPlaySound, effect); }

// The first and second sound of a confirmed step.
void play_confirm() {
    play(kSoundA);
    play(kSoundB);
}

// The two setting rows at x 240 and 344, their markers swapped by the row phase (1: the first row's third argument is
// 1 and the second row's 0; 0: the other way round).
void draw_setting_rows(bool phaseOne) {
    constexpr float kLeft = float_from_bits(0x43700000), kRight = float_from_bits(0x43AC0000);
    constexpr float kRowY = float_from_bits(0x43900000);
    call_game(kSettingRow, 0u, 0u, phaseOne ? 1u : 0u, kLeft, kRowY, kZRows);
    call_game(kSettingRow, 0u, 1u, phaseOne ? 0u : 1u, kRight, kRowY, kZRows);
}

}  // namespace

// hud_draw_bordered_stat_panel @0C08BB5A(context, panel): returns 1 when the panel's animation has finished, else 0.
uint32_t draw_bordered_stat_panel(ContextPointer context, uint32_t panel) {
    GuestFrame frame(44);   // r13..r8, fr15..fr12 and pr
    const uint32_t record = load<uint32_t>(context.address + 12);
    uint32_t side = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + 10)));
    call_game(kClearFlagsAll);
    call_game(kPlaceCells, 4u);
    constexpr float kTopY = float_from_bits(0x42200000);   // 40
    call_game(kUnitSprite, 20305u, float_from_bits(0x42A00000), kTopY, kZIntro);
    call_game(kUnitSprite, 20307u, float_from_bits(0x439C0000), kTopY, kZIntro);
    if (load<int8_t>(load<uint32_t>(kStatusPointer) + 2) > 1) side = 2;
    call_game<uint32_t>(kSideControllerClass, side);

    for (int32_t row = 0; row < kRowCount; ++row) {
        loop_back_edge(0x0C08BBC0);
        int32_t offset = frame_number(panel) - kRowStagger * row;
        if (offset < 0) offset = 0;
        if (offset > kRowMax) offset = kRowMax;
        call_game(kThreeStatPanel, panel, static_cast<uint32_t>(row), static_cast<uint32_t>(offset));
    }

    if (frame_number(panel) < kWaitFrame) {
        store<uint16_t>(panel + kFrameNumber, static_cast<uint16_t>(load<int16_t>(panel + kFrameNumber) + 1));
        if (call_game<uint32_t>(kButton4Free, side) == 0) return 0;
        play_confirm();
        store<uint16_t>(panel + kFrameNumber, static_cast<uint16_t>(kWaitFrame));
        return 0;
    }
    constexpr float kBottomY = float_from_bits(0x43D00000);   // 416
    call_game(kUnitSprite, 20319u, float_from_bits(0x440C0000), kBottomY, kZWait);
    call_game(kUnitSprite, 20320u, float_from_bits(0x44120000), kBottomY, kZWait);
    bool skipIncrement = false;   // the original jumps over the frame increment to 0C08BE0C
    const int32_t current = frame_number(panel);
    if (current == kWaitFrame) {
        if (call_game<uint32_t>(kButton4Free, side) == 0) return 0;
        play_confirm();
        store<uint16_t>(panel + kFrameNumber, static_cast<uint16_t>(kClosingStart));
        return 0;
    }
    if (current == kPanelFrame && call_game<uint32_t>(kMarksDiffer, panel) != 0) {
        constexpr float kTop = float_from_bits(0x43700000);   // 240
        call_game(kBorderedPanel, kBorderAsset, float_from_bits(0x40800000), float_from_bits(0x42C00000),
                  float_from_bits(0x42F00000), float_from_bits(0x43E00000), kTop, float_from_bits(0x3F333333), kZPanel);
        constexpr float kIconY = float_from_bits(0x43280000);   // 168
        call_game(kUnitSprite, 20317u, float_from_bits(0x43080000), kIconY, kZIcons);
        call_game(kUnitSprite, 20318u, float_from_bits(0x43CC0000), kIconY, kZIcons);
        const uint32_t shift = side << 4;
        if ((logical_shift(128, shift) & load<uint32_t>(context.address + kControllerMask)) != 0) {
            if (load<uint8_t>(panel + kRowPhase) == 1) {
                store<uint8_t>(panel + kRowPhase, 0);
                play(kSoundRow);
            }
        }
        if ((logical_shift(64, shift) & load<uint32_t>(context.address + kControllerMask)) != 0) {
            if (load<int8_t>(panel + kRowPhase) == 0) {
                store<uint8_t>(panel + kRowPhase, 1);
                play(kSoundRow);
            }
        }
        draw_setting_rows(load<uint8_t>(panel + kRowPhase) == 1);
        if (call_game<uint32_t>(kButton4Free, side) == 0) {
            skipIncrement = true;
        } else {
            play_confirm();
        }
    }
    if (!skipIncrement) store<uint16_t>(panel + kFrameNumber, static_cast<uint16_t>(load<int16_t>(panel + kFrameNumber) + 1));

    // The closing sprite fades in from frame 361: alpha = (frame - 361) / 18.
    constexpr float kClosingCorner = float_from_bits(0xC1000000);   // -8
    const float elapsed = static_cast<float>(frame_number(panel) - kClosingStart);
    const float alpha = elapsed / float_from_bits(0x41900000);
    call_game(kSpriteAlpha, kClosingSprite, kClosingCorner, kClosingCorner, float_from_bits(0x42A40000),
              float_from_bits(0x42780000), kZClosing, alpha);
    if (frame_number(panel) > kLastFrame) {
        store<uint16_t>(panel + kFrameNumber, 0);
        store<uint8_t>(panel + kStage, static_cast<uint8_t>(load<int8_t>(panel + kStage) + 1));
        return 1;
    }
    return 0;
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C08BB5A, hud_draw_bordered_stat_panel, game::hud::draw_bordered_stat_panel)
