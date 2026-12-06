// The match screen shown on the VMU's LCD: once per frame (when a VMU with a screen is plugged into port A1 or B1)
// a few warning flags are updated from the play, and every eighth frame - or when a redraw is asked for - the 48 x 32
// bitmap at 0C35D8B4 is drawn for the screen the caller names and sent to the VMUs.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kIsLcdDevice = 0x0C02406E;       // vmu_is_lcd_device(port) -> nonzero
constexpr uint32_t kPairMetric = 0x0C07BD40;        // player_pair_metric(player, kind, float out) -> nonzero
constexpr uint32_t kFillWords = 0x0C10CA66;         // util_fill_words_384(buffer, value)
constexpr uint32_t kPutStringBlock = 0x0C10CA8C;    // text_put_string_block(offset, screen, 0, 0; five stack words)
constexpr uint32_t kShowFrame = 0x0C10CBFA;         // vmu_lcd_show_frame(frame, port)
constexpr uint32_t kDrawText = 0x0C10C5BA;          // bitmap_draw_text(bitmap, text, x, y; page)
constexpr uint32_t kThresholdRect = 0x0C10C890;     // bitmap_threshold_rect(bitmap, x0, y0, x1; y1)
constexpr uint32_t kAnimateBannerText = 0x0C10B0F6; // match_animate_banner_text(row, stage two)
constexpr uint32_t kTimelineFrame = 0x0C10B270;     // match_vmu_timeline_frame()
constexpr uint32_t kPickDisplayState = 0x0C10BE36;  // match_pick_display_state()
constexpr uint32_t kTextEffectFrame = 0x0C10B8D8;   // match_vmu_text_effect_frame()

constexpr uint32_t kScreen = 0x0C35D8B4;            // the 48 x 32 bitmap
constexpr uint32_t kHudFlags = 0x0C2D82B0;          // u16: any bit but 3 hides the VMU screen
constexpr uint32_t kFrameCounter = 0x0C35D8A8;      // word
constexpr uint32_t kAnimationFrame = 0x0C35D8B0;    // word
constexpr uint32_t kAnimationWord = 0x0C35D8AC;     // word
constexpr uint32_t kPlayState = 0x0C35DEB7;         // u8: what the screen shows during play
constexpr uint32_t kShownState = 0x0C35DEB8;        // u8
constexpr uint32_t kRedraw = 0x0C35DEBB;            // u8: redraw now
constexpr uint32_t kWarning = 0x0C35DEC3;           // u8: set when the warning sign is due
constexpr uint32_t kStateChanged = 0x0C35DEC0;      // u8
constexpr uint32_t kEffectWords = 0x0C35DEC4;       // two words
constexpr uint32_t kRowIndex = 0x0C35DEB4;          // u8: the row of the picture block drawn
constexpr uint32_t kPortStates = 0x0C345FA7;        // u8 per port pair: what that VMU shows (at +0)
constexpr uint32_t kPortPair = 0x0C345FA8;          // u8: which port pair is in front
constexpr uint32_t kFlagBytes = 0x0C17B60A;         // four bytes copied to a local
constexpr uint32_t kFlagMasks = 0x0C192AAC;         // u32 per flag byte
constexpr uint32_t kFlagLimits = 0x0C192958;        // float per flag byte
constexpr uint32_t kTextA = 0x0C17B610, kTextB = 0x0C17B614;

// The five stack words of a block draw: right 48, bottom 32, screen x and y 0, all pixels.
constexpr uint32_t kBlockRight = 48, kBlockBottom = 32;
constexpr uint32_t kRowBytes = 192;                 // one picture row of the block bitmaps

// A block draw with its five stack words, which stay pushed while `then` runs (as the original leaves them).
template <typename Then>
void put_block(uint32_t offset, Then then) {
    const PushedWords words{0u, 0u, 0u, kBlockBottom, kBlockRight};
    call_game(kPutStringBlock, offset, kScreen, 0u, 0u);
    then();
}
void put_block(uint32_t offset) {
    put_block(offset, [] {});
}

void show(uint32_t port) { call_game(kShowFrame, kScreen, port); }

// The warning picture: the block at the current row, the big sign, `text` at (`x`, 12) and three thresholded
// rectangles, all with their stack words left pushed until the end as in the original.
struct Rect {
    uint32_t x0, y0, x1, y1;
};
void draw_warning(uint32_t text, uint32_t x, const Rect (&rects)[3]) {
    put_block(load<uint8_t>(kRowIndex) * kRowBytes, [&] {
        const PushedWords sign{0u, 6u, 10u, 21u, 28u};
        call_game(kPutStringBlock, 18240u, kScreen, 0u, 0u);
        const PushedWords page{0u};
        call_game(kDrawText, kScreen, text, x, 12u);
        const PushedWords first{rects[0].y1};
        call_game(kThresholdRect, kScreen, rects[0].x0, rects[0].y0, rects[0].x1);
        const PushedWords second{rects[1].y1};
        call_game(kThresholdRect, kScreen, rects[1].x0, rects[1].y0, rects[1].x1);
        const PushedWords third{rects[2].y1};
        call_game(kThresholdRect, kScreen, rects[2].x0, rects[2].y0, rects[2].x1);
    });
}

}  // namespace

