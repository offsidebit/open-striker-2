// The overlay of a saved goal's replay (save_setup_goal_replay_slot, called each replay frame by the saved-goals
// card screen with the goal's caption number): A toggles the overlay. While it is shown it draws the caption number
// (hundreds and tens only when not leading zeros), the goal type's label, the replay clock and the view selector
// (0C345FAC, 0..10) with its two arrows blinking. While the replay is held (bit 3 of the HUD flags) it draws the
// "leave" prompt and the yes/no choice (save_draw_choice_dialog), left/right picking the choice; otherwise left/right
// step the view selector and set up the replay slot for it again (player_init_goal_replay_slot - a tail call after
// right).
#include <cstdint>

#include "abi.h"
#include "gfx/sprite_layout.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::save {
namespace {

// Game functions.
constexpr uint32_t kPlayEffect = 0x0C11603E;        // snd_play_se_command_2(effect)
constexpr uint32_t kLayerScale = 0x0C122638;        // sprite_layer_get_scale(layer) -> float depth
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(asset, x, y, sx, sy, depth, alpha)
constexpr uint32_t kDrawChoiceDialog = 0x0C1191E4;  // save_draw_choice_dialog()
constexpr uint32_t kInitReplaySlot = 0x0C0D2AB8;    // player_init_goal_replay_slot(player), on the context

// State.
constexpr uint32_t kOverlayShown = 0x0C349E34;      // s8: nonzero while the overlay is shown
constexpr uint32_t kView = 0x0C345FAC;              // u32: the replay view selector, 0..10
constexpr uint32_t kLastView = 10;
constexpr uint32_t kLeftChosen = 0x0C349F21;        // s8: the yes/no choice (1 = the left one)
constexpr uint32_t kReplayReadPosition = 0x0C29E124;  // s32: frame being played
constexpr uint32_t kGoalType = 0x0C2E48BC;          // u32 goal_type
constexpr uint32_t kHudBlock = 0x0C2D8198;
constexpr uint32_t kHudFlags = 280;                 // u16 in the HUD block: bit 3 holds the replay
constexpr uint32_t kHoldBit = 0x8;

// Sprite tables (halfword sprite ids, sign-extended).
constexpr uint32_t kCaptionDigits = 0x0C17FC2E;     // digits 0..9 of the caption number
constexpr uint32_t kClockDigits = 0x0C17FC6A;       // digits of the replay clock
constexpr uint32_t kGoalTypeLabels = 0x0C17FC06;    // per goal type
constexpr uint32_t kGoalTypeLabelX = 0x0C17FC20;    // per goal type: byte, x of the label minus 72
constexpr uint32_t kViewLabels = 0x0C17FBE4;        // per view

// Context words.
constexpr uint32_t kCtxMatchRecord = 12;            // the match record; byte +10 is the controlling port
constexpr uint32_t kMatchPort = 10;
constexpr uint32_t kCtxPlayer = 28;                 // passed to player_init_goal_replay_slot
constexpr uint32_t kCtxHeld = 60, kCtxPressed = 68;
constexpr uint32_t kButtonA = 0x4, kBlockersA = 0x703;   // shifted by 16 * port
constexpr uint32_t kPressedLeft = 0x00400040, kPressedRight = 0x00800080;   // either port

constexpr uint32_t kEffect = 292;

// Sprites.
constexpr uint32_t kTitle = 20517, kCaptionFrame = 20476, kInfoBar = 20526, kViewBar = 20527, kViewFrame = 20516;
constexpr uint32_t kArrowLeft = 20520, kArrowRight = 20521, kLeavePrompt = 20640;

// The leave prompt's layout (gfx/sprite_layout.h), as save_draw_choice_dialog centres it.
constexpr uint32_t kPromptLayout = sprite_layout(3080);   // 0C1A72C8
constexpr uint32_t kTitleLayout = sprite_layout(1505);    // 0C1A4DDE
constexpr uint32_t kLayoutWidth = 4, kLayoutHeight = 5;
constexpr int32_t kRowCells = 80, kScreenRows = 57;

constexpr float kOne = 1.0f;
constexpr float kNear = 0x1.ccccccp-1f;    // 0.9 as the game stores it (0x3F666666)
constexpr float kDigitDepth = 0x1.999998p-1f;   // 0.79999995 (0x3F4CCCCC)
constexpr float kTenth = 0x1.999998p-4f;   // 0.099999994 (0x3DCCCCCC)
static_assert(__builtin_bit_cast(uint32_t, kNear) == 0x3F666666u);
static_assert(__builtin_bit_cast(uint32_t, kDigitDepth) == 0x3F4CCCCCu);
static_assert(__builtin_bit_cast(uint32_t, kTenth) == 0x3DCCCCCCu);

float layer_depth() { return call_game<float>(kLayerScale, 0u); }

uint32_t sprite_id(uint32_t table, uint32_t index) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(table + (index << 1))));
}

