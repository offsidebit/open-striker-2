// The sprite layer table: 12-byte layer entries (sprite records at +0, item records at +4, item count at +8).
#include "abi.h"
#include "display.h"
#include "gfx/records.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "sh4ctx.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kSpriteLayerCount = 0x0C362310;   // number of sprite layers
constexpr uint32_t kSpriteLayerTable = 0x0C362324;   // pointer to the 12-byte layer entries

constexpr uint16_t kSpriteInUse = 0x0001;            // bit 0 of a sprite's flag halfword
constexpr uint16_t kClearInUse = 0xFFFE;

SpriteLayerEntry sprite_entry(int32_t layer) {
    const uint32_t table = load<uint32_t>(kSpriteLayerTable);
    return SpriteLayerEntry(table + static_cast<uint32_t>(layer) * SpriteLayerEntry::kBytes);
}

// The layer's sprite records, or 0 when `layer` is not below the layer count (sprite_layer_get_checked).
uint32_t layer_sprites(int32_t layer) {
    if (layer >= load<int32_t>(kSpriteLayerCount)) return 0;
    return sprite_entry(layer).sprites();
}

// A sprite's position and frame, as the free/find routines compare them.
class SpriteSlot : public SpriteRecord92 {
public:
    using SpriteRecord92::SpriteRecord92;
    uint16_t frame() const { return load<uint16_t>(at(2)); }   // frame number, without the 0x8000 variant bit
    void set_frame(uint16_t v) const { store<uint16_t>(at(2), v); }
    uint16_t x() const { return load<uint16_t>(at(4)); }
    void set_x(uint16_t v) const { store<uint16_t>(at(4), v); }
    uint16_t y() const { return load<uint16_t>(at(6)); }
    void set_y(uint16_t v) const { store<uint16_t>(at(6), v); }
    uint16_t width() const { return load<uint16_t>(at(8)); }           // the frame's size, in units of 8
    void set_width(uint16_t v) const { store<uint16_t>(at(8), v); }
    uint16_t height() const { return load<uint16_t>(at(10)); }
    void set_height(uint16_t v) const { store<uint16_t>(at(10), v); }
    uint32_t info() const { return at(12); }                          // the asset info block handed to callers
};

// The layer record fields the draw pass reads (beyond SpriteLayerRecord's).
class LayerDrawRecord : public SpriteLayerRecord {
public:
    using SpriteLayerRecord::SpriteLayerRecord;
    uint32_t list_word(int i) const { return load<uint32_t>(at(4 + 4 * i)); }   // +4..+16: list flush arguments
    float offset_x() const { return load<float>(at(24)); }                     // view offset taken off each sprite
    float offset_y() const { return load<float>(at(28)); }
    float shade(int i) const { return load<float>(at(44 + 4 * i)); }           // +44..+52: three shade levels
};

// The drawing parameters of a sprite, in its info block (+12, the block gfx_draw_sprite takes).
class DrawnSprite : public SpriteSlot {
public:
    using SpriteSlot::SpriteSlot;
    float draw_x() const { return load<float>(at(16)); }
    void set_draw_x(float v) const { store<float>(at(16), v); }
    float draw_y() const { return load<float>(at(20)); }
    void set_draw_y(float v) const { store<float>(at(20), v); }
    void set_scale(float v) const { store<float>(at(24), v); }
    uint32_t alpha_bits() const { return load<uint32_t>(at(56)); }             // float, copied as raw bits
    void set_alpha_bits(uint32_t v) const { store<uint32_t>(at(56), v); }
    void set_alpha(float v) const { store<float>(at(56), v); }
    void set_blend(int32_t v) const { store<int32_t>(at(60), v); }
    uint32_t draw_flags() const { return load<uint32_t>(at(64)); }
    void set_draw_flags(uint32_t v) const { store<uint32_t>(at(64), v); }
};

}  // namespace

// Sets the sprite layer table (`table` at 0C362324, `count` layers at 0C362310), then continues into the layer
// reset at 0C122574, which clears every layer's records.
void sprite_layer_init(uint32_t table, uint32_t count) {
    constexpr uint32_t kResetLayers = 0x0C122574;
    store<uint32_t>(kSpriteLayerTable, table);
    store<uint32_t>(kSpriteLayerCount, count);
    tail_call_game(kResetLayers);   // the original branches there with its arguments still in place
}