// match_pair_metric_fill @0C10BFF0 (screen): the VMU match screen. Skipped while the HUD hides it or no VMU with a
// screen sits in port 1 or 7. During play states 3 and 4 the warning byte is set when, for any of four flags, the
// shown player (the team's +776) has the flag's bit in its side's mask and its pair metric is within the flag's
// limit of the side's value; in state 9 when the player its byte +12 names has action 417 or 418. Every eighth frame
// or on request the bitmap is cleared and drawn for `screen`: 0 the title block, 1 the timeline, 2 the four port
// pairs (each with its own picture: the animated rows 26/27 or 28..30, the warning picture for states 7..10 and 12,
// or a blank block), 3 the banner text, 5 the text effect (after taking a changed play state), 6 the title block on
// two VMUs; 4 and others draw nothing.
void vmu_match_screen(ContextPointer context, uint32_t screen) {
    constexpr uint32_t kFlagCount = 4;
    constexpr uint32_t kLocalFlags = 24, kLocalMetric = 12, kLocalScreen = 8, kLocalRow = 4, kLocalWord = 0;
    const uint32_t ctx = context.address;
    GuestFrame frame(56);   // saved r8..r13, pr and 28 bytes of locals
    copy_bytes(frame[kLocalFlags], kFlagBytes, kFlagCount);
    store<uint32_t>(frame[kLocalScreen], screen);
    store<uint32_t>(frame[kLocalRow], 0);

    if ((load<uint16_t>(kHudFlags) & 0xFFF7) != 0) return;
    store<uint32_t>(kFrameCounter, load<uint32_t>(kFrameCounter) + 1);
    if (call_game<uint32_t>(kIsLcdDevice, 1u) == 0 && call_game<uint32_t>(kIsLcdDevice, 7u) == 0) return;

    const auto shown_player = [&] {
        const uint32_t teamIndex = load<uint8_t>(load<uint32_t>(ctx + 24) + 8);
        const uint32_t team = load<uint32_t>(ctx + 76 + 4 * teamIndex);
        return load<uint32_t>(ctx + 196 + 4 * load<uint32_t>(team + 776));
    };
    const uint32_t playState = load<uint8_t>(kPlayState);
    if (playState == 3 || playState == 4) {
        const uint32_t player = shown_player();
        const uint32_t end = frame[kLocalFlags + kFlagCount];
        store<uint32_t>(frame[kLocalWord], end);
        // Entered at its test: the safe point comes before every pass.
        for (uint32_t flag = frame[kLocalFlags]; flag < load<uint32_t>(frame[kLocalWord]); ++flag) {
            loop_back_edge(0x0C10C084);
            const uint32_t side = 4 * signed_index(load<int8_t>(player + 12));
            const uint32_t masks = load<uint32_t>(load<uint32_t>(ctx + 40) + 496 + side);
            if ((masks & load<uint32_t>(kFlagMasks + 4 * load<uint8_t>(flag))) == 0) continue;
            if (call_game<int32_t>(kPairMetric, player, static_cast<uint32_t>(load<uint8_t>(flag)),
                                   frame[kLocalMetric]) == 0) {
                continue;
            }
            const uint32_t sideValue = load<uint32_t>(ctx + 40) + 672 + 4 * signed_index(load<int8_t>(player + 12));
            float gap = load<float>(sideValue);
            gap = gap - load<float>(frame[kLocalMetric]);
            const float limit = load<float>(kFlagLimits + 4 * load<uint8_t>(flag));
            if (limit > std::fabs(gap)) store<uint8_t>(kWarning, 1);
        }
    } else if (playState == 9) {
        const uint32_t player = shown_player();
        const uint32_t named = load<uint32_t>(ctx + 196 + 4 * signed_index(load<int8_t>(player + 12)));
        const uint32_t action = load<uint32_t>(load<uint32_t>(load<uint32_t>(named + 3328) + 628));
        if (action == 417 || action == 418) store<uint8_t>(kWarning, 1);
    }

    if ((load<uint32_t>(kFrameCounter) & 7) != 0 && load<uint8_t>(kRedraw) == 0) return;
    store<uint8_t>(kRedraw, 0);
    call_game(kFillWords, kScreen, 0u);

    constexpr uint32_t kTitleBlock = 1344, kBlankBlock = 4800;
    switch (load<uint32_t>(frame[kLocalScreen])) {
        case 0:
            store<uint8_t>(kRowIndex, 7);
            put_block(kTitleBlock);
            show(1);
            show(7);
            show(13);
            show(19);
            break;
        case 1:
            call_game(kTimelineFrame);
            show(1);
            show(7);
            show(13);
            show(19);
            break;
        case 2: {
            // Port pairs 0, 2, 4, 6: ports 1 / 7, 7 / 13, ... (the pair in front shows its own picture).
            constexpr uint32_t kLocalFrontPort = 16, kLocalBackPort = 20, kLocalPair = 8, kLocalState = 0;
            store<uint32_t>(frame[kLocalBackPort], 1);
            store<uint32_t>(frame[kLocalFrontPort], 1);
            store<uint32_t>(frame[kLocalPair], 0);
            for (;;) {
                uint32_t port;
                if (load<uint8_t>(kPortPair) == load<uint32_t>(frame[kLocalPair])) {
                    const uint32_t state = load<uint8_t>(kPortStates);
                    store<uint32_t>(frame[kLocalState], state);
                    if (state == 2) {
                        const uint32_t count = load<uint32_t>(kAnimationFrame) + 1;
                        store<uint32_t>(kAnimationFrame, count);
                        const uint32_t row = (((count - 1) & 2) >> 1) + 26;
                        store<uint32_t>(frame[kLocalRow], row);
                        put_block(row * kRowBytes);
                        store<uint8_t>(kRowIndex, 26);
                    } else if (state == 4 || state == 3) {
                        if (load<int32_t>(kAnimationFrame) >= 6) {
                            store<uint32_t>(frame[kLocalRow], 30);
                            store<uint32_t>(kAnimationFrame, 0);
                        } else {
                            const int32_t count = load<int32_t>(kAnimationFrame) + 1;
                            store<int32_t>(kAnimationFrame, count);
                            store<int32_t>(frame[kLocalRow], (count - 1) / 2 + 28);
                        }
                        put_block(load<uint32_t>(frame[kLocalRow]) * kRowBytes);
                        store<uint8_t>(kRowIndex, 30);
                    } else if (state == 12) {
                        draw_warning(kTextA, 16, {{11, 7, 37, 26}, {13, 9, 35, 24}, {14, 10, 34, 23}});
                    } else if (state == 7 || state == 9 || state == 8 || state == 10) {
                        draw_warning(kTextB, 12, {{11, 7, 37, 26}, {11, 9, 37, 24}, {11, 10, 37, 23}});
                    } else {
                        put_block(kBlankBlock);
                    }
                    port = load<uint32_t>(frame[kLocalFrontPort]);
                } else {
                    put_block(kBlankBlock);
                    port = load<uint32_t>(frame[kLocalBackPort]);
                }
                show(port);
                store<uint32_t>(frame[kLocalBackPort], load<uint32_t>(frame[kLocalBackPort]) + 6);
                store<uint32_t>(frame[kLocalFrontPort], load<uint32_t>(frame[kLocalFrontPort]) + 6);
                const uint32_t pair = load<uint32_t>(frame[kLocalPair]) + 2;
                store<uint32_t>(frame[kLocalPair], pair);
                if (static_cast<int32_t>(pair) >= 8) break;
                loop_back_edge(0x0C10C23A);
            }
            break;
        }
        case 3:
            call_game(kAnimateBannerText, frame[kLocalRow], 1u);
            store<uint32_t>(frame[kLocalWord], kScreen);
            show(1);
            call_game(kShowFrame, load<uint32_t>(frame[kLocalWord]), 7u);
            break;
        case 5:
            if (load<uint8_t>(kStateChanged) != 0) {
                call_game(kPickDisplayState);
                if (load<int8_t>(kPlayState) != load<int8_t>(kShownState)) {
                    store<int8_t>(kShownState, load<int8_t>(kPlayState));
                    store<uint32_t>(kAnimationWord, 0);
                    store<uint32_t>(kAnimationFrame, 0);
                    store<uint8_t>(kStateChanged, 0);
                    store<uint32_t>(kEffectWords, 0);
                    store<uint32_t>(kEffectWords + 4, 0);
                    store<uint8_t>(kWarning, 0);
                }
            }
            call_game(kTextEffectFrame);
            store<uint32_t>(frame[kLocalWord], kScreen);
            show(1);
            call_game(kShowFrame, load<uint32_t>(frame[kLocalWord]), 7u);
            break;
        case 6:
            put_block(kTitleBlock);
            show(1);
            show(7);
            break;
        default: break;   // 4 and anything else
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C10BFF0, match_pair_metric_fill, game::match::vmu_match_screen)
