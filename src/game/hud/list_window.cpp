// The bracket the memory-card screens (vmu_screen_draw_list and its sibling) put around their rows: before them a
// TA header word with parameter 0 and a flush of all five display lists for the screen's window, after them a
// header word with parameter 2.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kWriteHeader = 0x0C026150;     // ta_write_header_word(unused, param)
constexpr uint32_t kFlushLists = 0x0C0260D0;      // ta_flush_lists_by_mask(a, b, c, d, [stack] mask)
constexpr uint32_t kHeaderUnused = 15;            // the first argument the header writer ignores
constexpr uint32_t kAllLists = 15;

}  // namespace

// hud_open_list_window: opens the list window (a, b, c, d) - the callers pass (0, 4, 39, 12): writes the header word
// with parameter 0, then flushes the lists of mask 15 with the four values (the mask as the stacked fifth argument).
void open_list_window(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    constexpr uint32_t kOpenParam = 0;
    // Saved pr and 20 bytes of locals (the four values and the mask).
    GuestFrame frame(24);
    call_game(kWriteHeader, kHeaderUnused, kOpenParam);
    PushedWords mask{kAllLists};
    call_game(kFlushLists, a, b, c, d);
}

// hud_close_list_window: closes the list window: the header word with parameter 2 (a tail call).
void close_list_window() {
    constexpr uint32_t kCloseParam = 2;
    tail_call_game(kWriteHeader, kHeaderUnused, kCloseParam);
}

// hud_draw_list_header: the header of the list on grid row `row` (8 units a row, the row converted as an unsigned
// value): five half-transparent backdrops (sprite 17858, two units high) under five labels (20585, 20586, 20587, 20588
// and 20584). Their depths follow sprite layer 0's scale, which is read again before every sprite: 0.85 of it for the
// backdrops, 0.8 for the labels.
void draw_list_header(uint32_t row) {
    constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(sprite, x, y, sx, sy, z, alpha)
    constexpr uint32_t kLayerScale = 0x0C122638;        // sprite_layer_get_scale(layer) -> float
    constexpr uint32_t kHeaderLayer = 0;
    constexpr uint32_t kBackdrop = 17858;
    constexpr float kRowHeight = 8.0f;
    constexpr float kBackdropDepth = 0x1.b33332p-1f;     // 0.85 as the game stores it (0x3F599999)
    constexpr float kLabelDepth = 0x1.999998p-1f;        // 0.8 (0x3F4CCCCC)
    constexpr float kBackdropHeight = 2.0f, kBackdropAlpha = 0.5f, kLabelScale = 1.0f, kLabelAlpha = 1.0f;
    struct Column {
        float backdropX, backdropWidth;
        uint32_t label;
        float labelX;
    };
    constexpr Column kColumns[] = {
        {40.0f, 26.0f, 20585, 120.0f}, {264.0f, 14.0f, 20586, 272.0f}, {392.0f, 7.0f, 20587, 392.0f},
        {456.0f, 8.0f, 20588, 472.0f}, {528.0f, 8.0f, 20584, 528.0f},
    };
    // Saved r11..r13, fr12..fr15, pr and a local (the row).
    GuestFrame frame(36);
    const auto scaled_depth = [&](float factor) { return call_game<float>(kLayerScale, kHeaderLayer) * factor; };
    // float(row) as the original converts it: signed, then 2^32 added for a negative word.
    float rowValue = static_cast<float>(static_cast<int32_t>(row));
    if (static_cast<int32_t>(row) < 0) rowValue = rowValue + 0x1p+32f;
    const float y = rowValue * kRowHeight;
    for (const Column& column : kColumns) {
        const float backdropDepth = scaled_depth(kBackdropDepth);
        call_game(kDrawSpriteAlpha, kBackdrop, column.backdropX, y, column.backdropWidth, kBackdropHeight,
                  backdropDepth, kBackdropAlpha);
        const float labelDepth = scaled_depth(kLabelDepth);
        call_game(kDrawSpriteAlpha, column.label, column.labelX, y, kLabelScale, kLabelScale, labelDepth,
                  kLabelAlpha);
    }
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0ED0B2, hud_open_list_window, game::hud::open_list_window)
VS2_GAME_FUNCTION(0x0C0ED0E2, hud_close_list_window, game::hud::close_list_window)
VS2_GAME_FUNCTION(0x0C11A9B8, hud_draw_list_header, game::hud::draw_list_header)
