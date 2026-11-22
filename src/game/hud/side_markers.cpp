// The per-side marker of a player panel: two layer rows of the panel set
// up with sub_0c122e6a, the side's panel frame (19405), and the marker
// sprite chosen by the side's slot state and team byte.
//
// Tables: 0C17ADBE holds 3 bytes per slot state (two keys into the order
// table at 0C17AD74, and a base for the frame list), 0C13479A one frame
// number (s16, every 4 bytes) per marker index.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kScreenOriginY = 0x0C12251A;     // engine_word_0c362308_get()
constexpr uint32_t kLayerSetRow = 0x0C122E6A;       // sprite_layer_set_words(layer, a, b, c, [stack] y)
constexpr uint32_t kSpriteLayerAlloc = 0x0C122798;  // sprite_layer_alloc(layer, x, y, frame): sprite or 0
constexpr uint32_t kStateKeys = 0x0C17ADBE;         // 3 bytes per slot state
constexpr uint32_t kKeyOrder = 0x0C17AD74;          // u8 rank per key
constexpr uint32_t kMarkerFrames = 0x0C13479A;      // s16 frame, 4 bytes per marker index
constexpr uint32_t kLayout = 0x0C1A2A98;            // 6 bytes per frame: +4 width - 1
constexpr uint32_t kFrameIndexMask = 0xBFFF;

constexpr uint32_t kPanelFrame = 19405;
constexpr uint32_t kPanelWidth = 48, kPanelX = 4, kPanelY = 53, kMarkerY = 55;
constexpr int8_t kStateSpecial = 37;
constexpr int32_t kMinimumLevel = 26;

// Sprite flags (+0x34): clear bits 14-15, then set bit 15.
void mark_sprite(uint32_t sprite) {
    constexpr uint32_t kSpriteFlags = 0x34, kKeepMask = 0xFFFF3FFF, kFlag = 0x8000;
    if (sprite == 0) return;
    store<uint32_t>(sprite + kSpriteFlags, load<uint32_t>(sprite + kSpriteFlags) & kKeepMask);
    store<uint32_t>(sprite + kSpriteFlags, load<uint32_t>(sprite + kSpriteFlags) | kFlag);
}

int32_t origin_y() { return call_game<int32_t>(kScreenOriginY); }

}  // namespace

