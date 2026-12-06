// The statistics panels of the match end screens: hud_draw_stats_panels draws one of eight fixed panel sets (sprites
// placed from the layout table, or a list of numbered text panels), hud_draw_numbered_panel draws one text panel in
// the proportional sprite font, and hud_draw_side_panel draws a side's panel with its team statistics row.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "gfx/sprite_layout.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kSpriteAlloc = 0x0C122798;        // sprite_layer_alloc(layer, x, y, frame) -> sprite or 0
constexpr uint32_t kFreeAtPosition = 0x0C12287C;     // sprite_layer_free_at_position(layer, x, y, frame)
constexpr uint32_t kFreeLayer26 = 0x0C0E8D92;        // sprite_layer_free_at_position_26_thunk(layer)
constexpr uint32_t kAllocFromTable = 0x0C0EBF22;     // hud_alloc_sprite_from_table(x, y, index)
constexpr uint32_t kTeamStatsPanel = 0x0C0EB610;     // hud_draw_team_stats_panel(row, code, code, mode, ...)
constexpr uint32_t kNumberedPanel = 0x0C0EB1A0;      // hud_draw_numbered_panel(panel)

constexpr uint32_t kCtxOptions = 12;                 // context: options block (+10 the active side byte)
constexpr uint32_t kOptionsSide = 10;

// Byte +4 of a layout entry is the frame's width, +5 its height.
uint32_t width_of(uint32_t frame) { return load<uint8_t>(sprite_layout(frame) + 4); }
uint32_t height_of(uint32_t frame) { return load<uint8_t>(sprite_layout(frame) + 5); }

uint32_t alloc(uint32_t layer, int32_t x, int32_t y, uint32_t frame) {
    return call_game<uint32_t>(kSpriteAlloc, layer, static_cast<uint32_t>(x), static_cast<uint32_t>(y), frame);
}

// The panel sets of hud_draw_stats_panels; each is a separate routine the dispatcher branches back to.
constexpr uint32_t kPanelLayer = 1;

void draw_set_0() {
    GuestFrame frame(8);  // r13 and pr
    alloc(kPanelLayer, 9, 16, 19031);
    alloc(kPanelLayer, 9, 22, 19116);
    alloc(kPanelLayer, 9, 27, 19034);
}

void draw_set_5() {
    GuestFrame frame(8);  // r13 and pr
    alloc(kPanelLayer, 9, 20, 19121);
    alloc(kPanelLayer, static_cast<int32_t>(width_of(19121) + 9), 20, 19122);
    alloc(kPanelLayer, 9, 26, 19063);
}

// Kinds 1-4: the list of 24-byte numbered panels at 0C199C94[kind], ended by a word -1.
void draw_numbered_list(uint32_t kind) {
    constexpr uint32_t kPanelLists = 0x0C199C94, kPanelBytes = 24, kListEnd = 0xFFFFFFFF;
    GuestFrame frame(8);  // r13 and pr
    uint32_t panel = load<uint32_t>(kPanelLists + 4 * kind);
    while (load<uint32_t>(panel) != kListEnd) {
        loop_back_edge(0x0C0EB398);
        call_game(kNumberedPanel, panel);
        panel += kPanelBytes;
    }
}

void draw_set_6() {
    GuestFrame frame(20);  // r11-r13, pr and a local word
    const uint32_t title = sprite_layout(2734);  // frame 19118
    store<uint32_t>(frame[0], title);
    const int32_t titleHeight = static_cast<int32_t>(load<uint8_t>(title + 5));
    int32_t y = (60 - titleHeight - titleHeight / 2 - static_cast<int32_t>(height_of(2733))) / 2;
    alloc(kPanelLayer, 20, y, 19118);
    alloc(kPanelLayer, 30, y, 19033);
    y += static_cast<int32_t>(height_of(2649));
    alloc(kPanelLayer, 35, y, 19032);
    y += static_cast<int32_t>(height_of(2648));
    y += static_cast<int32_t>(load<uint8_t>(load<uint32_t>(frame[0]) + 5)) / 2;
    alloc(kPanelLayer, 6, y, 19117);
    store<uint32_t>(frame[0], static_cast<uint32_t>(y + 5));
    alloc(kPanelLayer, 17, y + 5, 19024);
    alloc(kPanelLayer, static_cast<int32_t>(width_of(2640) + 17), static_cast<int32_t>(load<uint32_t>(frame[0])), 19025);
}

