// A three-stage text animation drawn into the bitmap text buffer at
// 0C35D8B4, driven by a frame counter (0C35D8B0) and a stage byte (0C35DEBD).
//
// Stage 0 counts the caller's row from 33 up to 37 over ten frames; stage 1
// slides two copies of the 48-pixel block in from either side for 16 frames,
// holds it (with an extra character cell on odd frames), and then holds it
// without the cell up to frame 32; stage 2 hands the counter to
// match_vmu_banner_digits when asked to. What the drawn text says is not established.
#include <cstdint>

#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"
#include "match/functions.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kFrame = 0x0C35D8B0;        // s32, counted up every call
constexpr uint32_t kTextBuffer = 0x0C35D8B4;
constexpr uint32_t kStage = 0x0C35DEBD;        // u8: 0, 1, 2
constexpr uint32_t kSavedGoalSide = 0x0C35DEBC; // s8 copy of the world's goal side, taken at the end of stage 0
constexpr uint32_t kWorldGoalSide = 0x39A0;    // world record (controller +4)

constexpr uint32_t kWidth = 48, kHeight = 32;   // of the display and of a block, in dots
constexpr uint32_t kBlockPosition = 4608;      // stage 1 position (24 rows of 192)
constexpr uint32_t kRowStride = 192;

// Draws the whole block at `position`, `shift` dots to the right; `litOnly` leaves the display's dots where the
// block's are dark.
void draw_block(uint32_t position, int32_t shift = 0, int8_t litOnly = 0) {
    call::text_put_string_block(position, kTextBuffer, 0u, 0u, kWidth, kHeight, shift, 0, litOnly);
}

}  // namespace

// match_animate_banner_text: one frame of the animation; `row` is the caller's word that
// stage 0 counts up, `stage_two_enabled` (a byte) gates stage 2.
void animate_banner_text(ContextPointer context, uint32_t row, uint32_t stage_two_enabled) {
    constexpr int32_t kStageZeroFrames = 10, kSlideFrames = 16, kHoldWithCellFrames = 26, kHoldFrames = 32;
    constexpr int32_t kFirstRow = 33, kLastRow = 37;
    constexpr int32_t kSlideStep = 3, kSlideStart = 48;
    GuestFrame frame(32);    // r8..r13, pr and one local word
    const int32_t frame_count = load<int32_t>(kFrame);
    switch (load<uint8_t>(kStage)) {
        case 0:
            if (frame_count < kStageZeroFrames) {
                // The original halves with an arithmetic shift after adding the sign bit: rounding toward zero.
                store<int32_t>(row, frame_count / 2 + kFirstRow);
            } else {
                const uint32_t world = load<uint32_t>(context.address + 4);
                store<int8_t>(kSavedGoalSide, load<int8_t>(world + kWorldGoalSide));
                store<uint8_t>(kStage, 1);
                store<int32_t>(row, kLastRow);
                store<int32_t>(kFrame, 0);
            }
            draw_block(load<uint32_t>(row) * kRowStride);
            break;
        case 1:
            store<uint32_t>(frame[0], kTextBuffer);
            if (frame_count < kSlideFrames) {
                const int32_t slide = static_cast<int32_t>(static_cast<uint32_t>(frame_count) * kSlideStep);
                draw_block(kBlockPosition, kSlideStart - slide);
                const uint32_t again = load<uint32_t>(kFrame) * kSlideStep;
                draw_block(kBlockPosition, static_cast<int32_t>(again - kSlideStart), 1);
            } else if (frame_count < kHoldWithCellFrames) {
                draw_block(kBlockPosition);
                if ((load<uint32_t>(kFrame) & 1) != 0) {
                    call::bitmap_threshold_rect(kTextBuffer, 0u, 0u, kWidth, kHeight);
                }
            } else if (frame_count < kHoldFrames) {
                draw_block(kBlockPosition);
            } else {
                store<uint8_t>(kStage, 2);
                store<int32_t>(kFrame, 0);
            }
            break;
        case 2:
            if ((stage_two_enabled & 0xFF) != 0) call::match_vmu_banner_digits(frame_count);
            break;
        default: break;
    }
    store<int32_t>(kFrame, load<int32_t>(kFrame) + 1);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C10B0F6, match_animate_banner_text, game::match::animate_banner_text)