// Frees (clears the in-use bit of) every in-use sprite of `layer` shown at (x, y) with `frame` (the 0x8000 variant
// bit of the frame is ignored). The sprite count is re-read on every step, as the original does. Returns 0.
int32_t sprite_layer_free_at_position(int32_t layer, uint32_t x, uint32_t y, uint32_t frame) {
    constexpr uint32_t kFrameMask = 0x7FFF;
    if (layer >= load<int32_t>(kSpriteLayerCount)) return 0;
    uint32_t record = layer_sprites(layer);
    if (record == 0) return 0;
    mem_pref(record);   // cache prefetch of the first record (no effect on the emulated state)
    const uint32_t wantedFrame = frame & kFrameMask;
    for (int32_t index = 0; index < sprite_entry(layer).signed_count(); ++index, record += SpriteRecord92::kBytes) {
        const SpriteSlot sprite(record);
        if ((sprite.flags() & kSpriteInUse) == 0) continue;
        if (sprite.x() != x || sprite.y() != y || sprite.frame() != wantedFrame) continue;
        sprite.set_flags(sprite.flags() & kClearInUse);
    }
    return 0;
}

// The first free (not in use) sprite of `layer`, or 0 when there is none or `layer` is not a layer. The sprite
// count is re-read on every step.
uint32_t sprite_layer_find_free(int32_t layer) {
    uint32_t record = layer_sprites(layer);
    if (record == 0) return 0;
    mem_pref(record);   // cache prefetch of the first record (no effect on the emulated state)
    for (int32_t index = 0; index < sprite_entry(layer).signed_count(); ++index, record += SpriteRecord92::kBytes) {
        if ((SpriteRecord92(record).flags() & kSpriteInUse) == 0) return record;
    }
    return 0;
}

// Frees every in-use sprite of `layer` lying wholly inside the rectangle x0 <= x, y0 <= y, x + width <= x1,
// y + height <= y1 (signed comparisons; y1 is the fifth argument, on the stack). Returns the sprite count read
// last, 0 when the layer has no sprites, and leaves the result register untouched when `layer` is not a layer.
int32_t sprite_layer_free_in_rect(int32_t layer, int32_t x0, int32_t y0, int32_t x1) {
    const int32_t y1 = stack_argument<int32_t>(0);
    const int32_t untouched = static_cast<int32_t>(g_cpu.r[0]);   // r0 as the caller left it, for the first exit
    if (layer >= load<int32_t>(kSpriteLayerCount)) return untouched;
    uint32_t record = layer_sprites(layer);
    if (record == 0) return 0;
    mem_pref(record);   // cache prefetch of the first record (no effect on the emulated state)
    int32_t count;
    for (int32_t index = 0; index < (count = sprite_entry(layer).signed_count()); ++index) {
        const SpriteSlot sprite(record);
        record += SpriteRecord92::kBytes;
        if ((sprite.flags() & kSpriteInUse) == 0) continue;
        const int32_t x = sprite.x(), y = sprite.y();
        if (x < x0 || y < y0) continue;
        if (x + sprite.width() > x1 || y + sprite.height() > y1) continue;
        sprite.set_flags(sprite.flags() & kClearInUse);
    }
    return count;
}

