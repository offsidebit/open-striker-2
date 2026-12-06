// The save menu screen of game phase 9 (save_menu_screen_step, polled by scene_phase_9_poll_done), one frame per
// call on the match controller: a vertical cursor over three rows (s8 at 0C2DB4A0) moved by up/down - on a fresh
// press, or while held when the held-frame count (u32 at 0C2DB4B0) is 15 - with wrap-around, each move playing
// effect 292; the memory card screen (vmu_file_screen_step) runs on the selected row and, when it reports a result,
// starts the closing fade. Half a second after the screen opened (the idle timer at 0C25B75D reaching 32) the row's
// voice cue plays once. While a fade runs (phase byte 0C29DD24: 1 closing, 2 opening) only the fade quad is drawn.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::save {
namespace {

// Game functions.
constexpr uint32_t kPlayEffect = 0x0C11603E;        // snd_play_se_command_2(effect)
constexpr uint32_t kPlayVoice = 0x0C116052;         // snd_play_se_command_3(sound)
constexpr uint32_t kFileScreenStep = 0x0C11EEEC;    // vmu_file_screen_step(row) -> nonzero when done
constexpr uint32_t kResetMatchVars = 0x0C11904C;    // match_reset_vars(keep)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(asset, x, y, sx, sy, depth, alpha)
constexpr uint32_t kClearLayerFlag0 = 0x0C122C3C;   // sprite_layer_clear_flag0_all(layer)

// Screen state.
constexpr uint32_t kCursor = 0x0C2DB4A0;            // s8: the selected row
constexpr uint32_t kHeldFrames = kCursor + 16;      // u32: frames up or down has been held
constexpr uint32_t kIdleTimer = 0x0C25B75D;         // u8: frames since the last move, up to 64
constexpr uint32_t kPhase = 0x0C29DD24;             // s8: 0 open, 1 closing fade, 2 opening fade
constexpr uint32_t kFadeTimer = 0x0C29DD20;         // s32: frames of the fade
constexpr uint32_t kDeviceState = 0x0C345FA7;       // s8: nonzero while the disc device reports a change
constexpr uint32_t kSceneFlag = 0x0C349F1F;         // s8: nonzero while the scene is not ready
constexpr uint32_t kCardPhase = 0x0C349F24;         // s8: the memory card screen's phase
constexpr uint32_t kRowVoices = 0x0C1A08E0;         // u32 voice per row

// Context words: the pads' held and pressed buttons.
constexpr uint32_t kCtxHeld = 60, kCtxPressed = 68, kCtxReleased = 72;
constexpr uint32_t kUpOrDown = 0x00300030, kUp = 0x00100010, kDown = 0x00200020;   // either pad

constexpr int32_t kRows = 3, kLastRow = 2;
constexpr uint32_t kRepeatAt = 15, kHeldWrapAbove = 16, kHeldWrapBase = 8;
constexpr int32_t kIdleMax = 64, kVoiceAt = 32;
constexpr uint32_t kMoveEffect = 292;

constexpr uint32_t kFadeSprite = 17856;
constexpr float kFadeFrames = 12.0f;
constexpr int32_t kFadeLast = 12;
constexpr float kFadeZ = 0x1.003ee8p-9f;   // 0.00195499975 (0x3B001F74)
static_assert(__builtin_bit_cast(uint32_t, kFadeZ) == 0x3B001F74u);
constexpr uint32_t kClosedRow = 3;

bool pressed(ContextPointer context, uint32_t buttons) {
    return (load<uint32_t>(context.address + kCtxPressed) & buttons) != 0;
}
// A held direction repeats on the 15th held frame.
bool repeating(ContextPointer context, uint32_t buttons) {
    return (load<uint32_t>(context.address + kCtxHeld) & buttons) != 0 && load<uint32_t>(kHeldFrames) == kRepeatAt;
}

void play_move(int32_t row) {
    store<uint8_t>(kCursor, static_cast<uint8_t>(row));
    store<uint8_t>(kIdleTimer, 0);
    call_game(kPlayEffect, kMoveEffect);
}

// The fade quad over the whole screen, opacity frame / 12 (closing) or 1 - frame / 12 (opening); after 13 frames the
// closing fade clears the layers 1..3 and the screen reports 1, the opening one just ends.
int32_t fade_step(int32_t phase) {
    const float progress = static_cast<float>(load<int32_t>(kFadeTimer)) / kFadeFrames;
    const float alpha = phase == 2 ? 1.0f - progress : progress;
    call_game(kDrawSpriteAlpha, kFadeSprite, -1.0f, -1.0f, 80.0f, 60.0f, kFadeZ, alpha);
    const int32_t frames = load<int32_t>(kFadeTimer) + 1;
    store<int32_t>(kFadeTimer, frames);
    if (frames <= kFadeLast) return 0;
    if (load<int8_t>(kPhase) != 1) {
        store<uint8_t>(kPhase, 0);
        return 0;
    }
    store<uint8_t>(kPhase, 0);
    store<int32_t>(kFadeTimer, 0);
    store<uint8_t>(kCursor, kClosedRow);
    for (const uint32_t layer : {1u, 2u, 3u}) call_game(kClearLayerFlag0, layer);
    return 1;
}

}  // namespace

