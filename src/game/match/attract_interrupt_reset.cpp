// The attract (demo) mode's per-frame check of the match clock record (context +52): it either breaks off the demo
// when the clock record's state is 1 and the byte 0C25B764 is 6, or counts down the demo timer (+24) and enters the
// attract scene once it runs below 11.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kScreenFadeReset = 0x0C08F618;        // screen_fade_reset()
constexpr uint32_t kScreenFadeStart = 0x0C08F6A6;        // screen_fade_start(mode, frames)
constexpr uint32_t kSpriteFreeAt = 0x0C12287C;           // sprite_layer_free_at_position(layer, x, y, frame)
constexpr uint32_t kSndStopAll = 0x0C115F5A;             // snd_send_stop_all()
constexpr uint32_t kSndCue12 = 0x0C115F88;               // snd_cue_cmd_12(value)
constexpr uint32_t kSndPlaySe = 0x0C11603E;              // snd_play_se_command_2(effect)
constexpr uint32_t kSndChannelRelease = 0x0C124834;      // snd_channel_release(channel)
constexpr uint32_t kSpriteClearFlags = 0x0C0E9070;       // sprite_layer_clear_flags_all_thunk (forwards r4..r7)
constexpr uint32_t kEnterAttractScene = 0x0C0A8500;      // match_enter_attract_scene()
constexpr uint32_t kSndResetMain = 0x0C115F9A;           // snd_cmd_reset_main()
constexpr uint32_t kUndoSetup = 0x0C097610;              // match_undo_setup()
constexpr uint32_t kBeginPressedTeamEvents = 0x0C0A8430; // match_begin_pressed_team_events()

constexpr uint32_t kCtxClock = 52;
// Clock record.
constexpr uint32_t kClockState = 4, kClockWord6 = 6, kClockWord8 = 8;  // s16
constexpr uint32_t kClockPhase = 16, kClockSub = 20;                    // s16
constexpr uint32_t kClockTimer = 24;                                    // word: demo countdown
constexpr uint32_t kClockSetup = 76;                                    // word: non-zero when a setup is to be undone

constexpr uint32_t kInterruptByte = 0x0C25B764;   // u8: 6 = break off the demo
constexpr uint32_t kInterruptWord = 0x0C25B770;
constexpr uint32_t kDemoRunning = 0x0C2E46F8;     // word
constexpr uint32_t kFadeBlock = 0x0C361F3C;       // word flags (+0), word +8

}  // namespace

// match_attract_interrupt_reset: returns 1 when the demo ends this frame (broken off, or its timer ran out and the
// attract scene was entered), else 0.
int32_t attract_interrupt_reset(ContextPointer context) {
    constexpr uint32_t kFrameBytes = 12;  // r13, r12 and pr
    constexpr int16_t kStateRunning = 1, kStateBrokenOff = 7;
    constexpr uint8_t kBreakOff = 6;
    constexpr uint32_t kFadeFlagBit = 2;
    constexpr uint32_t kTitleLayer = 2, kTitleX = 27, kTitleY = 48, kTitleFrame = 21016;
    constexpr uint32_t kCueValue = 127, kEffectA = 282, kEffectB = 283, kChannel = 10;
    constexpr int16_t kPhase12 = 12;
    constexpr int32_t kTimerFadeOut = 33, kTimerStop = 13, kTimerEnd = 11;
    constexpr uint32_t kFadeMode = 2, kFadeFrames = 20;
    const GuestFrame frame(kFrameBytes);
    const auto clock = [&]() { return load<uint32_t>(context.address + kCtxClock); };

    if (load<int16_t>(clock() + kClockState) == kStateRunning && load<uint8_t>(kInterruptByte) == kBreakOff) {
        store<uint16_t>(clock() + kClockState, kStateBrokenOff);
        store<uint32_t>(clock() + kClockTimer, 0);
        store<uint16_t>(clock() + kClockWord6, 0);
        store<uint8_t>(kInterruptByte, 0);
        store<uint32_t>(kInterruptWord, 0);
        store<uint16_t>(clock() + kClockWord8, 0);
        call_game<void>(kScreenFadeReset);
        // Both arms of the original's flag test store the same zero word.
        store<uint32_t>(kFadeBlock + 8, 0);
        store<uint32_t>(kFadeBlock, load<uint32_t>(kFadeBlock) | kFadeFlagBit);
        call_game<void>(kSpriteFreeAt, kTitleLayer, kTitleX, kTitleY, kTitleFrame);
        call_game<void>(kSndStopAll);
        call_game<void>(kSndCue12, kCueValue);
        call_game<void>(kSndPlaySe, kEffectA);
        call_game<void>(kSndPlaySe, kEffectB);
        call_game<void>(kSndChannelRelease, kChannel);
        return 1;
    }

    const int16_t phase = load<int16_t>(clock() + kClockPhase);
    if (load<uint32_t>(kDemoRunning) == 0 || (phase == 0 && load<int16_t>(clock() + kClockSub) == 0) ||
        (load<int16_t>(clock() + kClockPhase) == kPhase12 && load<int16_t>(clock() + kClockSub) == 0)) {
        call_game<void>(kSpriteClearFlags);  // the thunk forwards r4..r7, still the caller's here
    }
    const int32_t timer = load<int32_t>(clock() + kClockTimer);
    if (timer == kTimerFadeOut) call_game<void>(kScreenFadeStart, kFadeMode, kFadeFrames);
    else if (timer == kTimerStop) store<uint32_t>(kDemoRunning, 0);

    if (load<int32_t>(clock() + kClockTimer) >= kTimerEnd) {
        store<int32_t>(clock() + kClockTimer, load<int32_t>(clock() + kClockTimer) - 1);
        return 0;
    }
    call_game<void>(kEnterAttractScene);
    call_game<void>(kSndResetMain);
    if (load<uint32_t>(clock() + kClockSetup) != 0) call_game<void>(kUndoSetup);
    call_game<void>(kBeginPressedTeamEvents);
    return 1;
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0A4FE4, match_attract_interrupt_reset, game::match::attract_interrupt_reset)