// Shows asset frame `frame` at (x, y) on `layer`: any sprite already showing that frame there is freed first, then
// a free sprite is taken, its asset info block (+12) is initialised and filled from the frame's rectangle, and
// position, size (the rectangle's width and height / 8), frame and in-use bit are set; the info block gets the
// position * 8 and the layer's scale as its vector. Returns the info block, or 0 when the layer, the frame or a
// free sprite is missing. A frame with the variant bit 0x8000 only frees (and returns 0).
uint32_t sprite_layer_alloc(int32_t layer, uint32_t x, uint32_t y, uint32_t frame) {
    constexpr uint32_t kAssetLookupIndex = 0x0C123D88, kAssetGetRect = 0x0C123F3C;
    constexpr uint32_t kAssetInitInfo = 0x0C1240D8, kAssetFillInfo = 0x0C124044, kAssetSetVector = 0x0C1240BE;
    constexpr uint32_t kFreeAtPosition = 0x0C12287C, kFindFree = 0x0C1225F6, kLayerScale = 0x0C122638;
    constexpr uint32_t kRectWidth = 8, kRectHeight = 12;   // floats in the frame's rectangle record
    constexpr uint32_t kVariantBit = 0x8000;
    constexpr int kSizeShift = 3, kPositionShift = 3;
    if (layer >= load<int32_t>(kSpriteLayerCount)) return 0;
    {
        GuestFrame guestFrame(28);   // r9-r14 and pr
        if ((call_game<uint32_t>(kAssetLookupIndex, frame) & 0xFFFF) == 0) return 0;
        if ((frame & kVariantBit) == 0) {
            call_game(kFreeAtPosition, layer, x, y, frame);
            const uint32_t sprite = call_game<uint32_t>(kFindFree, layer);
            if (sprite == 0) return 0;
            const SpriteSlot slot(sprite);
            const uint32_t rect = call_game<uint32_t>(kAssetGetRect, frame);
            call_game(kAssetInitInfo, slot.info());
            call_game(kAssetFillInfo, rect, slot.info());
            slot.set_x(static_cast<uint16_t>(x));
            slot.set_y(static_cast<uint16_t>(y));
            const int32_t width = static_cast<int32_t>(op_ftrc(load<float>(rect + kRectWidth)));
            slot.set_width(static_cast<uint16_t>(width >> kSizeShift));
            const int32_t height = static_cast<int32_t>(op_ftrc(load<float>(rect + kRectHeight)));
            slot.set_height(static_cast<uint16_t>(height >> kSizeShift));
            slot.set_frame(static_cast<uint16_t>(frame));
            slot.set_flags(slot.flags() | kSpriteInUse);
            const float scale = call_game<float>(kLayerScale, layer);
            const float px = static_cast<float>(static_cast<int32_t>(x << kPositionShift));
            const float py = static_cast<float>(static_cast<int32_t>(y << kPositionShift));
            call_game(kAssetSetVector, slot.info(), px, py, scale);
            return slot.info();
        }
    }
    // Variant frames: the original branches into the free routine with its own frame already popped.
    return tail_call_game<uint32_t>(kFreeAtPosition, layer, x, y, frame);
}

