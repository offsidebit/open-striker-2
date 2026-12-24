// HUD drawing helpers that work on the "current object" of the HUD code (the
// context pointer): marker rectangles drawn with the graphics library's blend
// and colour-mask setters, and a sprite placement helper.
//
// The context's word at +0x24 points at a HUD entry whose floats at +0x50,
// +0x70..+0x88 hold a position and the extent of a marker, and whose word at
// +0x90 is a 3-bit colour mask.
#include <cstdint>

#include "abi.h"
#include "gfx/functions.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kEntryPointer = 0x24;
constexpr uint32_t kOrigin = 0x50;               // float: reference position
constexpr uint32_t kColorMask = 0x90;            // word: RGB bits for gfx_set_color_mask3
constexpr uint32_t kMarkerOffset = 0x0C2E1F98;   // float subtracted from every marker coordinate

// The colour mask from the entry.
void set_marker_mask(ContextPointer context) {
    const uint32_t entry = load<uint32_t>(context.address + kEntryPointer);
    call::gfx_set_color_mask3(load<uint32_t>(entry + kColorMask));
}

// Marker with both coordinates relative to the origin and the offset.
void draw_relative_marker(ContextPointer context, uint32_t firstField, uint32_t secondField) {
    {
        const uint32_t entry = load<uint32_t>(context.address + kEntryPointer);
        const float origin = load<float>(entry + kOrigin);
        const float offset = load<float>(kMarkerOffset);
        const float first = (load<float>(entry + firstField) - origin) - offset;
        const float second = (load<float>(entry + secondField) - origin) - offset;
        call::gfx_set_blend_pair_clamped(first, second);
        set_marker_mask(context);
    }
    // The flush is the original's tail jump, made after it pops its frame.
    call::gfx_flush_dirty_state();
}

}  // namespace

// hud_marker_first_pair: marker from the floats at +0x70 and +0x80 (the first is taken
// as it is, only the difference of +0x80 and the origin is offset).
void draw_marker_a(ContextPointer context) {
    constexpr uint32_t kFirst = 0x70, kSecond = 0x80;
    {
        const uint32_t entry = load<uint32_t>(context.address + kEntryPointer);
        const float span = load<float>(entry + kSecond) - load<float>(entry + kOrigin);
        const float second = span - load<float>(kMarkerOffset);
        call::gfx_set_blend_pair_clamped(load<float>(entry + kFirst), second);
        set_marker_mask(context);
    }
    // The flush is the original's tail jump, made after it pops its frame.
    call::gfx_flush_dirty_state();
}

// hud_marker_second_pair: marker from the floats at +0x74 and +0x84.
void draw_marker_b(ContextPointer context) { draw_relative_marker(context, 0x74, 0x84); }

// hud_marker_third_pair: marker from the floats at +0x78 and +0x88.
void draw_marker_c(ContextPointer context) { draw_relative_marker(context, 0x78, 0x88); }

// Places sprite `frame` at (x, y) on `layer`; on any layer but 0 it takes the 0x8000 blend variant: bits 0xC000 of the
// entry's flags (+0x34) are replaced by 0x8000. Returns the allocated entry.
uint32_t place_blend_sprite(uint32_t layer, uint32_t x, uint32_t y, int32_t frame) {
    constexpr uint32_t kFlags = 0x34, kBlendMask = 0xFFFF3FFF, kBlendVariant = 0x8000;
    const uint32_t entry = call::sprite_layer_alloc(layer, x, y, frame);
    if (layer != 0 && entry != 0) {
        store<uint32_t>(entry + kFlags, (load<uint32_t>(entry + kFlags) & kBlendMask) | kBlendVariant);
    }
    return entry;
}

// hud_alloc_blend_sprite: allocates a sprite layer entry for a record and, when the
// record names a source (word at +0x1C), makes it use the 0x8000 blend
// variant: bits 0xC000 of the allocated entry's flags (+0x34) are replaced by
// 0x8000. The record holds the allocation arguments (+0x1C, +0x08, +0x0C) and
// an index (+0x10) into a table of 16-bit values that starts at the record
// itself. Returns the allocated entry.
uint32_t draw_sprite_at(uint32_t record) {
    constexpr uint32_t kLayer = 0x1C, kX = 0x08, kY = 0x0C, kTableIndex = 0x10;
    return place_blend_sprite(load<uint32_t>(record + kLayer), load<uint32_t>(record + kX), load<uint32_t>(record + kY),
                              load<int16_t>(record + 2 * load<uint32_t>(record + kTableIndex)));
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C08C760, hud_marker_first_pair, game::hud::draw_marker_a)
VS2_GAME_FUNCTION(0x0C08C792, hud_marker_second_pair, game::hud::draw_marker_b)
VS2_GAME_FUNCTION(0x0C08C7D2, hud_marker_third_pair, game::hud::draw_marker_c)
VS2_GAME_FUNCTION(0x0C09C6FC, hud_alloc_blend_sprite, game::hud::draw_sprite_at)
