// match_option_marker_and_fade: the countdown on the match state's word +32 that closes the option screen. Between 33
// and 99 it draws the option marker and lets button 4 cut the count to 32 (on the pad of a side whose block byte
// +24 is set, or on pad 2 when neither side's byte is set); at 100 it starts a 100-frame fade, at 40 it sets the word
// 0C2E1F88 to 30000, at 32 it clears five sprite layers and starts a 30-frame fade with cue 12 (30). The count runs
// down every frame except at exactly 33, and the state's step (+20) moves on when it reaches 0.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {

void option_marker_and_fade(ContextPointer context) {
    constexpr uint32_t kDrawMarker = 0x0C0EBDD8;     // hud_draw_option_marker()
    constexpr uint32_t kButton4Free = 0x0C1157E0;    // input_button_4_free(port)
    constexpr uint32_t kFadeReset = 0x0C08F618;      // screen_fade_reset()
    constexpr uint32_t kFadeStart = 0x0C08F6A6;      // screen_fade_start(mode, frames)
    constexpr uint32_t kClearLayerFlag = 0x0C122C3C; // sprite_layer_clear_flag0_all(layer)
    constexpr uint32_t kCueCommand12 = 0x0C115F88;   // snd_cue_cmd_12(value)
    constexpr uint32_t kFadeWord = 0x0C2E1F88;
    constexpr uint32_t kCtxOptions = 12, kCtxState = 52;
    constexpr uint32_t kStateCount = 32, kStateSide = 84, kStateStep = 20;
    constexpr uint32_t kSideBlocks = 36, kSideBlockBytes = 36, kSideFlag = 24;
    constexpr int32_t kStart = 100, kCut = 32, kHold = 33, kFadeFrames = 100, kCloseFrames = 30;
    constexpr int32_t kFadeWordValue = 30000, kFadeWordAt = 40;

    GuestFrame frame(16);   // r13, pr and two local words
    const auto state = [&]() { return load<uint32_t>(context.address + kCtxState); };
    const auto count = [&]() { return load<int32_t>(state() + kStateCount); };
    const auto side_flag = [&](uint32_t side) {
        const uint32_t options = load<uint32_t>(context.address + kCtxOptions);
        return load<int8_t>(options + kSideBlocks + kSideBlockBytes * side + kSideFlag);
    };
    if (count() < kStart && count() > kCut) {
        call_game(kDrawMarker);
        const uint32_t side = load<uint32_t>(state() + kStateSide);
        bool cut = side_flag(side) != 0 && call_game<uint32_t>(kButton4Free, 0) != 0;
        if (!cut) {
            const uint32_t other = load<uint32_t>(state() + kStateSide) ^ 1;
            cut = side_flag(other) != 0 && call_game<uint32_t>(kButton4Free, 1) != 0;
        }
        if (!cut) {
            const uint32_t options = load<uint32_t>(context.address + kCtxOptions);
            store<uint32_t>(frame[0], options);
            store<uint32_t>(frame[4], options + kSideBlocks);
            cut = load<int8_t>(options + kSideBlocks + kSideFlag) == 0 &&
                  load<int8_t>(options + kSideBlocks + kSideBlockBytes + kSideFlag) == 0 &&
                  call_game<uint32_t>(kButton4Free, 2) != 0;
        }
        if (cut) store<int32_t>(state() + kStateCount, kCut);
    }
    if (count() == kStart) {
        call_game(kFadeReset);
        call_game(kFadeStart, 2, kFadeFrames);
    }
    if (count() == kFadeWordAt) store<int32_t>(kFadeWord, kFadeWordValue);
    if (count() == kCut) {
        call_game(kClearLayerFlag, 0);
        call_game(kClearLayerFlag, 1);
        call_game(kClearLayerFlag, 2);
        call_game(kClearLayerFlag, 3);
        call_game(kClearLayerFlag, 5);
        call_game(kFadeStart, 2, kCloseFrames);
        call_game(kCueCommand12, 30);
    }
    if (count() > kHold) store<int32_t>(state() + kStateCount, count() - 1);
    if (count() < kHold) store<int32_t>(state() + kStateCount, count() - 1);
    if (count() == 0) {
        const uint32_t step = state() + kStateStep;
        store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + 1));
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C5870, match_option_marker_and_fade, game::match::option_marker_and_fade)
