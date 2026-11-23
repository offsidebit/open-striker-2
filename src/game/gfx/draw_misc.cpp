// Small graphics-library routines: dirty-state flushes, sprite-layer helpers, colour setting and the line/quad
// vertex writers.
#include <cstring>

#include "abi.h"
#include "gfx/matrix.h"
#include "gfx/records.h"
#include "guest.h"
#include "ta.h"

namespace vs2::game::gfx {
namespace {

const RenderState render_state(RenderState::kAddress);   // dirty flags in the first word
constexpr uint32_t kSpriteLayerCount = 0x0C362310;   // pointer-sized cell: number of sprite layers
constexpr uint32_t kSpriteLayerTable = 0x0C362324;   // pointer to the 12-byte layer entries

SpriteLayerEntry sprite_entry(uint32_t index) {
    return SpriteLayerEntry(load<uint32_t>(kSpriteLayerTable) + index * SpriteLayerEntry::kBytes);
}

}  // namespace

// Sends the view/projection state to the hardware when its dirty bits are set, then clears those bits (0x70).
void gfx_flush_dirty_state() {
    GuestFrame frame(8);  // saved r13 and pr
    constexpr uint32_t kDirtyProjection = 0x40, kDirtyView = 0x30;
    constexpr uint32_t kApplyProjection = 0x0C1147FC, kApplyView = 0x0C114894;
    const uint32_t flags = render_state.flags();
    if (flags & kDirtyProjection) call_game(kApplyProjection);
    if (flags & kDirtyView) call_game(kApplyView);
    render_state.set_flags(render_state.flags() & ~(kDirtyProjection | kDirtyView));
}

// Flushes the dirty state, then the fade/scale update when its bit (0x08) is set.
void gfx_flush_dirty_state_and_scale() {
    GuestFrame frame(4);  // pr
    constexpr uint32_t kDirtyScale = 0x08;
    constexpr uint32_t kUpdateScaleFade = 0x0C114C50;
    gfx_flush_dirty_state();
    if (render_state.flags() & kDirtyScale) call_game(kUpdateScaleFade);
    render_state.set_flags(render_state.flags() & ~kDirtyScale);
}

// Marks a frame as being flushed while the render submit runs, then waits for the flip.
void gfx_flush_frame() {
    constexpr uint32_t kFlushing = 0x0C1BAF1C;
    constexpr uint32_t kRenderFrameSubmit = 0x0C04C120, kFlipWait = 0x0C04BBE0;
    store<uint32_t>(kFlushing, 1);
    {
        GuestFrame frame(4);  // pr
        call_game(kRenderFrameSubmit);
    }
    store<uint32_t>(kFlushing, 0);
    tail_call_game(kFlipWait);
}

// Uploads the palette when the dirty byte is set (and clears it first).
void pal_flush() {
    constexpr uint32_t kPaletteDirty = 0x0C20E180, kPaletteData = 0x0C20E200, kSetPaletteData = 0x0C04AEA0;
    if (load<int8_t>(kPaletteDirty) == 0) return;
    store<uint8_t>(kPaletteDirty, 0);
    tail_call_game(kSetPaletteData, kPaletteData);
}

// Translates the current matrix by the negated 3-vector at `vector`.
void gfx_mtx_translate_neg(uint32_t vector) {
    constexpr uint32_t kTranslate = 0x0C029F30;
    const Float3 offset(vector);
    const float x = offset.x(), y = offset.y(), z = offset.z();
    tail_call_game(kTranslate, -x, -y, -z);
}

// Copies 16 words from `source` to `destination`. A null destination loads the matrix from the source instead
// (nothing when both are null); a null source stores the matrix into the destination.
void gfx_mtx_copy16(uint32_t destination, uint32_t source) {
    constexpr uint32_t kLoadMatrix = 0x0C029060, kStoreMatrix = 0x0C028900;
    constexpr uint32_t kWords = 16;
    if (destination == 0) {
        if (source != 0) call_game(kLoadMatrix, source);
        return;
    }
    if (source == 0) {
        call_game(kStoreMatrix, destination);
        return;
    }
    const Matrix4 from(source), to(destination);
    for (uint32_t i = 0; i < kWords; ++i) to.set_element_bits(i, from.element_bits(i));
}

// Applies the per-layer offset to every sprite layer. The count is re-read each time round.
void sprite_layer_draw_all() {
    GuestFrame frame(12);  // saved r13, r14 and pr
    constexpr uint32_t kApplyOffset = 0x0C122924;
    for (int32_t index = 0; index < load<int32_t>(kSpriteLayerCount); ++index) call_game(kApplyOffset, index);
}

// Word at +4 of a layer entry, or 0 when the index is not a layer.
uint32_t sprite_layer_get_checked(int32_t index) {
    if (index >= load<int32_t>(kSpriteLayerCount)) return 0;
    return sprite_entry(index).sprites();
}

// Clears bit 2 of the halfword the layer's first word points at, when the layer has a second word.
void sprite_layer_clear_flag4(int32_t index) {
    constexpr uint16_t kFlagMask = 0xFFFB;
    if (index >= load<int32_t>(kSpriteLayerCount)) return;
    if (sprite_layer_get_checked(index) == 0) return;
    const SpriteLayerRecord layer(sprite_entry(index).layer());
    layer.set_flags(layer.flags() & kFlagMask);
}

// Scale of a layer from the halfword at +2 of the record its first word points at: values 0..4 map to a small
// scale that grows toward zero, larger values to 300 plus the excess over 4.
float sprite_layer_get_scale(int32_t index) {
    constexpr int32_t kSmallRange = 5;
    constexpr float kStep = 0x1.4f8b58p-17f, kOffset = 0x1.0624dcp-9f, kLargeBase = 300.0f;
    if (index >= load<int32_t>(kSpriteLayerCount)) return 0.0f;
    const int32_t value = SpriteLayerRecord(sprite_entry(index).layer()).value();
    if (value >= kSmallRange) return static_cast<float>(value - kSmallRange) + kLargeBase;
    return -(static_cast<float>(4 - value) * kStep) + kOffset;
}

// Sets the colour from three 8-bit values (clamped to 255, or to 240 while 0x8000 is clear in the dirty word):
// the scaled floats and the packed word are rewritten only when a float changes.
void gfx_set_color_u8x3(int32_t red, int32_t green, int32_t blue) {
    constexpr uint32_t kFull = 0x8000, kDirtyColors = 0x08;
    constexpr int32_t kMaxFull = 255, kMaxReduced = 240;
    constexpr float kScale = 255.0f;
    const int32_t limit = (render_state.flags() & kFull) ? kMaxFull : kMaxReduced;
    auto clamp = [limit](int32_t v) { return v < 0 ? 0 : (v > limit ? limit : v); };
    red = clamp(red);
    green = clamp(green);
    blue = clamp(blue);
    const float r = static_cast<float>(red) / kScale;
    const float g = static_cast<float>(green) / kScale;
    const float b = static_cast<float>(blue) / kScale;
    if (render_state.red() == r && render_state.green() == g && render_state.blue() == b) return;
    render_state.set_red(r);
    render_state.set_green(g);
    render_state.set_blue(b);
    const uint32_t packed =
        (static_cast<uint32_t>(red) << 16) | (static_cast<uint32_t>(green) << 8) | static_cast<uint32_t>(blue);
    render_state.set_packed_colour(packed);
    render_state.set_flags(render_state.flags() | kDirtyColors);
}

// 0 when the VMU/TA slot flag is clear, else -1.
int32_t ta_check_idle() {
    GuestFrame frame(4);  // pr
    constexpr uint32_t kSlotFlag = 0x0C032C38;
    return call_game<int32_t>(kSlotFlag) == 0 ? 0 : -1;
}

// Writes a strip of four 32-byte TA vertices at `destination`; each takes three coordinate words from `source`
// (consecutive across the four) and the same word pair (value at `valueAddress`, zero) twice. The first three
// vertices are flagged 0xE0000000, the last 0xF0000000 (end of strip). The empty hook is told where each ends.
void ta_write_strip_vertex(uint32_t destination, uint32_t source, uint32_t valueAddress) {
    GuestFrame frame(32);  // saved r8..r14 and pr
    constexpr uint32_t kHook = 0x0C0375AA;
    constexpr uint32_t kStripFlag = 0xE0000000, kEndFlag = 0xF0000000;
    constexpr uint32_t kVertexCount = 4;
    const uint32_t value = load<uint32_t>(valueAddress);
    const uint32_t landing = ta_queue_destination(destination);
    if (ta_native_enabled() && (ta_fifo_destination(landing) || ta_ram_destination(landing))) {
        // The vertices as values; the hook's only effect, the interrupt safe point of the call, is kept.
        for (uint32_t vertex = 0; vertex < kVertexCount; ++vertex) {
            const Float3 coordinates(source);
            TaVertex out{};
            const uint32_t bits[3] = {coordinates.x_bits(), coordinates.y_bits(), coordinates.z_bits()};
            std::memcpy(&out.x, &bits[0], 4);
            std::memcpy(&out.y, &bits[1], 4);
            std::memcpy(&out.invW, &bits[2], 4);
            out.u = value;
            out.v = 0;
            out.word6 = value;
            out.word7 = 0;
            out.stripEnd = vertex == 3;
            if (ta_fifo_destination(landing))
                ta_native_vertex_direct(out);
            else
                ta_native_run_vertex(landing + vertex * StripVertex::kBytes, out);
            source += 12;
            RC_CHECK(&g_cpu, kHook);
        }
        return;
    }
    for (uint32_t vertex = 0; vertex < kVertexCount; ++vertex) {
        const StripVertex out(destination);
        const Float3 coordinates(source);
        out.set_parameter_word(vertex == 3 ? kEndFlag : kStripFlag);
        out.set_x_bits(coordinates.x_bits());
        out.set_y_bits(coordinates.y_bits());
        out.set_z_bits(coordinates.z_bits());
        source += 12;
        out.set_word_0x10(value);
        out.set_word_0x14(0);
        out.set_word_0x18(value);
        out.set_word_0x1c(0);
        call_game(kHook, destination + 28);
        destination += StripVertex::kBytes;
    }
}

namespace {

// Emits a thin quad around the segment p-q as a four-vertex TA strip. The quad corners are the end points moved by
// the half-extents (a along y, b along x, in the original's operand order); `extendedP` / `extendedQ` select the
// variant of each end whose corners are also shifted along the other axis.
void emit_line_quad(uint32_t destination, uint32_t p, uint32_t q, uint32_t valueAddress, float a, float b,
                    bool extendedP, bool extendedQ) {
    constexpr uint32_t kCornerBytes = 12, kFrameBytes = 52, kCornerBase = 4;
    GuestFrame frame(kFrameBytes);
    auto corner = [&](uint32_t n) { return Float3(frame[kCornerBase + n * kCornerBytes]); };
    const Float3 start(p), end(q);
    const float px = start.x(), py = start.y(), pz = start.z();
    const float qx = end.x(), qy = end.y(), qz = end.z();
    if (extendedP) {
        corner(0).set_x(px + b + a);
        corner(0).set_y(py - a + b);
        corner(1).set_x(px - b + a);
        corner(1).set_y(py + a + b);
    } else {
        corner(0).set_x(px + b);
        corner(0).set_y(py - a);
        corner(1).set_x(px - b);
        corner(1).set_y(py + a);
    }
    corner(0).set_z(pz);
    corner(1).set_z(pz);
    if (extendedQ) {
        corner(2).set_x(qx + b - a);
        corner(2).set_y(qy - a - b);
        corner(3).set_x(qx - b - a);
        corner(3).set_y(qy + a - b);
    } else {
        corner(2).set_x(qx + b);
        corner(2).set_y(qy - a);
        corner(3).set_x(qx - b);
        corner(3).set_y(qy + a);
    }
    corner(2).set_z(qz);
    corner(3).set_z(qz);
    ta_write_strip_vertex(destination, frame[kCornerBase], valueAddress);
}

}  // namespace

void ta_emit_line_seg_whole(uint32_t destination, uint32_t p, uint32_t q, uint32_t valueAddress, float a, float b) {
    emit_line_quad(destination, p, q, valueAddress, a, b, true, true);
}

void ta_emit_line_seg_last_piece(uint32_t destination, uint32_t p, uint32_t q, uint32_t valueAddress, float a,
                                 float b) {
    emit_line_quad(destination, p, q, valueAddress, a, b, true, false);
}

void ta_emit_line_seg_middle_piece(uint32_t destination, uint32_t p, uint32_t q, uint32_t valueAddress, float a,
                                   float b) {
    emit_line_quad(destination, p, q, valueAddress, a, b, false, false);
}

void ta_emit_line_seg_first_piece(uint32_t destination, uint32_t p, uint32_t q, uint32_t valueAddress, float a,
                                  float b) {
    emit_line_quad(destination, p, q, valueAddress, a, b, false, true);
}

// Advances one 40-byte effect slot (table pointer at +12 of the owner). Its position (+0..+8) moves by the velocity
// at +12..+20; the vertical velocity (+16) first loses a fixed decay, and when the height at +4 is no more than
// 0.1 the vertical velocity is zeroed and the height reset to 0.1. The new position goes to +24..+32.
void effect_fade_slot(uint32_t owner, int32_t index) {
    constexpr float kDecay = 0x1.ee3152p-6f, kMinimum = 0x1.999998p-4f;
    const EffectSlot slot(EffectOwner(owner).slots() + static_cast<uint32_t>(index) * EffectSlot::kBytes);
    slot.set_velocity_y(slot.velocity_y() - kDecay);
    if (!(slot.height() > kMinimum)) {
        slot.set_velocity_y(0.0f);
        slot.set_height(kMinimum);
    }
    const float x = slot.x() + slot.velocity_x();
    const float y = slot.height() + slot.velocity_y();
    const float z = slot.z() + slot.velocity_z();
    slot.set_result_z(z);
    slot.set_result_y(y);
    slot.set_result_x(x);
}

// Clears bit 0 of the leading halfword of every 92-byte record of a layer (the records start at the entry's second
// word; the count is the entry's third word, read afresh each time round).
void sprite_layer_clear_flag0_all(int32_t index) {
    constexpr uint16_t kFlagMask = 0xFFFE;
    if (index >= load<int32_t>(kSpriteLayerCount)) return;
    uint32_t record = sprite_layer_get_checked(index);
    if (record == 0) return;
    for (int32_t pass = 0; pass < sprite_entry(index).signed_count(); ++pass) {
        const SpriteRecord92 sprite(record);
        sprite.set_flags(sprite.flags() & kFlagMask);
        record += SpriteRecord92::kBytes;
    }
}

void sprite_layer_clear_flags_all() {
    for (int32_t index = 0; index < load<int32_t>(kSpriteLayerCount); ++index) sprite_layer_clear_flag0_all(index);
}

// Sets bit 0 of the layer's flag halfword for a non-zero `enable`; otherwise ORs in 0xFFFE (sic: the original
// merges the mask with OR, which sets every other bit).
void sprite_layer_set_flag0(int32_t index, int32_t enable) {
    constexpr uint16_t kBit0 = 0x0001, kOtherBits = 0xFFFE;
    if (index >= load<int32_t>(kSpriteLayerCount)) return;
    const SpriteLayerRecord layer(sprite_entry(index).layer());
    layer.set_flags(layer.flags() | (enable != 0 ? kBit0 : kOtherBits));
}

// Stores a halfword at +2 of the record the layer's first word points at.
void sprite_layer_set_field2(int32_t index, uint32_t value) {
    if (index >= load<int32_t>(kSpriteLayerCount)) return;
    SpriteLayerRecord(sprite_entry(index).layer()).set_value(value);
}

// Marks the layer as positioned (bit 1) and stores the two floats at +24 and +28 of its record.
void sprite_layer_set_offset(int32_t index, float x, float y) {
    constexpr uint16_t kPositioned = 0x0002;
    if (index >= load<int32_t>(kSpriteLayerCount)) return;
    if (sprite_layer_get_checked(index) == 0) return;
    const SpriteLayerRecord layer(sprite_entry(index).layer());
    layer.set_flags(layer.flags() | kPositioned);
    layer.set_position_x(x);
    layer.set_position_y(y);
}

// Layer index in 8 bits and a signed 16-bit position pair.
void gfx_set_slot_position(uint32_t index, int32_t x, int32_t y) {
    sprite_layer_set_offset(index & 0xFF, static_cast<float>(static_cast<int16_t>(x)),
                            static_cast<float>(static_cast<int16_t>(y)));
}

// Clips the segment (a, b) against the near plane at the shared near distance (z at +8 of each point), moving the
// end point that lies behind it onto the plane. Returns 0 when both points are behind it, else 1.
int32_t gfx_clip_line_near(uint32_t a, uint32_t b) {
    GuestFrame frame(12);  // saved r13, r14 and pr
    constexpr uint32_t kNearPlane = 0x0C20E19C, kClipOnPlane = 0x0C02D770;
    const float near = load<float>(kNearPlane);
    if (near > Float3(a).z()) {
        if (near > Float3(b).z()) return 0;
        call_game(kClipOnPlane, a, b, a);
    } else if (near > Float3(b).z()) {
        call_game(kClipOnPlane, a, b, b);
    }
    return 1;
}

// Stores three floats into the 176-byte table entry `index` (at +64, +68 and +72) and lets the entry update itself.
void gfx_store_entry(uint32_t index, float first, float second, float third) {
    constexpr uint32_t kUpdateEntry = 0x0C02A310;
    const uint32_t values = TableEntry(TableEntry::kAddress + index * TableEntry::kBytes).values_address();
    const Float3 triple(values);
    triple.set_x(first);
    triple.set_y(second);
    triple.set_z(third);
    tail_call_game(kUpdateEntry, values);
}

// Runs the line-list core on the matrix one level below the stack top.
void gfx_draw_lines_default() {
    constexpr uint32_t kMatrixBytes = 64;
    constexpr uint32_t kLinesCore = 0x0C029420;
    tail_call_game(kLinesCore, load<uint32_t>(MatrixStack::kAddress + MatrixStack::kTop) - kMatrixBytes);
}

// Draws the model number held in field +24 of the effect record.
void effect_draw_model(uint32_t effect) {
    constexpr uint32_t kDrawModelUnit = 0x0C1145A6;
    tail_call_game(kDrawModelUnit, EffectModelRecord(effect).model());
}

// Applies pending render-state changes: bit 0 fog (density, table and colour), bit 1 a default state table,
// bit 7 the palette. Each bit is cleared as it is handled.
void gfx_apply_dirty_render_state() {
    GuestFrame frame(8);  // saved r13 and pr
    constexpr uint32_t kDirtyFog = 0x01, kDirtyDefaults = 0x02, kDirtyPalette = 0x80;
    constexpr uint32_t kFloatPack = 0x0C028160, kApplyFogDensity = 0x0C028140, kSetFogTable = 0x0C028150;
    constexpr uint32_t kApplyFogColor = 0x0C028100, kApplyDefaults = 0x0C025C90, kPalFlush = 0x0C025880;
    constexpr uint32_t kOpaqueAlpha = 0xFF000000;
    auto clear = [](uint32_t bit) { render_state.set_flags(render_state.flags() & ~bit); };
    if (render_state.flags() & kDirtyFog) {
        const uint32_t packed = call_game<uint32_t>(kFloatPack, render_state.fog_density());
        call_game(kApplyFogDensity, packed);
        call_game(kSetFogTable, render_state.fog_table_address());
        call_game(kApplyFogColor, render_state.packed_colour() | kOpaqueAlpha);
        clear(kDirtyFog);
    }
    if (render_state.flags() & kDirtyDefaults) {
        const uint32_t table = render_state.default_table();
        call_game(kApplyDefaults, table, table, table);
        clear(kDirtyDefaults);
    }
    if (render_state.flags() & kDirtyPalette) {
        call_game(kPalFlush);
        clear(kDirtyPalette);
    }
}

// Rebuilds the view buffers: stores the vector registers into three buffers around a line-core pass, then loads the
// first buffer back as the current matrix.
void gfx_compose_view_matrices() {
    constexpr uint32_t kStoreVector = 0x0C0289F0, kViewBuffer = 0x0C1AD650;
    constexpr uint32_t kScreenMatrix = 0x0C1AD538, kBuildScreen = 0x0C02B450, kLinesCore = 0x0C029420;
    constexpr uint32_t kBufferB = 0x0C1AD5D0, kBufferC = 0x0C1AD610, kLoadMatrix = 0x0C0290D0;
    {
        GuestFrame frame(12);  // saved r13, r14 and pr
        call_game(kStoreVector, kViewBuffer);
        call_game(kBuildScreen, kScreenMatrix);
        call_game(kLinesCore, kViewBuffer);
        call_game(kStoreVector, kBufferB);
        call_game(kStoreVector, kBufferC);
    }
    tail_call_game(kLoadMatrix, kViewBuffer);
}

// Stores three integers at +32..+40 of the layer's record and the same values divided by 31 as floats at
// +44..+52.
void sprite_layer_set_position(int32_t index, int32_t first, int32_t second, int32_t third) {
    constexpr float kMaximum = 31.0f;
    if (index >= load<int32_t>(kSpriteLayerCount)) return;
    const SpriteLayerRecord layer(sprite_entry(index).layer());
    layer.set_channel_first(first);
    layer.set_channel_second(second);
    layer.set_channel_third(third);
    layer.set_scaled_first(static_cast<float>(first) / kMaximum);
    layer.set_scaled_second(static_cast<float>(second) / kMaximum);
    layer.set_scaled_third(static_cast<float>(third) / kMaximum);
}

// Stores `value` at +20 of the layer's record (when non-zero and the layer has a second word), then hands the
// value on to the next stage.
void sprite_layer_set_handler(int32_t index, uint32_t value) {
    constexpr uint32_t kNextStage = 0x0C026130;
    {
        GuestFrame frame(12);  // saved r13, r14 and pr
        if (index >= load<int32_t>(kSpriteLayerCount)) return;
        if (sprite_layer_get_checked(index) == 0) return;
        if (value != 0) SpriteLayerRecord(sprite_entry(index).layer()).set_handler(value);
    }
    tail_call_game(kNextStage, value);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C114502, gfx_flush_dirty_state, game::gfx::gfx_flush_dirty_state)
VS2_GAME_FUNCTION(0x0C1144D6, gfx_flush_dirty_state_and_scale, game::gfx::gfx_flush_dirty_state_and_scale)
VS2_GAME_FUNCTION(0x0C025980, gfx_flush_frame, game::gfx::gfx_flush_frame)
VS2_GAME_FUNCTION(0x0C025880, pal_flush, game::gfx::pal_flush)
VS2_GAME_FUNCTION(0x0C029F40, gfx_mtx_translate_neg, game::gfx::gfx_mtx_translate_neg)
VS2_GAME_FUNCTION(0x0C028810, gfx_mtx_copy16, game::gfx::gfx_mtx_copy16)
VS2_GAME_FUNCTION(0x0C122C7E, sprite_layer_draw_all, game::gfx::sprite_layer_draw_all)
VS2_GAME_FUNCTION(0x0C1225DC, sprite_layer_get_checked, game::gfx::sprite_layer_get_checked)
VS2_GAME_FUNCTION(0x0C122F0A, sprite_layer_clear_flag4, game::gfx::sprite_layer_clear_flag4)
VS2_GAME_FUNCTION(0x0C122638, sprite_layer_get_scale, game::gfx::sprite_layer_get_scale)
VS2_GAME_FUNCTION(0x0C114DA6, gfx_set_color_u8x3, game::gfx::gfx_set_color_u8x3)
VS2_GAME_FUNCTION(0x0C023004, ta_check_idle, game::gfx::ta_check_idle)
VS2_GAME_FUNCTION(0x0C02DAF0, ta_write_strip_vertex, game::gfx::ta_write_strip_vertex)
VS2_GAME_FUNCTION(0x0C02DB70, ta_emit_line_seg_whole, game::gfx::ta_emit_line_seg_whole)
VS2_GAME_FUNCTION(0x0C02DC00, ta_emit_line_seg_last_piece, game::gfx::ta_emit_line_seg_last_piece)
VS2_GAME_FUNCTION(0x0C02DC80, ta_emit_line_seg_middle_piece, game::gfx::ta_emit_line_seg_middle_piece)
VS2_GAME_FUNCTION(0x0C02DD00, ta_emit_line_seg_first_piece, game::gfx::ta_emit_line_seg_first_piece)
VS2_GAME_FUNCTION(0x0C0CB164, effect_fade_slot, game::gfx::effect_fade_slot)
VS2_GAME_FUNCTION(0x0C122C3C, sprite_layer_clear_flag0_all, game::gfx::sprite_layer_clear_flag0_all)
VS2_GAME_FUNCTION(0x0C122CC0, sprite_layer_clear_flags_all, game::gfx::sprite_layer_clear_flags_all)
VS2_GAME_FUNCTION(0x0C1226C0, sprite_layer_set_flag0, game::gfx::sprite_layer_set_flag0)
VS2_GAME_FUNCTION(0x0C12269E, sprite_layer_set_field2, game::gfx::sprite_layer_set_field2)
VS2_GAME_FUNCTION(0x0C122DDE, sprite_layer_set_offset, game::gfx::sprite_layer_set_offset)
VS2_GAME_FUNCTION(0x0C0EC1DC, gfx_set_slot_position, game::gfx::gfx_set_slot_position)
VS2_GAME_FUNCTION(0x0C02DA80, gfx_clip_line_near, game::gfx::gfx_clip_line_near)
VS2_GAME_FUNCTION(0x0C028200, gfx_store_entry, game::gfx::gfx_store_entry)
VS2_GAME_FUNCTION(0x0C0294E0, gfx_draw_lines_default, game::gfx::gfx_draw_lines_default)
VS2_GAME_FUNCTION(0x0C0CBB1A, effect_draw_model, game::gfx::effect_draw_model)
VS2_GAME_FUNCTION(0x0C114178, gfx_apply_dirty_render_state, game::gfx::gfx_apply_dirty_render_state)
VS2_GAME_FUNCTION(0x0C02B490, gfx_compose_view_matrices, game::gfx::gfx_compose_view_matrices)
VS2_GAME_FUNCTION(0x0C1226E8, sprite_layer_set_position, game::gfx::sprite_layer_set_position)
VS2_GAME_FUNCTION(0x0C122ED0, sprite_layer_set_handler, game::gfx::sprite_layer_set_handler)
