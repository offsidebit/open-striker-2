// A text block that drops in with a damped bounce (string 18048, written into
// the text buffer at 0C35D8B4 by text_put_string_block).
//
// A frame counter at 0C35D8B0 runs to 28. For the first 16 frames the
// vertical offset is 15 * (1 - frame / 15) * sin(phase), the phase being
// (frame + 1) eighths of a turn, plus half a turn when bit 2 of the frame is
// clear; then it settles at 1 (2 from frame 20).
// From frame 28 on, and on odd frames before, the block is written with one
// layout, on even frames before 28 with another.
#include <cstdint>

#include "abi.h"
#include "libc/runtime.h"
#include "guest.h"
#include "math/fsca.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kPutStringBlock = 0x0C10CA8C;    // text_put_string_block(string, buffer, a, b, [stack] 5 words)
constexpr uint32_t kFrame = 0x0C35D8B0;             // s32 animation frame
constexpr uint32_t kTextBuffer = 0x0C35D8B4;
constexpr uint32_t kSettled = 0x0C35DEC0;           // u8, 1 once the bounce is over
constexpr uint32_t kShownFrame = 0x0C35DEC4;        // s32: the frame last animated
constexpr uint32_t kOffset = 0x0C35DEC8;            // s32 vertical offset
constexpr uint32_t kString = 18048;

constexpr int32_t kLastFrame = 28, kBounceFrames = 16, kSettleLate = 20;
constexpr float kAmplitude = 15.0f;                 // also the damping length in frames
constexpr uint32_t kAngleStep = 1u << 13;           // 1/8 turn per frame
constexpr uint32_t kHalfTurn = 0x8000;

}  // namespace

// match_bounce_text_step: one frame of the animation.
void bounce_text_step() {
    // Saved r12, r13, pr and two locals (the sine and cosine).
    GuestFrame frame(20);
    if (load<int32_t>(kFrame) < kLastFrame) {
        store<int32_t>(kShownFrame, load<int32_t>(kFrame));
        if (load<int32_t>(kFrame) < kBounceFrames) {
            const int32_t now = load<int32_t>(kFrame);
            uint32_t angle = (static_cast<uint32_t>(now) + 1) * kAngleStep;
            if ((static_cast<uint32_t>(now) & 4) == 0) angle += kHalfTurn;
            const math::SineCosine wave = math::fsca_sin_cos(angle & 0xFFFF);
            store<float>(frame[0], wave.sin);
            store<float>(frame[4], wave.cos);
            const float damping = 1.0f - static_cast<float>(load<int32_t>(kFrame)) / kAmplitude;
            store<uint32_t>(kOffset, op_ftrc(damping * wave.sin * kAmplitude));
        } else {
            store<uint8_t>(kSettled, 1);
            store<int32_t>(kOffset, load<int32_t>(kFrame) >= kSettleLate ? 2 : 1);
        }
    }

    store<uint32_t>(kFrame, load<uint32_t>(kFrame) + 1);
    const uint32_t row = load<uint32_t>(kOffset) + 10;
    const uint32_t shown = load<uint32_t>(kShownFrame);
    const bool steady = load<int32_t>(kFrame) >= kLastFrame || (load<int32_t>(kFrame) & 1) != 0;

    // Five stack arguments, the first (lowest) pushed last. Their meaning in
    // text_put_string_block is not established; the values are the original's.
    constexpr uint32_t kFirstSteady = 20, kFirstAlternate = 40, kSecond = 20;
    GuestFrame arguments(20);
    store<uint32_t>(arguments[0], steady ? kFirstSteady : kFirstAlternate);
    store<uint32_t>(arguments[4], kSecond);
    store<uint32_t>(arguments[8], shown);
    store<uint32_t>(arguments[12], row);
    store<uint32_t>(arguments[16], 0);
    call_game(kPutStringBlock, kString, kTextBuffer, steady ? 0u : 20u, 0u);
}