void draw_set_7() {
    GuestFrame frame(36);  // r8-r13, pr and two local words
    const uint32_t top = sprite_layout(2678), middle = sprite_layout(2739), bottom = sprite_layout(2736);
    int32_t y = (60 - static_cast<int32_t>(load<uint8_t>(top + 5)) - static_cast<int32_t>(load<uint8_t>(middle + 5)) -
                 static_cast<int32_t>(load<uint8_t>(bottom + 5))) / 2;
    const int32_t left = (80 - static_cast<int32_t>(load<uint8_t>(top + 4)) - static_cast<int32_t>(width_of(2750))) / 2;
    store<uint32_t>(frame[0], static_cast<uint32_t>(left));
    alloc(kPanelLayer, left, y, 19062);
    alloc(kPanelLayer, static_cast<int32_t>(load<uint32_t>(frame[0]) + load<uint8_t>(top + 4)), y, 19134);
    y += static_cast<int32_t>(load<uint8_t>(top + 5));
    const uint32_t right = sprite_layout(2740);
    store<uint32_t>(frame[0], right);
    alloc(kPanelLayer, (80 - static_cast<int32_t>(load<uint8_t>(middle + 4)) - static_cast<int32_t>(load<uint8_t>(right + 4))) / 2,
          y, 19123);
    const uint32_t middleWidth = load<uint8_t>(middle + 4);
    store<uint32_t>(frame[4], middleWidth);
    const int32_t pair = (80 - static_cast<int32_t>(middleWidth) -
                          static_cast<int32_t>(load<uint8_t>(load<uint32_t>(frame[0]) + 4))) / 2;
    alloc(kPanelLayer, pair + static_cast<int32_t>(load<uint32_t>(frame[4])), y, 19124);
    y += static_cast<int32_t>(load<uint8_t>(middle + 5));
    alloc(kPanelLayer, (80 - static_cast<int32_t>(load<uint8_t>(bottom + 4))) / 2, y, 19120);
}

}  // namespace

