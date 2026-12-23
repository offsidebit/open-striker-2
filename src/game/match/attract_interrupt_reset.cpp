// The attract (demo) mode's per-frame check of the match clock record (context +52): it either breaks off the demo
// when the clock record's state is 1 and the byte 0C25B764 is 6, or counts down the demo timer (+24) and enters the
// attract scene once it runs below 11.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "match/functions.h"
#include "sound/functions.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kSndStopAll = 0x0C115F5A;             // snd_send_stop_all()
constexpr uint32_t kSpriteClearFlags = 0x0C0E9070;       // sprite_layer_clear_flags_all_thunk (forwards r4..r7)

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
        call::screen_fade_reset();
        // Both arms of the original's flag test store the same zero word.
        store<uint32_t>(kFadeBlock + 8, 0);
        store<uint32_t>(kFadeBlock, load<uint32_t>(kFadeBlock) | kFadeFlagBit);
        call::sprite_layer_free_at_position(kTitleLayer, kTitleX, kTitleY, kTitleFrame);
        call_game<void>(kSndStopAll);
        call::snd_cue_cmd_12(kCueValue);
        call::snd_play_se_command_2(kEffectA);
        call::snd_play_se_command_2(kEffectB);
        call::snd_channel_release(kChannel);
        return 1;
    }

    const int16_t phase = load<int16_t>(clock() + kClockPhase);
    if (load<uint32_t>(kDemoRunning) == 0 || (phase == 0 && load<int16_t>(clock() + kClockSub) == 0) ||
        (load<int16_t>(clock() + kClockPhase) == kPhase12 && load<int16_t>(clock() + kClockSub) == 0)) {
        call_game<void>(kSpriteClearFlags);  // the thunk forwards r4..r7, still the caller's here
    }
    const int32_t timer = load<int32_t>(clock() + kClockTimer);
    if (timer == kTimerFadeOut) call::screen_fade_start(kFadeMode, kFadeFrames);
    else if (timer == kTimerStop) store<uint32_t>(kDemoRunning, 0);

    if (load<int32_t>(clock() + kClockTimer) >= kTimerEnd) {
        store<int32_t>(clock() + kClockTimer, load<int32_t>(clock() + kClockTimer) - 1);
        return 0;
    }
    call::match_enter_attract_scene();
    call::snd_cmd_reset_main();
    if (load<uint32_t>(clock() + kClockSetup) != 0) call::match_undo_setup();
    call::match_begin_pressed_team_events();
    return 1;
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0A4FE4, match_attract_interrupt_reset, game::match::attract_interrupt_reset)