// match_grow_text_step: the same text block growing in instead (callers use one or
// the other). Up to frame 6 the shown frame is twice the frame and the
// offset half of it; up to frame 20 they are frame + 6 and frame / 3 (the
// game's float division), the block counting as settled from frame 14. The
// block is written as in bounce_text_step, its row offset by 6 and the
// alternate layout used on frames with bit 1 clear.
void grow_text_step() {
    constexpr int32_t kDoubleUntil = 6, kGrowUntil = 20, kSettleFrame = 14;
    constexpr int32_t kShownLead = 6, kOffsetDivisor = 3, kRowOffset = 6;
    GuestFrame frame(16);    // r13, r12, r11 and pr
    const int32_t now = load<int32_t>(kFrame);
    if (now < kDoubleUntil) {
        store<uint32_t>(kShownFrame, static_cast<uint32_t>(now) * 2);
        store<int32_t>(kOffset, load<int32_t>(kFrame) / 2);
    } else if (now < kGrowUntil) {
        store<int32_t>(kShownFrame, now + kShownLead);
        store<int32_t>(kOffset, game_div(load<int32_t>(kFrame), kOffsetDivisor));
        if (load<int32_t>(kFrame) >= kSettleFrame) store<uint8_t>(kSettled, 1);
    }

    const int32_t next = load<int32_t>(kFrame) + 1;
    store<int32_t>(kFrame, next);
    const uint32_t row = load<uint32_t>(kOffset) + kRowOffset;
    const uint32_t shown = load<uint32_t>(kShownFrame);
    const bool steady = next >= kGrowUntil || (load<uint32_t>(kFrame) & 2) != 0;

    constexpr uint32_t kFirstSteady = 20, kFirstAlternate = 40, kSecond = 20;
    GuestFrame arguments(20);
    store<uint32_t>(arguments[0], steady ? kFirstSteady : kFirstAlternate);
    store<uint32_t>(arguments[4], kSecond);
    store<uint32_t>(arguments[8], shown);
    store<uint32_t>(arguments[12], row);
    store<uint32_t>(arguments[16], 0);
    call_game(kPutStringBlock, kString, kTextBuffer, steady ? 0u : 20u, 0u);
}

namespace {

constexpr uint32_t kMirrorRows = 0x0C10C6FC;        // bitmap_mirror_rows(buffer)
constexpr uint32_t kBounceStep = 0x0C10B70A;        // match_bounce_text_step()
constexpr uint32_t kGrowStep = 0x0C10B816;          // match_grow_text_step()
constexpr uint32_t kScreen = 0x0C35DEB7;            // u8: the text screen shown
constexpr uint32_t kScreenMode = 0x0C35DEC1;        // u8: bit 0 mirrors the rows; screen 15 also uses it as a mode
constexpr uint32_t kScreenShown = 0x0C35DEC3;       // s8: 0 shows the plain block on screens 3, 4 and 9
constexpr uint32_t kScreenFrames = 0x0C35D8AC;      // u32: frames the screen has been shown
constexpr uint32_t kScreenRows = 0x0C19A4B8;        // u8 per screen: first image ("row") of its text
constexpr uint32_t kRowSteps = 0x0C17B5F4;          // u8 per two frames: row steps of screens 13 and 14
constexpr uint32_t kRowBytes = 48;                  // the block of one text row (timeline)
constexpr uint32_t kImageBytes = 192;               // one VMU LCD frame: 48 x 32 dots, one bit per dot
constexpr uint32_t kPlainBlock = 1344;

// Writes `string` into the text buffer with the five words the block takes on
// the stack, in the order the original pushes them.
void put_block(uint32_t string, uint32_t a, uint32_t b, uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3,
               uint32_t w4) {
    const PushedWords words{w0, w1, w2, w3, w4};
    call_game(kPutStringBlock, string, kTextBuffer, a, b);
}

// A row of the screen's text: the whole-screen image number `row` of the text bank.
void put_row(uint32_t row) { put_block(kImageBytes * row, 0, 0, 0, 0, 0, 32, 48); }

uint32_t screen_row(uint32_t screen) { return load<uint8_t>(kScreenRows + (screen & 0xFF)); }

// The opening of the string 18048 block, `step` frames into it: it widens in
// five stages (the last one holding). The block counts as settled after the
// second stage (`settleEarly`) or after the fourth.
void open_block(uint32_t step, bool settleEarly) {
    if (step < 2) {
        put_block(kString, 0, 0, 0, 12 - step, step, 20, 20);
    } else if (step < 4) {
        put_block(kString, 0, 20, 0, 12 - 2 * step, 2 * step + 8, 32, 12);
        if (settleEarly) store<uint8_t>(kSettled, 1);
    } else if (step < 6) {
        put_block(kString, 12, 20, 0, 12 - 3 * step, 3 * step + 10, 30, 22);
    } else if (step < 8) {
        put_block(kString, 22, 20, 0, 2 * step - 12, 3 * step + 12, 28, 30);
        if (!settleEarly) store<uint8_t>(kSettled, 1);
    } else {
        put_block(kString, 22, 20, 0, 4, 36, 28, 30);
    }
}

// The text buffer gets string blocks written with five words on the stack;
// the timeline below leaves each set of words pushed while it writes the next
// block, as the original does.
void put_string(uint32_t string, uint32_t a, uint32_t b) { call_game(kPutStringBlock, string, kTextBuffer, a, b); }

// The scroll position of the timeline rows: the screen frames modulo 48.
uint32_t scroll() {
    return static_cast<uint32_t>(game_mod(load<int32_t>(kScreenFrames), static_cast<int32_t>(kRowBytes)));
}

// Both scrolling rows, for both halves of the scroll cycle.
void put_scrolling_rows() {
    const PushedWords first{0, 0, scroll(), 4, 48};
    put_string(0, 0, 0);
    const PushedWords second{0, 28, scroll(), 32, 48};
    put_string(0, 0, 28);
    const PushedWords third{0, 0, scroll() - kRowBytes, 4, 48};
    put_string(0, 0, 0);
    const PushedWords fourth{0, 28, scroll() - kRowBytes, 32, 48};
    put_string(0, 0, 28);
}

}  // namespace

