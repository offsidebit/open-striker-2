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
#include "guest.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kFrame = 0x0C35D8B0;        // s32, counted up every call
constexpr uint32_t kTextBuffer = 0x0C35D8B4;
constexpr uint32_t kStage = 0x0C35DEBD;        // u8: 0, 1, 2
constexpr uint32_t kSavedGoalSide = 0x0C35DEBC; // s8 copy of the world's goal side, taken at the end of stage 0
constexpr uint32_t kWorldGoalSide = 0x39A0;    // world record (controller +4)

constexpr uint32_t kDrawBlock = 0x0C10CA8C;    // text_put_string_block(position, buffer, 0, 0; five stack words)
constexpr uint32_t kDrawCell = 0x0C10C890;     // bitmap_threshold_rect(buffer, 0, 0, 48; one stack word)
constexpr uint32_t kStageTwo = 0x0C10AC64;     // match_vmu_banner_digits(frame)

// Stack words of a block draw: two constants (presumably its size), a
// horizontal shift, a zero, and a flag.
constexpr int32_t kBlockWord0 = 48, kBlockWord1 = 32;
constexpr int32_t kCellWord0 = 32, kCellArgument = 48;
constexpr uint32_t kBlockPosition = 4608;      // stage 1 position (24 rows of 192)
constexpr uint32_t kRowStride = 192;

// Pushes the five stack words (left in place: a draw made inside `then` sees
// them above its own, as in the original) and draws the block.
template <typename Then>
void draw_block(uint32_t position, int32_t shift, int32_t flag, Then then) {
    GuestFrame arguments(20);
    store<int32_t>(arguments[0], kBlockWord0);
    store<int32_t>(arguments[4], kBlockWord1);
    store<int32_t>(arguments[8], shift);
    store<int32_t>(arguments[12], 0);
    store<int32_t>(arguments[16], flag);
    call_game(kDrawBlock, position, kTextBuffer, 0u, 0u);
    then();
}

void draw_block(uint32_t position, int32_t shift = 0, int32_t flag = 0) {
    draw_block(position, shift, flag, [] {});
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
                draw_block(kBlockPosition, kSlideStart - slide, 0, [] {
                    const uint32_t again = load<uint32_t>(kFrame) * kSlideStep;
                    draw_block(kBlockPosition, static_cast<int32_t>(again - kSlideStart), 1);
                });
            } else if (frame_count < kHoldWithCellFrames) {
                draw_block(kBlockPosition);
                if ((load<uint32_t>(kFrame) & 1) != 0) {
                    GuestFrame arguments(4);
                    store<int32_t>(arguments[0], kCellWord0);
                    call_game(kDrawCell, kTextBuffer, 0u, 0u, kCellArgument);
                }
            } else if (frame_count < kHoldFrames) {
                draw_block(kBlockPosition);
            } else {
                store<uint8_t>(kStage, 2);
                store<int32_t>(kFrame, 0);
            }
            break;
        case 2:
            if ((stage_two_enabled & 0xFF) != 0) call_game(kStageTwo, frame_count);
            break;
        default: break;
    }
    store<int32_t>(kFrame, load<int32_t>(kFrame) + 1);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C10B0F6, match_animate_banner_text, game::match::animate_banner_text)
