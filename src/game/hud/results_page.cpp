// The results page of the attract mode's results scene (match_scene_10_results): its grid of 32 lines drawn on
// sprite layer 5 in four blocks of eight, block by block on a fixed timeline, and the layer's slide.
//
// The routine is called only from match_scene_10_results, which the scene jump at 0C0A4DB6 enters with FPSCR.SZ = 0
// and which does not change the FPU mode; the original's float moves (its save of fr15 included) assume single
// moves.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kDrawCell = 0x0C10A76E;        // hud_draw_results_cell(table, index, shown, block)
constexpr uint32_t kGridLayer = 5;

// Draws the lines first..last-1 of the grid in column `shown` of block `block`.
void draw_cells(uint32_t page, int32_t first, int32_t last, uint32_t shown, int32_t block) {
    for (int32_t index = first; index < last; ++index) {
        call_game(kDrawCell, page, index, shown, static_cast<uint32_t>(block));
    }
}

// Lines first..last-1 move from one block to the next: each is drawn hidden in block -1 and shown in block 0.
void draw_moving_cells(uint32_t page, int32_t first, int32_t last) {
    for (int32_t index = first; index < last; ++index) {
        call_game(kDrawCell, page, index, 0u, -1u);
        call_game(kDrawCell, page, index, 1u, 0u);
    }
}

}  // namespace

// hud_draw_results_page(page, frame): on the scene's frame `frame` the page does its step of the timeline:
//   120   the two frame sprites (20900 at (5, 8), 20898 at (7, 13), sprite_layer_alloc), lines 24..31 shown in
//         block 0 and 16..23 in block -1;
//   488   lines 24..31 hidden, 16..23 moved, 8..15 shown in block -1;
//   856   lines 16..23 hidden, 8..15 moved, 0..7 shown in block -1;
//   1224  lines 8..15 hidden, 0..7 moved;
//   1464  lines 0..7 hidden and the two frame sprites removed (sprite_layer_free_at_position);
//   360, 728, 1096  the slide starts: 129 frames (+152) from offset 0 (+156).
// Then, on every frame, the slide count goes down by one; while it is
// positive the layer is placed at (0, offset) with the offset cut to 16 bits, and the offset goes down by one; once
// it has run out the layer's offset is cleared (sub_0c122e2a, a tail call). The layer's words are set to
// (0, 4, 10, 7) first.
void draw_results_page(uint32_t page, int32_t frame) {
    constexpr uint32_t kSetLayerWords = 0x0C122E6A;   // sprite_layer_set_words(layer, a, b, c; d on the stack)
    constexpr uint32_t kSpriteAlloc = 0x0C122798;     // sprite_layer_alloc(layer, x, y, frame)
    constexpr uint32_t kSpriteFree = 0x0C12287C;      // sprite_layer_free_at_position(layer, x, y, frame)
    constexpr uint32_t kSetLayerOffset = 0x0C122DDE;  // sprite_layer_set_offset(layer, x, y)
    constexpr uint32_t kClearLayerOffset = 0x0C122E2A;   // sub_0c122e2a(layer): offset back to (0, 0)
    constexpr uint32_t kPageSlideFrames = 152;   // u32
    constexpr uint32_t kPageSlideOffset = 156;   // float
    constexpr uint32_t kSlideLength = 129;
    constexpr uint32_t kFrameLayer = 0;
    constexpr uint32_t kTopFrame = 20900, kTopX = 5, kTopY = 8;
    constexpr uint32_t kSideFrame = 20898, kSideX = 7, kSideY = 13;
    constexpr int32_t kBlockShown = 0, kBlockLeaving = -1;
    // Six saved registers, fr15, pr and the frame number.
    constexpr uint32_t kFrameBytes = 36;
    gfx::vector_unit::require_single_moves("hud_draw_results_page entered with FPSCR.SZ=1");

    {
        const GuestFrame guestFrame(kFrameBytes);
        {
            const PushedWords pushed{7};
            call_game(kSetLayerWords, kGridLayer, 0u, 4u, 10u);
        }
        switch (frame) {
            case 60: break;
            case 120:
                call_game(kSpriteAlloc, kFrameLayer, kTopX, kTopY, kTopFrame);
                call_game(kSpriteAlloc, kFrameLayer, kSideX, kSideY, kSideFrame);
                draw_cells(page, 24, 32, 1, kBlockShown);
                draw_cells(page, 16, 24, 1, kBlockLeaving);
                break;
            case 360:
            case 728:
            case 1096:
                store<uint32_t>(page + kPageSlideFrames, kSlideLength);
                store<float>(page + kPageSlideOffset, 0.0f);
                break;
            case 488:
                draw_cells(page, 24, 32, 0, kBlockShown);
                draw_moving_cells(page, 16, 24);
                draw_cells(page, 8, 16, 1, kBlockLeaving);
                break;
            case 856:
                draw_cells(page, 16, 24, 0, kBlockShown);
                draw_moving_cells(page, 8, 16);
                draw_cells(page, 0, 8, 1, kBlockLeaving);
                break;
            case 1224:
                draw_cells(page, 8, 16, 0, kBlockShown);
                draw_moving_cells(page, 0, 8);
                break;
            case 1464:
                draw_cells(page, 0, 8, 0, kBlockShown);
                call_game(kSpriteFree, kFrameLayer, kTopX, kTopY, kTopFrame);
                call_game(kSpriteFree, kFrameLayer, kSideX, kSideY, kSideFrame);
                break;
            default: break;
        }

        const int32_t slideLeft = static_cast<int32_t>(load<uint32_t>(page + kPageSlideFrames)) - 1;
        store<int32_t>(page + kPageSlideFrames, slideLeft);
        if (slideLeft > 0) {
            const int32_t offset = static_cast<int16_t>(op_ftrc(load<float>(page + kPageSlideOffset)));
            g_cpu.fpul = static_cast<uint32_t>(offset);
            call_game(kSetLayerOffset, kGridLayer, 0.0f, static_cast<float>(offset));
            store<float>(page + kPageSlideOffset, load<float>(page + kPageSlideOffset) - 1.0f);
            return;
        }
    }
    tail_call_game(kClearLayerOffset, kGridLayer);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C10A48A, hud_draw_results_page, game::hud::draw_results_page)
