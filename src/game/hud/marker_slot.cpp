// hud_draw_marker_by_slot: the HUD marker of one slot of the match record.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match/match_record.h"
#include "sh4ctx.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kHideSideMarkers = 0x0C10742A;  // hud_hide_side_markers(slot)
constexpr uint32_t kSpriteLayerAlloc = 0x0C122798; // sprite_layer_alloc(layer, x, y, frame)
constexpr uint32_t kMarkerFrames = 0x0C17B0BE;     // per side 8 bytes: four halfword frames, by the slot's byte +7
constexpr uint32_t kSideStride = 8;
constexpr uint32_t kFrameStride = 2;
constexpr uint32_t kRowFree = 25, kRowTaken = 46;  // the second coordinate: 25 for slot 0, 46 for the others
constexpr uint32_t kFixedY = 46;                   // third argument of the allocation
constexpr uint32_t kMarkerLayer = 0;

}  // namespace

// hud_draw_marker_by_slot @0C1076EE: hides the markers of `slot`'s side (hud_hide_side_markers), then allocates
// the marker sprite on layer 0 at the row of the slot (25 for slot 0, otherwise 46), 46 and the frame
// picked by the side (a signed byte, 8 bytes per side) and the slot record's byte +7. The allocation is
// a tail call.
uint32_t draw_marker_by_slot(uint32_t side, uint32_t slot, ContextPointer context) {
    const uint32_t row = static_cast<uint8_t>(slot) == 0 ? kRowFree : kRowTaken;
    uint32_t frameValue;
    {
        GuestFrame frame(16);    // two saved registers, pr and a local
        const int32_t sideIndex = static_cast<int8_t>(side);
        const match::SlotRecord record = match::MatchRecord(context).slot(static_cast<uint8_t>(slot));
        const uint32_t frames = kMarkerFrames + static_cast<uint32_t>(sideIndex) * kSideStride;
        const uint32_t byte7 = static_cast<uint32_t>(static_cast<int32_t>(record.flag_7()));
        frameValue = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(frames + kFrameStride * byte7)));
        call_game(kHideSideMarkers, slot);
    }
    return tail_call_game<uint32_t>(kSpriteLayerAlloc, kMarkerLayer, row, kFixedY, frameValue);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C1076EE, hud_draw_marker_by_slot, game::hud::draw_marker_by_slot)