// Draws the in-use sprites of `layer` (from sprite_layer_draw_all), shifted by the layer's view offset (+24, +28,
// when the layer is enabled) and at the layer's scale. Each drawn sprite is moved, given the layer's alpha, blend
// mode and extra flag for the call to gfx_draw_sprite, and then restored (its alpha and flags exactly, its position
// by adding the offset back). The layer's first shade level decides those: below zero all three levels are lifted
// by one, the flag 0x2000 is added and the alpha is 1; exactly zero means alpha 1 and blend -1; above zero the
// alpha is 1 - level (blend 2 in both). The levels go to gfx_store_vec3_and_copy first.
//
// Sprites are drawn in passes chosen by bits 14/15 of their draw flags (+64): first those with neither bit; then,
// only when bit 2 of the layer flags is set, those with bit 15 and those with either bit, each pass preceded by a
// TA header word and a flush of the layer's lists, and the last followed by a header word and a fixed flush. The
// first pass uses the sprite list fetched for the entry test; the later passes fetch it again and do not test it.
void sprite_layer_draw_with_offset(int32_t layer) {
    vector_unit::require_single_moves("sprite_layer_draw_with_offset entered with FPSCR.SZ=1");
    constexpr uint32_t kLayerScale = 0x0C122638;      // sprite_layer_get_scale(layer) -> float
    constexpr uint32_t kStoreShade = 0x0C02B790;      // gfx_store_vec3_and_copy(a, b, c)
    constexpr uint32_t kDrawSprite = 0x0C02C858;      // gfx_draw_sprite(info block)
    constexpr uint32_t kWriteHeader = 0x0C026150;     // ta_write_header_word(unused, param)
    constexpr uint32_t kFlushLists = 0x0C0260D0;      // ta_flush_lists_by_mask(a, b, c, d, [stack] mask)
    constexpr uint16_t kLayerEnabled = 0x0001, kLayerOverlayPasses = 0x0004;
    constexpr uint32_t kHeaderUnused = 15, kAllLists = 15;
    constexpr uint32_t kHeaderFirst = 0, kHeaderSecond = 2, kHeaderLast = 3;
    constexpr uint32_t kLastFlushC = 19, kLastFlushD = 14;
    constexpr uint32_t kTopBit = 0x8000, kTopBits = 0xC000;
    constexpr uint32_t kLiftedShade = 0x2000;
    constexpr int32_t kBlendNormal = 2, kBlendNone = -1;
    constexpr float kSizeUnit = 8.0f;                 // a sprite's size (+8, +10) counts units of 8 screen units

    GuestFrame frame(76);   // r8-r14, fr12-fr15, pr and 28 bytes of locals
    if (layer >= load<int32_t>(kSpriteLayerCount)) return;
    const auto record = [&] { return LayerDrawRecord(sprite_entry(layer).layer()); };
    if ((record().flags() & kLayerEnabled) == 0) return;
    const uint32_t firstSprites = layer_sprites(layer);
    if (firstSprites == 0) return;

    float offsetX = 0.0f, offsetY = 0.0f;
    if (record().flags() & kLayerEnabled) {
        offsetX = record().offset_x();
        offsetY = record().offset_y();
    }
    const float scale = call_game<float>(kLayerScale, layer);

    float shadeA = record().shade(0), shadeB = record().shade(1), shadeC = record().shade(2);
    float alpha = 1.0f;
    int32_t blend = kBlendNormal;
    uint32_t extraFlags = 0;
    if (0.0f > shadeA) {
        shadeA = shadeA + 1.0f;
        extraFlags = kLiftedShade;
        shadeB = shadeB + 1.0f;
        shadeC = shadeC + 1.0f;
    } else if (shadeA == 0.0f) {
        blend = kBlendNone;
    } else {
        alpha = 1.0f - shadeA;
    }
    call_game(kStoreShade, shadeA, shadeB, shadeC);

    const auto draw_pass = [&](uint32_t sprites, auto selected) {
        // The sprite count is re-read for every sprite.
        for (int32_t i = 0; i < sprite_entry(layer).signed_count(); ++i, sprites += SpriteRecord92::kBytes) {
            const DrawnSprite sprite(sprites);
            if ((sprite.flags() & kSpriteInUse) == 0 || !selected(sprite.draw_flags())) continue;
            const float layoutX = sprite.draw_x() - offsetX;
            sprite.set_draw_x(layoutX);
            sprite.set_draw_y(sprite.draw_y() - offsetY);
            sprite.set_scale(scale);
            // --hud-edges: a match HUD sprite in a side of the screen is drawn at the wide display's edge.
            const float edgeShift = hud_edge_shift(layoutX, sprite.draw_y(), kSizeUnit * sprite.width(),
                                                   kSizeUnit * sprite.height());
            if (edgeShift != 0.0f) sprite.set_draw_x(layoutX + edgeShift);
            const uint32_t savedAlpha = sprite.alpha_bits(), savedFlags = sprite.draw_flags();
            sprite.set_alpha(alpha);
            sprite.set_draw_flags(sprite.draw_flags() | extraFlags);
            sprite.set_blend(blend);
            call_game(kDrawSprite, sprite.info());
            sprite.set_alpha_bits(savedAlpha);
            sprite.set_draw_flags(savedFlags);
            if (edgeShift != 0.0f) sprite.set_draw_x(layoutX);
            sprite.set_draw_x(sprite.draw_x() + offsetX);
            sprite.set_draw_y(sprite.draw_y() + offsetY);
        }
    };
    const auto flush_lists = [](uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
        const PushedWords mask{kAllLists};
        call_game(kFlushLists, a, b, c, d);
    };
    const auto flush_layer_lists = [&] {
        flush_lists(record().list_word(0), record().list_word(1), record().list_word(2), record().list_word(3));
    };

    mem_pref(firstSprites);   // cache hint on the first record
    draw_pass(firstSprites, [](uint32_t flags) { return (flags & kTopBits) == 0; });
    if ((record().flags() & kLayerOverlayPasses) == 0) return;

    call_game(kWriteHeader, kHeaderUnused, kHeaderFirst);
    flush_layer_lists();
    draw_pass(layer_sprites(layer), [](uint32_t flags) { return (flags & kTopBit) != 0; });
    call_game(kWriteHeader, kHeaderUnused, kHeaderSecond);
    flush_layer_lists();
    draw_pass(layer_sprites(layer), [](uint32_t flags) { return (flags & kTopBits) != 0; });
    call_game(kWriteHeader, kHeaderUnused, kHeaderLast);
    flush_lists(0, 0, kLastFlushC, kLastFlushD);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C122530, sprite_layer_init, game::gfx::sprite_layer_init)
VS2_GAME_FUNCTION(0x0C12287C, sprite_layer_free_at_position, game::gfx::sprite_layer_free_at_position)
VS2_GAME_FUNCTION(0x0C1225F6, sprite_layer_find_free, game::gfx::sprite_layer_find_free)
VS2_GAME_FUNCTION(0x0C122798, sprite_layer_alloc, game::gfx::sprite_layer_alloc)
VS2_GAME_FUNCTION(0x0C122D4E, sprite_layer_free_in_rect, game::gfx::sprite_layer_free_in_rect)
VS2_GAME_FUNCTION(0x0C122924, sprite_layer_draw_with_offset, game::gfx::sprite_layer_draw_with_offset)
