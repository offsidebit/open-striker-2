// The sound options screen (save_menu_voice_step, entry 10 of the menu scene's sub-state table): eight rows picked by
// the vertical menu cursor (s8 at 0C2DB4A0, menu_cursor_vertical_step), changed with left/right:
//
//     row 0   the sound mode: a press of either direction flips the byte at 0C2D82B4 and sends the voice set and
//             the console sound mode (snd_send_voice_set, syCfgSetSoundMode: 0 when the byte became 1, else 1)
//     row 1   the music volume (s8 at 0C2DB4E1, 0..127), sent at once with sound command 0x70000001
//     row 2   the sound effect volume (s8 at 0C2DB4E2, 0..127)
//     row 3   the voice volume (s8 at 0C2DB4E3, 0..127)
//     row 4   the music track to try (s32 at 0C2DB4A4, 0..64), played with button A
//     row 5   the sound effect to try (s32 at 0C2DB4A8, 0..61)
//     row 6   the voice to try (s32 at 0C2DB4AC, 0..128)
//     row 7   A leaves the screen
//
// A direction steps on a fresh press, or while held once the held-frame count (u32 at 0C2DB4B0) passed 8; each step
// plays effect 293. B, or A on row 7, stops every sound and starts the closing fade (phase 1); the opening fade is
// phase 2. Once the closing fade has run 14 frames the screen closes: the scene goes on (halfword 1 at +6 of the
// scene record) and sound channels 11, 10, 3 and 2 are released.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::save {
namespace {

// Game functions.
constexpr uint32_t kPlayEffect = 0x0C11603E;       // snd_play_se_command_2(effect)
constexpr uint32_t kMenuCursorStep = 0x0C10DDBA;   // menu_cursor_vertical_step(pad select, count), on the context
constexpr uint32_t kVoiceSet = 0x0C12436C;         // snd_send_voice_set(selector)
constexpr uint32_t kSetSoundMode = 0x0C023D20;     // syCfgSetSoundMode(mode)
constexpr uint32_t kSoundCommand = 0x0C124A2C;     // sound_command(command, argument)
constexpr uint32_t kPlayEntry = 0x0C1124FE;        // save_sound_options_play_entry(index, kind, pad)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;  // hud_draw_sprite_alpha(asset, x, y, sx, sy, depth, alpha)
constexpr uint32_t kDrawOptionRows = 0x0C10DC08;   // hud_draw_option_rows()
constexpr uint32_t kDrawSpriteScaled = 0x0C0ED124; // hud_draw_sprite_scaled(asset, x, y, depth, alpha)
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;   // hud_draw_unit_sprite(asset, x, y, depth)
constexpr uint32_t kButtonBFree = 0x0C115842;      // input_button_2_free(pad select), on the context
constexpr uint32_t kButtonAFree = 0x0C1157E0;      // input_button_4_free(pad select), on the context
constexpr uint32_t kStopAll = 0x0C115F5A;          // snd_send_stop_all()
constexpr uint32_t kCue8 = 0x0C115F4A;             // snd_cue_cmd_8()
constexpr uint32_t kCue12 = 0x0C115F88;            // snd_cue_cmd_12(level)
constexpr uint32_t kChannelRelease = 0x0C124834;   // snd_channel_release(channel)

// Screen state.
constexpr uint32_t kCursor = 0x0C2DB4A0;           // s8: the selected row
constexpr uint32_t kTrackEntry = kCursor + 4;      // s32
constexpr uint32_t kEffectEntry = kCursor + 8;     // s32
constexpr uint32_t kVoiceEntry = kCursor + 12;     // s32
constexpr uint32_t kHeldFrames = kCursor + 16;     // u32: frames left or right has been held
constexpr uint32_t kMusicVolume = 0x0C2DB4E1;      // s8
constexpr uint32_t kEffectVolume = 0x0C2DB4E2;     // s8
constexpr uint32_t kVoiceVolume = 0x0C2DB4E3;      // s8
constexpr uint32_t kRepeatTimer = 0x0C345FA4;      // s8: frames a direction has been held, wrapped into 9..15
constexpr uint32_t kSoundModeFlag = 0x0C2D82B4;    // s8: 1 selects voice set 0 and sound mode 0
constexpr uint32_t kPhase = 0x0C29DD24;            // s8: 0 open, 1 closing fade, 2 opening fade
constexpr uint32_t kFadeTimer = 0x0C29DD20;        // s32: frames of the fade
constexpr uint32_t kDigitSprites = 0x0C1A0790;     // halfword sprite ids of the digits 0..9

// Context words.
constexpr uint32_t kCtxScene = 52;                 // the scene record: halfword +6 advances it, word +44 counts frames
constexpr uint32_t kSceneAdvance = 6, kSceneFrames = 44;
constexpr uint32_t kCtxHeld = 60, kCtxPressed = 68, kCtxReleased = 72;
constexpr uint32_t kAnyDirection = 0x00F000F0, kLeftOrRight = 0x00C000C0;
constexpr uint32_t kRight = 0x00800080, kLeft = 0x00400040;   // either pad

constexpr uint32_t kEitherPad = 2;                 // pad select of the button tests and the menu cursor
constexpr uint32_t kRows = 8;
constexpr int8_t kRowSoundMode = 0, kRowMusic = 1, kRowEffects = 2, kRowVoices = 3, kRowTrack = 4, kRowEffect = 5,
                 kRowVoice = 6, kRowLeave = 7;
constexpr int32_t kVolumeMax = 127, kTrackMax = 64, kEffectMax = 61, kVoiceMax = 128;
constexpr uint32_t kHeldStepAfter = 8;
constexpr uint32_t kKindTrack = 0, kKindEffect = 1, kKindVoice = 2;
constexpr uint32_t kMusicVolumeCommand = 0x70000001;

constexpr uint32_t kEffectStep = 293, kEffectCancel = 290, kEffectLeaveA = 282, kEffectLeaveB = 283;
constexpr uint32_t kCueCancel = 127, kCueLeave = 128;
constexpr uint32_t kReleasedChannels[] = {11, 10, 3, 2};

// Sprites.
constexpr uint32_t kFadeSprite = 17856;
constexpr uint32_t kArrowLeft = 20048, kArrowRight = 20049;
constexpr uint32_t kModeClearFirst = 19946, kModeClearSecond = 20051;   // the two sound-mode choices, flag clear
constexpr uint32_t kModeSetFirst = 20055, kModeSetSecond = 20055 - 113;   // and flag set (19942)

constexpr float kOne = 1.0f;
constexpr float kFadeFrames = 12.0f;
constexpr int32_t kFadeLast = 13;
constexpr float kFadeZ = 0x1.003ee8p-9f;          // 0.00195499975 (0x3B001F74)
constexpr float kRowZ = 0x1.0385c4p-9f;           // 0.00197999971 (0x3B01C2E2)
constexpr float kDim = 0x1.999998p-1f;            // 0.79999995 (0x3F4CCCCC)
constexpr float kBlinkLow = 0x1.999998p-2f;       // 0.39999998 (0x3ECCCCCC)
constexpr float kBlinkSpan = 50.0f;
static_assert(__builtin_bit_cast(uint32_t, kFadeZ) == 0x3B001F74u);
static_assert(__builtin_bit_cast(uint32_t, kRowZ) == 0x3B01C2E2u);
static_assert(__builtin_bit_cast(uint32_t, kDim) == 0x3F4CCCCCu);
static_assert(__builtin_bit_cast(uint32_t, kBlinkLow) == 0x3ECCCCCCu);

constexpr float kModeY = 120.0f, kModeFirstX = 400.0f, kModeSecondX = 480.0f;
constexpr float kArrowLeftX = 408.0f, kArrowRightX = 504.0f;
constexpr float kHundredsX = 440.0f, kTensX = 456.0f, kUnitsX = 472.0f;
constexpr float kRowY[] = {152.0f, 184.0f, 216.0f, 248.0f, 280.0f, 312.0f};   // rows 1..6

void play(uint32_t effect) { call_game(kPlayEffect, effect); }

int8_t cursor() { return load<int8_t>(kCursor); }

float fabs_bits(float value) { return __builtin_bit_cast(float, __builtin_bit_cast(uint32_t, value) & 0x7FFFFFFFu); }

// The selected row's opacity: 0.4 .. 1.0 and back over 60 frames of the scene.
float blink(ContextPointer context) {
    const int32_t frames = load<int32_t>(load<uint32_t>(context.address + kCtxScene) + kSceneFrames);
    return fabs_bits(static_cast<float>(game_mod(frames, 60) - 30)) / kBlinkSpan + kBlinkLow;
}

float row_alpha(ContextPointer context, int8_t row) { return cursor() == row ? blink(context) : kDim; }

// A step in direction `mask`: a fresh press, or held once the held-frame count passed 8.
bool steps(ContextPointer context, uint32_t mask) {
    if ((load<uint32_t>(context.address + kCtxPressed) & mask) != 0) return true;
    if ((load<uint32_t>(context.address + kCtxHeld) & mask) == 0) return false;
    return load<uint32_t>(kHeldFrames) > kHeldStepAfter;
}

// Rows 2 and 3: a volume kept in the frame until the end of the step.
void step_volume(ContextPointer context, int32_t& volume) {
    if (volume < kVolumeMax && steps(context, kRight)) {
        volume += 1;
        play(kEffectStep);
    }
    if (volume > 0 && steps(context, kLeft)) {
        volume -= 1;
        play(kEffectStep);
    }
}

// Rows 4..6: an entry to try, played (when A is pressed) after the step.
void step_entry(ContextPointer context, uint32_t entry, int32_t max, uint32_t kind) {
    if (load<int32_t>(entry) < max && steps(context, kRight)) {
        store<int32_t>(entry, load<int32_t>(entry) + 1);
        play(kEffectStep);
    }
    if (load<int32_t>(entry) > 0 && steps(context, kLeft)) {
        store<int32_t>(entry, load<int32_t>(entry) - 1);
        play(kEffectStep);
    }
    call_game(kPlayEntry, load<uint32_t>(entry), kind, kEitherPad);
}

// The open screen's input: the auto-repeat timer, the held-frame count, the cursor, then the selected row.
void handle_input(ContextPointer context, int32_t& music, int32_t& effects, int32_t& voices) {
    if ((load<uint32_t>(context.address + kCtxHeld) & kAnyDirection) != 0)
        store<uint8_t>(kRepeatTimer, static_cast<uint8_t>(load<int8_t>(kRepeatTimer) + 1));
    else
        store<uint8_t>(kRepeatTimer, 0);
    if ((load<uint32_t>(context.address + kCtxPressed) & kAnyDirection) != 0) store<uint8_t>(kRepeatTimer, 0);
    const int32_t repeat = load<int8_t>(kRepeatTimer);
    if (repeat > 8) store<uint8_t>(kRepeatTimer, static_cast<uint8_t>((repeat - 8) % 8 + 8));

    if ((load<uint32_t>(context.address + kCtxHeld) & kLeftOrRight) != 0)
        store<uint32_t>(kHeldFrames, load<uint32_t>(kHeldFrames) + 1);
    if ((load<uint32_t>(context.address + kCtxReleased) & kLeftOrRight) != 0) store<uint32_t>(kHeldFrames, 0);

    call_game(kMenuCursorStep, kEitherPad, kRows);

    switch (cursor()) {
        case kRowSoundMode: {
            if ((load<uint32_t>(context.address + kCtxPressed) & kLeftOrRight) == 0) break;
            store<uint8_t>(kSoundModeFlag, static_cast<uint8_t>(load<int8_t>(kSoundModeFlag) ^ 1));
            const uint32_t mode = load<int8_t>(kSoundModeFlag) == 1 ? 0u : 1u;
            call_game(kVoiceSet, mode);
            call_game(kSetSoundMode, mode);
            play(kEffectStep);
            break;
        }
        case kRowMusic:
            if (music < kVolumeMax && steps(context, kRight)) {
                music += 1;
                play(kEffectStep);
                call_game(kSoundCommand, kMusicVolumeCommand, static_cast<uint32_t>(music));
            }
            if (music > 0 && steps(context, kLeft)) {
                music -= 1;
                play(kEffectStep);
                call_game(kSoundCommand, kMusicVolumeCommand, static_cast<uint32_t>(music));
            }
            break;
        case kRowEffects: step_volume(context, effects); break;
        case kRowVoices: step_volume(context, voices); break;
        case kRowTrack: step_entry(context, kTrackEntry, kTrackMax, kKindTrack); break;
        case kRowEffect: step_entry(context, kEffectEntry, kEffectMax, kKindEffect); break;
        case kRowVoice: step_entry(context, kVoiceEntry, kVoiceMax, kKindVoice); break;
        default: break;
    }
}

// A row's arrows: left while the value is above 0, right while it is below the row's maximum.
void draw_arrows(int32_t value, int32_t max, float y, float alpha) {
    if (value > 0) call_game(kDrawSpriteScaled, kArrowLeft, kArrowLeftX, y, kRowZ, alpha);
    if (value < max) call_game(kDrawSpriteScaled, kArrowRight, kArrowRightX, y, kRowZ, alpha);
}

void draw_digit(int32_t digit, float x, float y) {
    const uint32_t sprite = static_cast<uint32_t>(
        static_cast<int32_t>(load<int16_t>(kDigitSprites + (static_cast<uint32_t>(digit) << 1))));
    call_game(kDrawUnitSprite, sprite, x, y, kRowZ);
}

// A value as three digits.
void draw_number(int32_t value, float y) {
    draw_digit(game_mod(game_div(value, 100), 10), kHundredsX, y);
    draw_digit(game_mod(game_div(value, 10), 10), kTensX, y);
    draw_digit(game_mod(value, 10), kUnitsX, y);
}

void draw_rows(ContextPointer context, int32_t music, int32_t effects, int32_t voices) {
    call_game(kDrawOptionRows);

    // Row 0: the two sound-mode choices; the selected row blinks on the active one.
    uint32_t first, second;
    float firstAlpha, secondAlpha;
    if (load<int8_t>(kSoundModeFlag) != 0) {
        firstAlpha = row_alpha(context, kRowSoundMode);
        first = kModeSetFirst;
        secondAlpha = kOne;
        second = kModeSetSecond;
    } else {
        firstAlpha = kOne;
        secondAlpha = row_alpha(context, kRowSoundMode);
        second = kModeClearSecond;
        first = kModeClearFirst;
    }
    call_game(kDrawSpriteScaled, first, kModeFirstX, kModeY, kRowZ, firstAlpha);
    call_game(kDrawSpriteScaled, second, kModeSecondX, kModeY, kRowZ, secondAlpha);

    draw_arrows(music, kVolumeMax, kRowY[0], row_alpha(context, kRowMusic));
    draw_arrows(effects, kVolumeMax, kRowY[1], row_alpha(context, kRowEffects));
    draw_arrows(voices, kVolumeMax, kRowY[2], row_alpha(context, kRowVoices));
    {
        const float alpha = row_alpha(context, kRowTrack);
        draw_arrows(load<int32_t>(kTrackEntry), kTrackMax, kRowY[3], alpha);
    }
    {
        const float alpha = row_alpha(context, kRowEffect);
        draw_arrows(load<int32_t>(kEffectEntry), kEffectMax, kRowY[4], alpha);
    }
    {
        const float alpha = row_alpha(context, kRowVoice);
        draw_arrows(load<int32_t>(kVoiceEntry), kVoiceMax, kRowY[5], alpha);
    }

    draw_number(music, kRowY[0]);
    draw_number(effects, kRowY[1]);
    draw_number(voices, kRowY[2]);
    draw_number(load<int32_t>(kTrackEntry), kRowY[3]);
    draw_number(load<int32_t>(kEffectEntry), kRowY[4]);
    draw_number(load<int32_t>(kVoiceEntry), kRowY[5]);
}

// The closing fade has run out: back to the scene, releasing the sound channels. Returns the original's r0.
uint32_t close_screen(ContextPointer context) {
    store<uint8_t>(kCursor, 2);
    store<uint16_t>(load<uint32_t>(context.address + kCtxScene) + kSceneAdvance, 1);
    for (const uint32_t channel : kReleasedChannels) call_game(kChannelRelease, channel);
    store<uint8_t>(kPhase, 0);
    store<uint32_t>(kFadeTimer, 0);
    return kFadeTimer;
}

// Stops every sound and starts the closing fade (the fade timer is cleared by the caller).
void start_closing(uint32_t cue) {
    call_game(kStopAll);
    call_game(kCue8);
    call_game(kCue12, cue);
}

}  // namespace