void draw(uint32_t asset, float x, float y, float depth, float alpha) {
    call_game(kDrawSpriteAlpha, asset, x, y, kOne, kOne, depth, alpha);
}

void play() { call_game(kPlayEffect, kEffect); }

float fabs_bits(float value) { return __builtin_bit_cast(float, __builtin_bit_cast(uint32_t, value) & 0x7FFFFFFFu); }

// The overlay's frame up to its last step: returns true when right stepped the view, the original then popping its
// frame and jumping to player_init_goal_replay_slot(`player`).
bool overlay_frame(uint32_t caption, ContextPointer context, uint32_t& player) {
    {
        GuestFrame frame(68);   // r13..r8, fr15..fr12, pr, macl and 20 bytes of locals
        const uint32_t pressed = context.address + kCtxPressed;
        const uint32_t shift =
            signed_index(load<int8_t>(load<uint32_t>(context.address + kCtxMatchRecord) + kMatchPort)) << 4;

        if ((load<uint32_t>(pressed) & logical_shift(kButtonA, shift)) != 0 &&
            (load<uint32_t>(context.address + kCtxHeld) & logical_shift(kBlockersA, shift)) == 0) {
            store<uint8_t>(kOverlayShown, static_cast<uint8_t>(1 - load<int8_t>(kOverlayShown)));
            play();
        }

        if (load<int8_t>(kOverlayShown) != 0) {
            constexpr float kTop = 40.0f, kBottom = 416.0f, kDigitRow = 48.0f;
            draw(kTitle, 56.0f, kTop, layer_depth() * kNear, kOne);
            draw(kInfoBar, 48.0f, kBottom, layer_depth() * kNear, kOne);

            // The caption number's digits.
            const uint8_t hundreds = static_cast<uint8_t>(game_div(static_cast<int32_t>(caption), 100));
            const uint32_t belowHundred = caption - multiply_u16(hundreds, 100);
            const uint8_t tens = static_cast<uint8_t>(game_div(static_cast<int32_t>(belowHundred), 10));
            const uint8_t units =
                static_cast<uint8_t>(belowHundred - static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(tens)) * 10));

            draw(kCaptionFrame, 520.0f, kTop, layer_depth() * kNear, kOne);
            if (static_cast<int8_t>(hundreds) != 0)
                draw(sprite_id(kCaptionDigits, hundreds), 528.0f, kDigitRow, layer_depth() * kDigitDepth, kOne);
            if (static_cast<int8_t>(hundreds) != 0 || static_cast<int8_t>(tens) != 0)
                draw(sprite_id(kCaptionDigits, tens), 536.0f, kDigitRow, layer_depth() * kDigitDepth, kOne);
            draw(sprite_id(kCaptionDigits, units), 544.0f, kDigitRow, layer_depth() * kDigitDepth, kOne);

            draw(kInfoBar, 48.0f, kBottom, layer_depth() * kNear, kOne);
            {
                const float depth = layer_depth() * kNear;
                const uint32_t type = load<uint32_t>(kGoalType);
                const uint32_t labelX = load<uint8_t>(type + kGoalTypeLabelX) + 72;
                const uint32_t label = sprite_id(kGoalTypeLabels, load<uint32_t>(kGoalType));
                draw(label, static_cast<float>(static_cast<int32_t>(labelX)), kBottom, depth, kOne);
            }

            // The arrows blink with the replay: 0.1 .. 1.0 and back over 20 frames.
            float blink = static_cast<float>(game_mod(load<int32_t>(kReplayReadPosition), 20));
            if (!(10.0f > blink)) blink = fabs_bits(19.0f - blink);
            const float arrowAlpha = (blink + kOne) * kTenth;
            constexpr float kArrowRow = 412.0f;
            if (load<uint32_t>(kView) > 0) draw(kArrowLeft, 248.0f, kArrowRow, layer_depth() * kNear, arrowAlpha);
            if (load<uint32_t>(kView) < kLastView)
                draw(kArrowRight, 438.0f, kArrowRow, layer_depth() * kNear, arrowAlpha);

            draw(kViewBar, 208.0f, kBottom, layer_depth() * kNear, kOne);
            {
                const float depth = layer_depth() * kNear;
                draw(sprite_id(kViewLabels, load<uint32_t>(kView)), 280.0f, kBottom, depth, kOne);
            }
            draw(kViewFrame, 512.0f, 408.0f, layer_depth() * kNear, kOne);

            // The replay clock: frames from 16 on, as hundreds, tens and units.
            const uint8_t clockHundreds =
                static_cast<uint8_t>(game_div(static_cast<int32_t>(load<uint32_t>(kReplayReadPosition) - 16), 100));
            const uint32_t clockRest = load<uint32_t>(kReplayReadPosition) - multiply_u16(clockHundreds, 100);
            const uint8_t clockTens = static_cast<uint8_t>(game_div(static_cast<int32_t>(clockRest - 16), 10));
            const uint8_t clockUnits = static_cast<uint8_t>(
                clockRest - static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(clockTens)) * 10) + 240);
            draw(sprite_id(kClockDigits, clockHundreds), 520.0f, kBottom, layer_depth() * kDigitDepth, kOne);
            draw(sprite_id(kClockDigits, clockTens), 536.0f, kBottom, layer_depth() * kDigitDepth, kOne);
            draw(sprite_id(kClockDigits, clockUnits), 552.0f, kBottom, layer_depth() * kDigitDepth, kOne);
        }

        if ((load<uint16_t>(kHudBlock + kHudFlags) & kHoldBit) != 0) {
            // Held: the leave prompt where save_draw_choice_dialog puts its prompt, and the yes/no choice.
            constexpr float kCell = 8.0f, kHalf = 0.5f;
            const float depth = layer_depth() * kHalf;
            const int32_t row = (kScreenRows - load<uint8_t>(kPromptLayout + kLayoutHeight) -
                                 load<uint8_t>(kTitleLayout + kLayoutHeight)) /
                                    2 -
                                2;
            const float y = kCell * static_cast<float>(row) + 4.0f;
            const int32_t column = (kRowCells - load<uint8_t>(kPromptLayout + kLayoutWidth)) / 2 - 1;
            const float x = kCell * static_cast<float>(column) + 80.0f;
            draw(kLeavePrompt, x, y, depth, kOne);
            call_game(kDrawChoiceDialog);

            if ((load<uint32_t>(pressed) & kPressedLeft) != 0) {
                if (load<int8_t>(kLeftChosen) == 0) play();
                store<uint8_t>(kLeftChosen, 1);
            }
            if ((load<uint32_t>(pressed) & kPressedRight) != 0) {
                if (load<int8_t>(kLeftChosen) != 0) play();
                store<uint8_t>(kLeftChosen, 0);
            }
        } else {
            store<uint8_t>(kLeftChosen, 0);
            if ((load<uint32_t>(pressed) & kPressedLeft) != 0 && load<uint32_t>(kView) > 0) {
                play();
                store<uint32_t>(kView, load<uint32_t>(kView) - 1);
                call_game(kInitReplaySlot, load<uint32_t>(context.address + kCtxPlayer));
            }
            if ((load<uint32_t>(pressed) & kPressedRight) != 0 && load<uint32_t>(kView) < kLastView) {
                play();
                store<uint32_t>(kView, load<uint32_t>(kView) + 1);
                player = load<uint32_t>(context.address + kCtxPlayer);
                return true;
            }
        }
    }
    return false;
}

}  // namespace

// save_setup_goal_replay_slot(caption): one frame of the overlay (see the top of the file). The original saves MACL
// on entry and restores it before it returns or tail-calls.
void goal_replay_overlay(uint32_t caption, ContextPointer context) {
    const uint32_t callerMacl = g_cpu.macl;
    uint32_t player = 0;
    const bool stepped = overlay_frame(caption, context, player);
    g_cpu.macl = callerMacl;
    if (stepped) tail_call_game(kInitReplaySlot, player);
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C11BF60, save_setup_goal_replay_slot, game::save::goal_replay_overlay)