// hud_draw_side_marker: once `level`'s +4 word exceeds 26, sets up layer rows
// `layer` and `layer + 1` a quarter of the screen origin plus 13 down,
// places the side's panel frame, and the marker: for slot state 37 (or a
// slot whose +0x14 word is 1) the frame the team record lists at +0x148 by
// the team byte (+0x11D) at a fixed layout offset; otherwise the frame keyed
// by the slot state and team byte, offset by the frame's width times the
// team byte (flipped when the state's first key ranks below its second).
void draw_side_marker(ContextPointer context, uint32_t level, uint32_t sideArgument, uint32_t layerArgument) {
    constexpr uint32_t kTeamTable = 0x4C, kTeamByte = 0x11D, kTeamFrames = 0x148;
    const SavedMacl savedMacl;
    // Saved r8..r13, pr, MACL and 20 bytes of locals.
    GuestFrame frame(52);
    const uint32_t side = sideArgument & 0xFF;
    store<int8_t>(frame[0], static_cast<int8_t>(layerArgument));
    const uint32_t slotOffset = 36 * side;
    store<uint32_t>(frame[16], slotOffset);
    const int8_t state = load<int8_t>(load<uint32_t>(context.address + 0x0C) + 0x24 + slotOffset + 0x08);
    store<uint32_t>(frame[12], 4 * side);
    const uint32_t team = load<uint32_t>(context.address + kTeamTable + 4 * side);
    const uint32_t keys = kStateKeys + 3 * static_cast<uint8_t>(state);
    int32_t teamByte = load<int8_t>(team + kTeamByte);
    store<int8_t>(frame[8], static_cast<int8_t>(teamByte));
    if (!(load<uint8_t>(kKeyOrder + load<uint8_t>(keys)) >= load<uint8_t>(kKeyOrder + load<uint8_t>(keys + 1)))) {
        teamByte ^= 1;
    }
    if (!(load<int32_t>(level + 4) > kMinimumLevel)) return;

    const uint32_t layer = static_cast<uint8_t>(load<int8_t>(frame[0]));
    {
        const int32_t firstRowY = (origin_y() >> 2) + 13;
        GuestFrame firstPush(4);
        store<int32_t>(firstPush[0], firstRowY);
        call_game(kLayerSetRow, layer, 0, 0, 19);
        const int32_t rowY = (origin_y() >> 2) + 13;
        GuestFrame secondPush(4);
        store<int32_t>(secondPush[0], rowY);
        call_game(kLayerSetRow, layer + 1, 0, 0, 19);
    }
    const uint32_t panelX = side * kPanelWidth;
    store<uint32_t>(frame[4], panelX + kPanelX);
    const uint32_t panelY = static_cast<uint32_t>(origin_y()) + kPanelY;
    mark_sprite(call_game<uint32_t>(kSpriteLayerAlloc, layer, panelX + kPanelX, panelY, kPanelFrame));

    const uint32_t savedTeamByte = load<uint8_t>(frame[8]);
    uint32_t x;
    int32_t markerFrame;
    const uint32_t slot = load<uint32_t>(context.address + 0x0C) + 0x24 + load<uint32_t>(frame[16]);
    if (static_cast<uint8_t>(state) == static_cast<uint8_t>(kStateSpecial) || load<int32_t>(slot + 0x14) == 1) {
        const uint32_t teamRecord = load<uint32_t>(context.address + kTeamTable + load<uint32_t>(frame[12]));
        const int32_t marker = load<int8_t>(teamRecord + kTeamFrames + savedTeamByte);
        x = load<uint8_t>(kLayout + 18118) + panelX + load<uint8_t>(kLayout + 18112);
        markerFrame = load<int16_t>(kMarkerFrames + 4 * static_cast<uint32_t>(marker));
    } else {
        const uint32_t marker = load<uint8_t>(kStateKeys + 3 * static_cast<uint8_t>(state) + savedTeamByte);
        markerFrame = load<int16_t>(kMarkerFrames + 4 * marker);
        const uint32_t frameIndex = static_cast<uint16_t>(markerFrame) & kFrameIndexMask;
        const uint32_t width = load<uint8_t>(kLayout + 6 * frameIndex + 4);
        x = static_cast<uint32_t>(multiply_u16(width, static_cast<uint8_t>(teamByte))) + panelX;
    }
    x += kPanelX;
    const uint32_t markerY = kMarkerY + static_cast<uint32_t>(origin_y());
    mark_sprite(call_game<uint32_t>(kSpriteLayerAlloc, static_cast<uint8_t>(load<int8_t>(frame[0])), x, markerY,
                                    markerFrame));
}

// hud_draw_marker_pair @0C09B3B4: two marker sprites side by side on layer 0 in the panel of `side` (x = 48 * side
// + 4, y = screen origin + 55): marker `first` in its frame column `firstColumn`, then marker `second` in the
// column given as the fifth argument, right of the first by the first frame's layout width byte. Returns the second
// sprite (the original ends in a jump to the allocator).
uint32_t draw_marker_pair(uint32_t side, uint32_t first, uint32_t firstColumn, uint32_t second) {
    constexpr uint32_t kLayer = 0, kColumnBytes = 2, kLayoutEntry = 6, kLayoutWidth = 4;
    const uint32_t secondColumn = stack_argument(0);
    const uint32_t x = kPanelWidth * side + kPanelX;
    uint32_t y;
    int32_t firstFrame;
    {
        // Saved r11..r13, pr and three locals.
        GuestFrame frame(28);
        y = static_cast<uint32_t>(origin_y()) + kMarkerY;
        firstFrame = load<int16_t>(kMarkerFrames + 4 * first + kColumnBytes * firstColumn);
        call_game(kSpriteLayerAlloc, kLayer, x, y, firstFrame);
    }
    const uint32_t frameIndex = static_cast<uint16_t>(firstFrame) & kFrameIndexMask;
    const uint32_t width = load<uint8_t>(kLayout + kLayoutEntry * frameIndex + kLayoutWidth);
    const int32_t secondFrame = load<int16_t>(kMarkerFrames + 4 * second + kColumnBytes * secondColumn);
    return tail_call_game<uint32_t>(kSpriteLayerAlloc, kLayer, x + width, y, secondFrame);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C09B4A8, hud_draw_side_marker, game::hud::draw_side_marker)
VS2_GAME_FUNCTION(0x0C09B3B4, hud_draw_marker_pair, game::hud::draw_marker_pair)