// save_menu_voice_step: one frame of the screen (see the top of the file). The context (r14) holds the pad words
// and the scene record. Returns what the original leaves in r0.
uint32_t sound_options_screen(ContextPointer context) {
    GuestFrame frame(92);   // r13..r8, fr15..fr12, pr and 48 bytes of locals
    int32_t music = load<int8_t>(kMusicVolume);
    int32_t effects = load<int8_t>(kEffectVolume);
    int32_t voices = load<int8_t>(kVoiceVolume);

    const int8_t phase = load<int8_t>(kPhase);
    if (phase == 0) {
        handle_input(context, music, effects, voices);
    } else {
        const uint32_t fade = load<uint32_t>(kFadeTimer);
        store<uint32_t>(kFadeTimer, fade + 1);
        const float progress = static_cast<float>(static_cast<int32_t>(fade));
        const float alpha = phase == 2 ? -(progress / kFadeFrames) + kOne : progress / kFadeFrames;
        call_game(kDrawSpriteAlpha, kFadeSprite, -kOne, -kOne, 80.0f, 60.0f, kFadeZ, alpha);
        if (load<int32_t>(kFadeTimer) > kFadeLast) {
            if (load<int8_t>(kPhase) == 1) return close_screen(context);
            store<uint8_t>(kPhase, 0);
        }
    }

    draw_rows(context, music, effects, voices);
    store<uint8_t>(kMusicVolume, static_cast<uint8_t>(music));
    store<uint8_t>(kEffectVolume, static_cast<uint8_t>(effects));
    store<uint8_t>(kVoiceVolume, static_cast<uint8_t>(voices));

    if (call_game<uint32_t>(kButtonBFree, kEitherPad) != 0) {
        start_closing(kCueCancel);
        play(kEffectCancel);
        store<uint8_t>(kPhase, 1);
        store<uint32_t>(kFadeTimer, 0);
    }
    const uint32_t leave = call_game<uint32_t>(kButtonAFree, kEitherPad);
    if (leave == 0) return leave;
    const int8_t row = cursor();
    if (row != kRowLeave) return static_cast<uint32_t>(static_cast<int32_t>(row));
    start_closing(kCueLeave);
    play(kEffectLeaveA);
    play(kEffectLeaveB);
    store<uint8_t>(kPhase, 1);
    store<uint32_t>(kFadeTimer, 0);
    return kFadeTimer;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C111A92, save_menu_voice_step, game::save::sound_options_screen)
