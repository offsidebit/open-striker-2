// Step 0 of game phase 7 (game mode selection; handler table 0C1351B8, scene_mode_select_step_dispatch), run on the
// match controller: the mode-select screen fades in over 16 frames, its music starts on the second, and on the
// seventeenth the menu cursor is placed on the entry of the mode the game comes back from.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kPhaseStep = 0x06;   // s16 in the match state
constexpr uint32_t kReturnMode = 0x08;  // s16 in the match state: the mode the game comes back from
constexpr uint32_t kStepTimer = 0x18;   // s32 in the match state

// Where the menu cursor starts for a mode: its entry and sub-entry (0C2DB4A0 / 0C2DB4A1) and the menu page
// byte 0C25B75C.
struct CursorStart {
    uint8_t entry, subEntry, page;
};

}  // namespace

// Counts the step's timer up and draws the fade-in quad (sprite 17856 from (-1, -1), 81 x 61 units) with opacity
// (timer^2 / 15) / 15, at most 1. At timer 2 loads the sounds 512 (channel 9) and 480 (channel 11) and starts
// track 28, with the asset wait mode at -2 meanwhile. Past timer 16 sets the cursor for the return mode (an
// unknown mode is reset to 0), clears the timer, saves the step to 0C25B764 and advances.
void mode_select_enter(ContextPointer context) {
    constexpr uint32_t kFadeReset = 0x0C08F618;         // screen_fade_reset()
    constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)
    constexpr uint32_t kGetWaitMode = 0x0C1230DA, kSetWaitMode = 0x0C1230E0;   // asset_wait_mode_get / _set
    constexpr uint32_t kLoadSound = 0x0C1246BC;         // snd_channel_load_sound(sound, channel, bank)
    constexpr uint32_t kPlayTrack = 0x0C115FE4;         // snd_play_track(track)
    constexpr uint32_t kCursor = 0x0C2DB4A0;            // u8 entry, then u8 sub-entry
    constexpr uint32_t kMenuPage = 0x0C25B75C;          // u8
    constexpr uint32_t kSavedStep = 0x0C25B764;         // u8
    constexpr int32_t kQuadSprite = 17856;
    constexpr float kFadeSteps = 15.0f, kQuadOrigin = -1.0f, kQuadWidth = 81.0f, kQuadHeight = 61.0f;
    constexpr float kQuadDepth = 0x1.04d55p-9f;         // 0.00199 as the game stores it (0x3B026AA8)
    constexpr int32_t kWaitModePlain = -2;
    constexpr uint32_t kSoundA = 512, kChannelA = 9, kBankA = 32, kSoundB = 480, kChannelB = 11, kBankB = 4;
    constexpr uint32_t kTrack = 28;
    constexpr int32_t kSoundsAt = 2, kCursorAfter = 16;
    const auto state = [context] { return MatchContext(context).match_state(); };

    SavedMacl savedMacl;     // the original saves MACL around its squaring
    GuestFrame frame(24);    // saved r13, fr15, pr and MACL; the state record and the saved wait mode
    call_game(kFadeReset);
    store<int32_t>(state() + kStepTimer, load<int32_t>(state() + kStepTimer) + 1);

    const uint32_t record = state();
    store<uint32_t>(frame[0], record);
    const uint32_t timer = load<uint32_t>(record + kStepTimer);
    const float squared = static_cast<float>(static_cast<int32_t>(timer * timer));
    float opacity = squared / kFadeSteps / kFadeSteps;
    if (opacity > 1.0f) opacity = 1.0f;
    call_game(kDrawSpriteAlpha, kQuadSprite, kQuadOrigin, kQuadOrigin, kQuadWidth, kQuadHeight, kQuadDepth, opacity);

    if (load<int32_t>(state() + kStepTimer) == kSoundsAt) {
        store<uint32_t>(frame[4], call_game<uint32_t>(kGetWaitMode));
        call_game(kSetWaitMode, kWaitModePlain);
        call_game(kLoadSound, kSoundA, kChannelA, kBankA);
        call_game(kLoadSound, kSoundB, kChannelB, kBankB);
        call_game(kPlayTrack, kTrack);
        call_game(kSetWaitMode, load<uint32_t>(frame[4]));
    }
    if (!(load<int32_t>(state() + kStepTimer) > kCursorAfter)) return;

    CursorStart start;
    bool known = true;
    switch (load<int16_t>(state() + kReturnMode)) {
        case 0: start = {0, 0, 0}; break;
        case 1:
        case 12: start = {1, 0, 0}; break;
        case 2: start = {2, 0, 1}; break;
        case 3: start = {2, 1, 1}; break;
        case 4: start = {2, 2, 1}; break;
        case 5: start = {3, 0, 2}; break;
        case 6: start = {3, 1, 2}; break;
        case 9: start = {4, 0, 0}; break;
        case 10: start = {5, 0, 0}; break;
        default:
            start = {0, 0, 0};
            known = false;
            break;
    }
    if (known) {
        store<uint8_t>(kCursor, start.entry);
        store<uint8_t>(kCursor + 1, start.subEntry);
        store<uint8_t>(kMenuPage, start.page);
    } else {
        // An unknown mode becomes mode 0; the menu page byte is left alone.
        store<int16_t>(state() + kReturnMode, 0);
        store<uint8_t>(kCursor, 0);
        store<uint8_t>(kCursor + 1, 0);
    }
    store<int32_t>(state() + kStepTimer, 0);
    store<uint8_t>(kSavedStep, static_cast<uint8_t>(load<int16_t>(state() + kPhaseStep)));
    const uint32_t current = state();
    store<int16_t>(current + kPhaseStep, static_cast<int16_t>(load<int16_t>(current + kPhaseStep) + 1));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0A68CC, scene_mode_select_enter, game::match::mode_select_enter)