// match_vmu_text_effect_frame: one frame of the text screen (0C35DEB7) on the
// VMU display. Screen 15 runs the bouncing (mode byte 0 or 1) or growing
// (2 or more) text block, mirrored for modes 0 and 2. The other screens write
// rows of their text (rows from 0C19A4B8) as the frame counter at 0C35D8B0
// advances, settling (0C35DEC0) at the end:
//   * screen 0: half a row per frame for 5 frames, then row + 2;
//   * screens 13 and 14: the row steps of 0C17B5F4 for 7 frames, then row + 1;
//   * screens 6 and 9 (9 only while 0C35DEC3 is set, and 3 and 4 likewise):
//     half a row per frame up to frame 6, row + 2 at frame 6, then the string
//     18048 block opening (see open_block), mirrored when the mode's bit 0 is
//     set; the frame counter then advances;
//   * other screens: half a row per frame for 6 frames, then row + 2.
// Every frame counts in 0C35D8AC.
void vmu_text_effect_frame() {
    constexpr uint32_t kFrameBytes = 36;   // six saved registers, pr and two words of locals
    constexpr uint8_t kBlockScreen = 15;
    constexpr int32_t kStepFrames = 7;     // frame 7 is step 0 of the opening

    {
        GuestFrame frame(kFrameBytes);
        const uint32_t screen = load<uint8_t>(kScreen);
        const auto frames = [] { return load<int32_t>(kFrame); };
        const auto advance_frame = [] { store<int32_t>(kFrame, load<int32_t>(kFrame) + 1); };
        const auto mirror_if_set = [] {
            if ((load<uint8_t>(kScreenMode) & 1) != 0) call_game(kMirrorRows, kTextBuffer);
        };

        if (screen == kBlockScreen) {
            switch (load<uint8_t>(kScreenMode)) {
            case 0:
                call_game(kBounceStep);
                call_game(kMirrorRows, kTextBuffer);
                break;
            case 1:
                call_game(kBounceStep);
                break;
            case 2:
                call_game(kGrowStep);
                call_game(kMirrorRows, kTextBuffer);
                break;
            default:
                call_game(kGrowStep);
                break;
            }
        } else if (screen == 0 || screen == 13 || screen == 14 || (screen != 6 && screen != 9 && screen != 3 &&
                                                                     screen != 4)) {
            // The row screens: the counter runs for a few frames, then the last row stays.
            const int32_t counter = frames();
            uint32_t row;
            if (screen == 0) {
                if (counter < 5) {
                    store<int32_t>(kFrame, frames() + 1);
                    row = screen_row(screen) + static_cast<uint32_t>((frames() - 1) / 2);
                } else {
                    store<uint8_t>(kSettled, 1);
                    store<int32_t>(kFrame, 0);
                    row = screen_row(load<uint8_t>(kScreen)) + 2;
                }
            } else if (screen == 13 || screen == 14) {
                if (counter < 7) {
                    store<int32_t>(kFrame, frames() + 1);
                    row = screen_row(screen) + load<uint8_t>(kRowSteps + static_cast<uint32_t>((frames() - 1) / 2));
                } else {
                    store<int32_t>(kFrame, 0);
                    row = screen_row(load<uint8_t>(kScreen)) + 1;
                    store<uint8_t>(kSettled, 1);
                }
            } else {
                if (counter < 6) {
                    store<int32_t>(kFrame, frames() + 1);
                    row = screen_row(screen) + static_cast<uint32_t>((frames() - 1) / 2);
                } else {
                    const uint32_t first = screen_row(screen);
                    store<uint8_t>(kSettled, 1);
                    row = first + 2;
                }
            }
            put_row(row);
        } else if ((screen == 9 || screen == 3 || screen == 4) && load<int8_t>(kScreenShown) == 0) {
            put_block(kPlainBlock, 0, 0, 0, 0, 0, 32, 48);
        } else {
            // Screens 6, 9, 3 and 4.
            const int32_t counter = frames();
            if (counter <= 6) {
                put_row(screen_row(screen) + static_cast<uint32_t>(counter == 6 ? 2 : counter / 2));
            } else {
                open_block(static_cast<uint8_t>(counter - kStepFrames), screen == 6);
                mirror_if_set();
            }
            advance_frame();
        }
    }
    store<uint32_t>(kScreenFrames, load<uint32_t>(kScreenFrames) + 1);
}