// save_menu_screen_step: returns 1 on the frame the closing fade ends, else 0.
int32_t save_menu_screen_step(ContextPointer context) {
    const GuestFrame frame(32);   // r8..r13, fr15 and pr
    const int32_t phase = load<int8_t>(kPhase);
    if (phase != 0) return fade_step(phase);

    if (load<int8_t>(kDeviceState) == 0 && load<int8_t>(kSceneFlag) == 0) {
        if (static_cast<int32_t>(load<uint8_t>(kIdleTimer)) < kIdleMax)
            store<uint8_t>(kIdleTimer, static_cast<uint8_t>(load<int8_t>(kIdleTimer) + 1));
        if (load<uint8_t>(kIdleTimer) == kVoiceAt && load<int8_t>(kCardPhase) == 0) {
            const int32_t row = game_mod(load<int8_t>(kCursor), kRows);
            call_game(kPlayVoice, load<uint32_t>(kRowVoices + 4 * static_cast<uint32_t>(row)));
        }

        if ((load<uint32_t>(context.address + kCtxHeld) & kUpOrDown) != 0)
            store<uint32_t>(kHeldFrames, load<uint32_t>(kHeldFrames) + 1);
        if ((load<uint32_t>(context.address + kCtxReleased) & kUpOrDown) != 0) store<uint32_t>(kHeldFrames, 0);
        if (load<uint32_t>(kHeldFrames) > kHeldWrapAbove)
            store<uint32_t>(kHeldFrames, (load<uint32_t>(kHeldFrames) & 15) + kHeldWrapBase);

        // Up: one row up, or from the top row (on a fresh press only) to the last.
        if (load<int8_t>(kCursor) > 0 && (pressed(context, kUp) || repeating(context, kUp)))
            play_move(load<int8_t>(kCursor) - 1);
        else if (pressed(context, kUp))
            play_move(kLastRow);

        // Down: one row down, or from the last row (on a fresh press only) to the top.
        if (load<int8_t>(kCursor) < kLastRow && (pressed(context, kDown) || repeating(context, kDown)))
            play_move(load<int8_t>(kCursor) + 1);
        else if (pressed(context, kDown))
            play_move(0);
    }

    if (call_game<int32_t>(kFileScreenStep, static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(kCursor)))) !=
        0) {
        store<uint8_t>(kPhase, 1);
        store<int32_t>(kFadeTimer, 0);
        call_game(kResetMatchVars, 0u);
    }
    return 0;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C112670, save_menu_screen_step, game::save::save_menu_screen_step)