// hud_draw_numbered_panel (panel): draws the panel's text (+8, NUL-ended) in the proportional sprite font on layer
// +20, starting at column +12 (in 1/8 units) on row +16. Letters take their frame from the s16 tables at 0C1994CC
// (a-z) / 0C199534 (A-Z) and their advance from the words at 0C199CB0, by style +4; '@' advances 8 times the width
// of frame 19132; '-' 10, '&' 19 and anything else 8, all three without a sprite. One more unit of space comes
// after each character, and one more again around 'i' and 'r', and around 'm', 'w', 'M' and 'W' that follow an 'm'
// or a 'w'. Each sprite's x is set to the exact position as a float (+4). The frame keeps the original's locals: the
// extra space +0, the character index +4, the row +8, the '@' layout entry +12 and the previous character +16.
void draw_numbered_panel(uint32_t panel) {
    constexpr uint32_t kPanelStyle = 4, kPanelText = 8, kPanelColumn = 12, kPanelRow = 16, kPanelLayerWord = 20;
    constexpr uint32_t kLowerFrames = 0x0C1994CC, kUpperFrames = 0x0C199534, kAdvances = 0x0C199CB0;
    constexpr uint32_t kAtLayout = 0x0C1A6B00;  // layout entry of frame 19132
    constexpr int32_t kNoSprite = 19036, kAtFrame = 19132;
    constexpr uint32_t kSpriteX = 4;
    GuestFrame frame(48);  // r8-r13, pr and 20 bytes of locals
    store<uint8_t>(frame[16], ' ');
    store<uint32_t>(frame[4], 0);
    store<uint32_t>(frame[0], 0);
    uint32_t x = load<uint32_t>(panel + kPanelColumn) << 3;
    store<uint32_t>(frame[8], load<uint32_t>(panel + kPanelRow));
    store<uint32_t>(frame[12], kAtLayout);
    uint32_t advance = 0;
    for (;;) {
        const uint32_t index = load<uint32_t>(frame[4]);
        store<uint32_t>(frame[4], index + 1);
        const int8_t text = load<int8_t>(load<uint32_t>(panel + kPanelText) + index);
        if (text == 0) break;
        loop_back_edge(0x0C0EB1D2);

        const int32_t ch = text;
        advance += load<uint32_t>(frame[0]);
        x += advance;
        int32_t sprite;
        uint32_t width;
        if (ch >= 'a' && ch <= 'z') {
            const uint32_t style = load<uint32_t>(panel + kPanelStyle);
            store<uint32_t>(frame[0], style);
            const uint32_t letter = static_cast<uint32_t>(ch - 'a');
            sprite = load<int16_t>(kLowerFrames + 4 * letter + 2 * style);
            width = load<uint32_t>(kAdvances + 16 * letter + 8 * style);
        } else if (ch >= 'A' && ch <= 'Z') {
            const uint32_t style = load<uint32_t>(panel + kPanelStyle);
            const uint32_t letter = static_cast<uint32_t>(ch - 'A');
            sprite = load<int16_t>(kUpperFrames + 4 * letter + 2 * style);
            width = load<uint32_t>(kAdvances + 16 * letter + 8 * style + 4);
        } else if (ch == '-') {
            sprite = kNoSprite, width = 10;
        } else if (ch == '&') {
            sprite = kNoSprite, width = 19;
        } else if (ch == '-') {  // the original tests '-' a second time (never true here)
            sprite = kNoSprite, width = 12;
        } else if (ch == '@') {
            sprite = kAtFrame;
            width = 8 * static_cast<uint32_t>(load<uint8_t>(load<uint32_t>(frame[12]) + 4));
        } else {
            sprite = kNoSprite, width = 8;
        }

        store<uint32_t>(frame[0], 0);
        bool spaced = ch == 'i' || ch == 'r';
        if (!spaced && (ch == 'm' || ch == 'w' || ch == 'M' || ch == 'W')) {
            const int32_t previous = load<int8_t>(frame[16]);
            spaced = previous == 'm' || previous == 'w';
        }
        uint32_t extra = 0;
        if (spaced) {
            extra = 1;
            store<uint32_t>(frame[0], extra);
        }
        store<uint8_t>(frame[16], static_cast<uint8_t>(text));
        x += extra;
        advance = width + 1;
        if (static_cast<uint16_t>(sprite) == kNoSprite) continue;
        const int32_t sx = static_cast<int32_t>(x);
        const int32_t column = (sx < 0 ? sx + 7 : sx) >> 3;
        const uint32_t placed = call_game<uint32_t>(kSpriteAlloc, load<uint32_t>(panel + kPanelLayerWord),
                                                    static_cast<uint32_t>(column), load<uint32_t>(frame[8]),
                                                    static_cast<uint32_t>(sprite));
        if (placed != 0) store<float>(placed + kSpriteX, static_cast<float>(sx));
    }
}

// hud_draw_stats_panels (kind): kind 0, 5, 6 and 7 place fixed sprite sets, 1-4 draw the numbered panel list of the
// kind; other kinds draw nothing. The original reaches each set through a backward branch (an interrupt safe point).
void draw_stats_panels(uint32_t kind) {
    switch (kind & 0xFF) {
    case 0:
        loop_back_edge(0x0C0EB330);
        draw_set_0();
        return;
    case 5:
        loop_back_edge(0x0C0EB35A);
        draw_set_5();
        return;
    case 1:
    case 2:
    case 3:
    case 4:
        loop_back_edge(0x0C0EB38A);
        draw_numbered_list(kind & 0xFF);
        return;
    case 6:
        loop_back_edge(0x0C0EB3C4);
        draw_set_6();
        return;
    case 7:
        loop_back_edge(0x0C0EB48C);
        draw_set_7();
        return;
    default:
        return;
    }
}

// sprite_layer_free_at_position_26_thunk (layer): sprite_layer_free_at_position(layer as a byte, 0, 0, 26). The
// original passes the byte through a stack slot below its caller's frame.
void free_layer_26(uint32_t layer) {
    store<uint8_t>(g_cpu.r[15] - 4, static_cast<uint8_t>(layer));
    tail_call_game(kFreeAtPosition, layer & 0xFF, 0u, 0u, 26u);
}