// match_vmu_timeline_frame: one frame of the timed text screen, by the screen
// frame count (0C35D8AC, counted here every frame):
//   * below frame 278: the timeline of 0C17B5F8 (two bytes per entry: start
//     frame, first row) - for the 6 frames from an entry's start its rows are
//     written (half a row per frame) and the next entry becomes current at the
//     last of them; the two scrolling rows follow. Outside an entry, frames
//     below 5 and above 268 scroll the rows in or out, and the frames between
//     show the four fixed rows and a fifth one leading the scroll;
//   * frames 283..306: block 960 drawn growing with the counter at 0C35D8B0
//     (shrinking from 12);
//   * from frame 307: the counter restarts at frame 346; up to frame 312 it is
//     held at zero, then block 1152 is drawn with it, opening in three parts
//     from frame 346;
//   * frame 360 restarts the timeline.
void vmu_timeline_frame() {
    constexpr uint32_t kFrameBytes = 36;              // six saved registers, pr and two words of locals
    constexpr uint32_t kTimelineEntry = 0x0C35DEBA;   // u8: the current timeline entry
    constexpr uint32_t kTimeline = 0x0C17B5F8;        // two bytes per entry: start frame, first row
    constexpr uint32_t kDrawBlock = 0x0C10C73E;       // vmu_screen_dissolve(block, buffer, size, flag)
    constexpr int32_t kRestart = 360, kClosingStart = 278, kGrowStart = 283, kOpenStart = 307;
    constexpr int32_t kCounterRestart = 346, kCounterHeld = 312, kEntryLast = 5;
    constexpr int32_t kScrollInEnd = 5, kScrollOutStart = 268;
    constexpr uint32_t kRowBlockBytes = 192;          // a row of the timeline text
    constexpr uint32_t kGrowBlock = 960, kOpenBlock = 1152;
    constexpr int32_t kGrowFrames = 12;

    const auto now = [] { return load<int32_t>(kScreenFrames); };
    const auto counter = [] { return load<int32_t>(kFrame); };
    const auto advance_counter = [] { store<int32_t>(kFrame, load<int32_t>(kFrame) + 1); };
    {
        GuestFrame frame(kFrameBytes);
        const int32_t frames = now();
        if (frames >= kRestart) {
            store<int32_t>(kFrame, 0);
            store<int32_t>(kScreenFrames, 0);
            store<uint8_t>(kTimelineEntry, 0);
        } else if (frames >= kClosingStart) {
            const int32_t shown = counter();
            if (frames < kOpenStart) {
                if (frames >= kGrowStart) {
                    if (shown < kGrowFrames) {
                        call_game(kDrawBlock, kGrowBlock, kTextBuffer, static_cast<uint32_t>(shown), 0u);
                    } else {
                        const uint32_t size = static_cast<uint32_t>(2 * kGrowFrames - shown);
                        call_game(kDrawBlock, kGrowBlock, kTextBuffer, size, 1u);
                    }
                    advance_counter();
                }
            } else {
                if (frames == kCounterRestart) store<int32_t>(kFrame, 0);
                if (now() <= kCounterHeld) {
                    store<int32_t>(kFrame, 0);
                } else {
                    const uint32_t size = static_cast<uint32_t>(counter());
                    if (now() >= kCounterRestart) {
                        const PushedWords first{0, 0, 0 - 4 * size, 10, 48};
                        put_string(kOpenBlock, 0, 0);
                        const PushedWords second{0, 10, 4 * static_cast<uint32_t>(counter()), 20, 48};
                        put_string(kOpenBlock, 0, 10);
                        const PushedWords third{0, 20, 0 - 4 * static_cast<uint32_t>(counter()), 32, 48};
                        put_string(kOpenBlock, 0, 20);
                    } else {
                        call_game(kDrawBlock, kOpenBlock, kTextBuffer, size, 0u);
                    }
                }
                advance_counter();
            }
        } else {
            const uint32_t entry = kTimeline + 2 * load<uint8_t>(kTimelineEntry);
            const int32_t start = load<uint8_t>(entry);
            const uint32_t at = static_cast<uint32_t>(frames);
            if (frames >= start && frames <= start + kEntryLast) {
                const int32_t halfFrames = (frames - load<uint8_t>(entry)) / 2;
                const uint32_t row = static_cast<uint32_t>(halfFrames) + load<uint8_t>(entry + 1);
                const PushedWords words{0, 4, 0, 28, 48};
                put_string(kRowBlockBytes * row, 0, 4);
                put_scrolling_rows();
                const uint32_t current = kTimeline + 2 * load<uint8_t>(kTimelineEntry);
                if (now() == load<uint8_t>(current) + kEntryLast) {
                    store<int8_t>(kTimelineEntry, static_cast<int8_t>(load<int8_t>(kTimelineEntry) + 1));
                }
            } else if (frames < kScrollInEnd) {
                const auto later = [&] { return static_cast<uint32_t>(now()); };
                const PushedWords first{0, at - 4, static_cast<uint32_t>(game_mod(frames, 48)), 4, 48};
                put_string(0, 0, 0);
                const PushedWords second{0, 32 - later(), scroll(), 32, 48};
                put_string(0, 0, 28);
                const PushedWords third{0, later() - 4, scroll() - kRowBytes, 4, 48};
                put_string(0, 0, 0);
                const PushedWords fourth{0, 32 - later(), scroll() - kRowBytes, 32, 48};
                put_string(0, 0, 28);
            } else if (frames > kScrollOutStart) {
                const auto later = [&] { return static_cast<uint32_t>(now()); };
                const PushedWords first{0, kScrollOutStart - at, static_cast<uint32_t>(game_mod(frames, 48)), 4, 48};
                put_string(0, 0, 0);
                const PushedWords second{0, later() - 240, scroll(), 32, 48};
                put_string(0, 0, 28);
                const PushedWords third{0, kScrollOutStart - later(), scroll() - kRowBytes, 4, 48};
                put_string(0, 0, 0);
                const PushedWords fourth{0, later() - 240, scroll() - kRowBytes, 32, 48};
                put_string(0, 0, 28);
            } else {
                for (uint32_t row = 0; row < 4; ++row) {
                    const PushedWords words{0, 4, kRowBytes * (row + 1) - static_cast<uint32_t>(now()), 28, 48};
                    put_string(kRowBlockBytes * row, 0, 4);
                }
                const PushedWords words{0, 4, 5 * kRowBytes - static_cast<uint32_t>(now()), 28, 39};
                put_string(kRowBlockBytes * 4, 0, 4);
                put_scrolling_rows();
            }
        }
    }
    store<int32_t>(kScreenFrames, now() + 1);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C10B70A, match_bounce_text_step, game::match::bounce_text_step)
VS2_GAME_FUNCTION(0x0C10B816, match_grow_text_step, game::match::grow_text_step)
VS2_GAME_FUNCTION(0x0C10B270, match_vmu_timeline_frame, game::match::vmu_timeline_frame)
VS2_GAME_FUNCTION(0x0C10B8D8, match_vmu_text_effect_frame, game::match::vmu_text_effect_frame)