// hud_alloc_sprite_from_table (x, y, index): sprite_layer_alloc(0, x, y, frame) with all three as bytes and the frame
// the s16 at 0C19947C + 2 * index (index sign-extended from its byte, then cut to 16 bits). The bytes go through a
// 12-byte stack area as in the original.
uint32_t alloc_sprite_from_table(uint32_t x, uint32_t y, uint32_t index) {
    constexpr uint32_t kFrames = 0x0C19947C;
    const uint32_t sp = g_cpu.r[15];
    store<uint8_t>(sp - 12, static_cast<uint8_t>(x));
    store<uint8_t>(sp - 8, static_cast<uint8_t>(y));
    store<uint8_t>(sp - 4, static_cast<uint8_t>(index));
    const uint32_t entry = static_cast<uint16_t>(static_cast<int8_t>(index));
    const int32_t sprite = load<int16_t>(kFrames + 2 * entry);
    return tail_call_game<uint32_t>(kSpriteAlloc, 0u, x & 0xFF, y & 0xFF, static_cast<uint32_t>(sprite));
}

// hud_draw_side_panel (side, first, second): frees layer 0's sprites (through the layer-26 thunk), centres frame
// 19133 at the top, places side's name sprite (the s16 at 0C199E50 + 2 * side) at row 3 and, beside it, the table
// sprite of `second` (or `first` while the options' active side byte is set), then draws team statistics row `side`
// with codes `second` and `first` (mode 0, stack words 62 and 10).
void draw_side_panel(uint32_t side, uint32_t first, uint32_t second, ContextPointer context) {
    constexpr uint32_t kSideNames = 0x0C199E50;
    constexpr uint32_t kHeaderFrame = 2749;  // frame 19133
    constexpr uint32_t kNameFrame = 2620;
    constexpr uint32_t kRowFrame = 2742;
    GuestFrame frame(32);  // r11-r13, pr and 16 bytes of locals
    store<uint8_t>(frame[0], static_cast<uint8_t>(side));
    store<uint8_t>(frame[8], static_cast<uint8_t>(first));
    store<uint8_t>(frame[4], static_cast<uint8_t>(second));
    call_game(kFreeLayer26, 0u);
    const uint32_t header = sprite_layout(kHeaderFrame);
    store<uint32_t>(frame[12], header);
    const int32_t headerY = 56 - static_cast<int32_t>(load<uint8_t>(header + 5));
    const int32_t headerX = (80 - static_cast<int32_t>(load<uint8_t>(load<uint32_t>(frame[12]) + 4))) / 2;
    call_game(kSpriteAlloc, 0u, static_cast<uint32_t>(headerX), static_cast<uint32_t>(headerY), 19133u);

    const uint32_t name = sprite_layout(kNameFrame);
    const int32_t nameFrame = load<int16_t>(kSideNames + 2 * static_cast<uint32_t>(load<uint8_t>(frame[0])));
    call_game(kSpriteAlloc, 0u, static_cast<uint32_t>(77 - static_cast<int32_t>(load<uint8_t>(name + 4))), 3u,
              static_cast<uint32_t>(nameFrame));

    const bool sideSet = load<int8_t>(load<uint32_t>(context.address + kCtxOptions) + kOptionsSide) != 0;
    const int32_t code = sideSet ? load<int8_t>(frame[8]) : load<int8_t>(frame[4]);
    const int32_t rowY = load<int8_t>(sprite_layout(kRowFrame) + 5) + 3;
    const int32_t rowX = 77 - load<int8_t>(name + 4);
    call_game(kAllocFromTable, static_cast<uint32_t>(rowX), static_cast<uint32_t>(rowY), static_cast<uint32_t>(code));

    PushedWords pushed{10, 62};
    call_game(kTeamStatsPanel, static_cast<uint32_t>(load<uint8_t>(frame[0])), static_cast<uint32_t>(load<uint8_t>(frame[8])),
              static_cast<uint32_t>(load<uint8_t>(frame[4])), 0u);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0EB1A0, hud_draw_numbered_panel, game::hud::draw_numbered_panel)
VS2_GAME_FUNCTION(0x0C0EB57E, hud_draw_stats_panels, game::hud::draw_stats_panels)
VS2_GAME_FUNCTION(0x0C0E8D92, sprite_layer_free_at_position_26_thunk, game::hud::free_layer_26)
VS2_GAME_FUNCTION(0x0C0EBF22, hud_alloc_sprite_from_table, game::hud::alloc_sprite_from_table)
VS2_GAME_FUNCTION(0x0C0EBF4A, hud_draw_side_panel, game::hud::draw_side_panel)
