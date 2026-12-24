// Views of the graphics subsystem's records in game memory.
//
// One view per record kind, one accessor per field; the comment on each accessor gives the field's offset and
// meaning. A view only holds the record's address - every accessor is exactly one load or store of the
// stated width and signedness.
#pragma once
#include <cstdint>

#include "guest.h"

namespace vs2::game::gfx {

// Three consecutive floats (x, y, z): a point or a vector. The *_bits accessors move the same words as raw
// 32-bit values (a bit copy where the original does not treat them as floats).
class Float3 : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    float x() const { return load<float>(at(0)); }
    float y() const { return load<float>(at(4)); }
    float z() const { return load<float>(at(8)); }
    void set_x(float v) const { store<float>(at(0), v); }
    void set_y(float v) const { store<float>(at(4), v); }
    void set_z(float v) const { store<float>(at(8), v); }
    uint32_t x_bits() const { return load<uint32_t>(at(0)); }
    uint32_t y_bits() const { return load<uint32_t>(at(4)); }
    uint32_t z_bits() const { return load<uint32_t>(at(8)); }
    void set_x_bits(uint32_t v) const { store<uint32_t>(at(0), v); }
    void set_y_bits(uint32_t v) const { store<uint32_t>(at(4), v); }
    void set_z_bits(uint32_t v) const { store<uint32_t>(at(8), v); }
};

// Four consecutive floats (x, y, z, w).
class Float4 : public Float3 {
public:
    using Float3::Float3;
    float w() const { return load<float>(at(12)); }
    void set_w(float v) const { store<float>(at(12), v); }
    uint32_t w_bits() const { return load<uint32_t>(at(12)); }
    void set_w_bits(uint32_t v) const { store<uint32_t>(at(12), v); }
};

// A 4x4 float matrix, column-major: element (row r, column c) is index r + 4 * c (see matrix.h).
class Matrix4 : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    float element(uint32_t index) const { return load<float>(at(4 * index)); }
    void set_element(uint32_t index, float v) const { store<float>(at(4 * index), v); }
    uint32_t element_bits(uint32_t index) const { return load<uint32_t>(at(4 * index)); }
    void set_element_bits(uint32_t index, uint32_t v) const { store<uint32_t>(at(4 * index), v); }
};

// --- Animation slots (anim_slots.cpp) --------------------------------------------------------------------

// One of an animation slot's 40-byte point records: a position, three cleared words, and a second copy of the
// position.
class AnimPoint : public Float3 {
public:
    using Float3::Float3;
    static constexpr uint32_t kBytes = 40;
    void set_cleared_0x0c(float v) const { store<float>(at(12), v); }   // reset to zero
    void set_cleared_0x10(float v) const { store<float>(at(16), v); }   // reset to zero
    void set_cleared_0x14(float v) const { store<float>(at(20), v); }   // reset to zero
    void set_copy_x(float v) const { store<float>(at(24), v); }         // second copy of the position
    void set_copy_y(float v) const { store<float>(at(28), v); }
    void set_copy_z(float v) const { store<float>(at(32), v); }
};

// An animation slot: state, point count, point table, target table, kind and the resource id derived from it.
class AnimSlot : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_state(uint32_t v) const { store<uint32_t>(at(0), v); }
    int32_t point_count() const { return load<int32_t>(at(4)); }
    void set_point_count(uint32_t v) const { store<uint32_t>(at(4), v); }
    void set_time(float v) const { store<float>(at(8), v); }
    void set_points(uint32_t v) const { store<uint32_t>(at(12), v); }
    void set_targets(uint32_t v) const { store<uint32_t>(at(16), v); }
    uint32_t points() const { return load<uint32_t>(at(12)); }    // 40-byte AnimPoint records
    uint32_t targets() const { return load<uint32_t>(at(16)); }   // per point: two target pointers (0: none)
    uint32_t kind() const { return load<uint32_t>(at(20)); }
    void set_kind(uint32_t v) const { store<uint32_t>(at(20), v); }
    uint32_t resource() const { return load<uint32_t>(at(24)); }
    void set_resource(uint32_t v) const { store<uint32_t>(at(24), v); }
};

// --- Viewport and clipping (viewport.cpp) ----------------------------------------------------------------

// The clip planes written by gfx_set_clip_planes.
class ClipPlanes : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_second(float v) const { store<float>(at(0), v); }           // the second argument as given
    void set_negated_first(float v) const { store<float>(at(4), v); }    // the first argument, negated
};

// Two adjacent words of a clip routine's literal pool, patched to select the routine's variant.
class PatchedPair : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_first(uint32_t v) const { store<uint32_t>(at(0), v); }
    void set_second(uint32_t v) const { store<uint32_t>(at(4), v); }
};

// Two scale factors with their reciprocals.
class ScaleBlock : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_inverse_first(float v) const { store<float>(at(0), v); }
    void set_inverse_second(float v) const { store<float>(at(4), v); }
    void set_first(float v) const { store<float>(at(8), v); }
    void set_second(float v) const { store<float>(at(12), v); }
};

// The screen bounds of the line clipper, each to be multiplied by a point's depth.
class OutcodeBounds : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    float right() const { return load<float>(at(0)); }
    float top() const { return load<float>(at(4)); }
    float left() const { return load<float>(at(8)); }
    float bottom() const { return load<float>(at(12)); }
};

// The matrix mapping normalised device coordinates to the screen (gfx_screen_matrix), as element indices of a
// Matrix4: the diagonal scales and the translation row.
struct ScreenMatrix {
    static constexpr uint32_t kScaleX = 0, kScaleY = 5, kScaleZ = 10;
    static constexpr uint32_t kTranslateX = 12, kTranslateY = 13, kTranslateZ = 14, kCornerW = 15;
};

// --- Render state (render_state.cpp, render_colour.cpp, draw_misc.cpp, palette_load.cpp, gfx_state_init.cpp) ---

// The graphics library's render state block. The first word holds dirty bits for the flush routines plus a few
// state bits; the rest are the colour, blend, offset, scale and fog settings the setters edit.
class RenderState : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kAddress = 0x0C361F3C;
    static constexpr uint32_t kFogTableEntries = 129;

    uint32_t flags() const { return load<uint32_t>(at(0)); }
    void set_flags(uint32_t v) const { store<uint32_t>(at(0), v); }
    void set_palette_format(uint32_t v) const { store<uint32_t>(at(4), v); }
    int32_t palette_format() const { return load<int32_t>(at(4)); }              // as the PVR's PAL_RAM_CTRL
    uint32_t default_table() const { return load<uint32_t>(at(8)); }  // argument of the default-state apply
    uint32_t packed_colour() const { return load<uint32_t>(at(24)); }  // 0x00RRGGBB; also the fog colour
    void set_packed_colour(uint32_t v) const { store<uint32_t>(at(24), v); }
    float red() const { return load<float>(at(28)); }
    float green() const { return load<float>(at(32)); }
    float blue() const { return load<float>(at(36)); }
    void set_red(float v) const { store<float>(at(28), v); }
    void set_green(float v) const { store<float>(at(32), v); }
    void set_blue(float v) const { store<float>(at(36), v); }
    float scale_first() const { return load<float>(at(40)); }
    float scale_second() const { return load<float>(at(44)); }
    void set_scale_first(float v) const { store<float>(at(40), v); }
    void set_scale_second(float v) const { store<float>(at(44), v); }
    void set_word_0x30(uint32_t v) const { store<uint32_t>(at(48), v); }
    float offset_x() const { return load<float>(at(84)); }
    float offset_y() const { return load<float>(at(88)); }
    float offset_z() const { return load<float>(at(92)); }
    float blend_first() const { return load<float>(at(96)); }
    float mask_colour_first() const { return load<float>(at(100)); }
    float mask_colour_third() const { return load<float>(at(104)); }
    float mask_colour_second() const { return load<float>(at(108)); }
    float blend_second() const { return load<float>(at(112)); }
    uint32_t model_matrix() const { return at(128); }  // 4x4 matrix (0C361FBC) models are drawn relative to
    void set_offset_x(float v) const { store<float>(at(84), v); }
    void set_offset_y(float v) const { store<float>(at(88), v); }
    void set_offset_z(float v) const { store<float>(at(92), v); }
    void set_blend_first(float v) const { store<float>(at(96), v); }
    // The second colour triple, written by the "alt" setters in the order (first, third, second).
    void set_mask_colour_first(float v) const { store<float>(at(100), v); }
    void set_mask_colour_second(float v) const { store<float>(at(108), v); }
    void set_mask_colour_third(float v) const { store<float>(at(104), v); }
    void set_blend_second(float v) const { store<float>(at(112), v); }
    // The first colour triple, written in the order (first, third, second).
    void set_colour_first(float v) const { store<float>(at(116), v); }
    void set_colour_second(float v) const { store<float>(at(124), v); }
    void set_colour_third(float v) const { store<float>(at(120), v); }
    float fog_density() const { return load<float>(at(256)); }
    void set_fog_density(float v) const { store<float>(at(256), v); }
    uint32_t fog_table_address() const { return at(260); }
    void set_fog_table_entry(uint32_t index, float v) const { store<float>(at(260 + 4 * index), v); }
};

// --- Sprite layers (draw_misc.cpp, render_state.cpp) -----------------------------------------------------

// A sprite layer's record (the first word of its table entry points at it).
class SpriteLayerRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint16_t flags() const {
        return load<uint16_t>(at(0));
    }  // bit 0 enabled, bit 1 positioned, bit 2 set by the layer code
    void set_flags(uint16_t v) const { store<uint16_t>(at(0), v); }
    uint16_t value() const { return load<uint16_t>(at(2)); }  // small number selecting the layer's scale
    void set_value(uint16_t v) const { store<uint16_t>(at(2), v); }
    void set_handler(uint32_t v) const { store<uint32_t>(at(20), v); }
    void set_position_x(float v) const { store<float>(at(24), v); }
    void set_position_y(float v) const { store<float>(at(28), v); }
    void set_channel_first(int32_t v) const { store<int32_t>(at(32), v); }  // three 0..31 channel values
    void set_channel_second(int32_t v) const { store<int32_t>(at(36), v); }
    void set_channel_third(int32_t v) const { store<int32_t>(at(40), v); }
    void set_scaled_first(float v) const { store<float>(at(44), v); }  // the channels divided by 31
    void set_scaled_second(float v) const { store<float>(at(48), v); }
    void set_scaled_third(float v) const { store<float>(at(52), v); }
};

// One of the 92-byte sprite records of a layer; it starts with a flag halfword.
class SpriteRecord92 : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kBytes = 92;
    uint16_t flags() const { return load<uint16_t>(at(0)); }
    void set_flags(uint16_t v) const { store<uint16_t>(at(0), v); }
};

// A 12-byte entry of the sprite layer table.
class SpriteLayerEntry : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kBytes = 12;
    uint32_t layer() const { return load<uint32_t>(at(0)); }  // address of the SpriteLayerRecord
    uint32_t sprites() const { return load<uint32_t>(at(4)); }  // address of the first SpriteRecord92 (0: none)
    uint32_t count() const { return load<uint32_t>(at(8)); }  // number of sprite records
    int32_t signed_count() const { return load<int32_t>(at(8)); }
};

// --- Effect colour / fade block (render_state.cpp) -------------------------------------------------------

class EffectColour : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kAddress = 0x0C35DECC;
    void set_colour_a(uint8_t v) const { store<uint8_t>(at(0), v); }
    void set_colour_b(uint8_t v) const { store<uint8_t>(at(1), v); }
    void set_fade_a(uint8_t v) const { store<uint8_t>(at(2), v); }
    void set_fade_b(uint8_t v) const { store<uint8_t>(at(3), v); }
    void set_word_0x08(uint32_t v) const { store<uint32_t>(at(8), v); }
    void set_word_0x0c(uint32_t v) const { store<uint32_t>(at(12), v); }
    void set_word_0x10(uint32_t v) const { store<uint32_t>(at(16), v); }
    void set_word_0x14(uint32_t v) const { store<uint32_t>(at(20), v); }
    void set_word_0x18(uint32_t v) const { store<uint32_t>(at(24), v); }
    void set_byte_0x1c(uint8_t v) const { store<uint8_t>(at(28), v); }
};

// --- Draw-misc records (draw_misc.cpp) --------------------------------------------------------------------

// A 32-byte vertex of the tile accelerator's strip.
class StripVertex : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kBytes = 32;
    void set_parameter_word(uint32_t v) const {
        bus::store<uint32_t>(at(0), v);
    }  // 0xE0000000, or 0xF0000000 on the last vertex
    void set_x(float v) const { bus::store<float>(at(4), v); }
    void set_y(float v) const { bus::store<float>(at(8), v); }
    void set_z(float v) const { bus::store<float>(at(12), v); }
    void set_x_bits(uint32_t v) const { bus::store<uint32_t>(at(4), v); }
    void set_y_bits(uint32_t v) const { bus::store<uint32_t>(at(8), v); }
    void set_z_bits(uint32_t v) const { bus::store<uint32_t>(at(12), v); }
    void set_word_0x10(uint32_t v) const { bus::store<uint32_t>(at(16), v); }
    void set_word_0x14(uint32_t v) const { bus::store<uint32_t>(at(20), v); }
    void set_word_0x18(uint32_t v) const { bus::store<uint32_t>(at(24), v); }
    void set_word_0x1c(uint32_t v) const { bus::store<uint32_t>(at(28), v); }
};

// A 40-byte effect slot: position, velocity and the position after the step.
class EffectSlot : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kBytes = 40;
    float x() const { return load<float>(at(0)); }
    float height() const { return load<float>(at(4)); }
    void set_height(float v) const { store<float>(at(4), v); }
    float z() const { return load<float>(at(8)); }
    float velocity_x() const { return load<float>(at(12)); }
    float velocity_y() const { return load<float>(at(16)); }
    void set_velocity_y(float v) const { store<float>(at(16), v); }
    float velocity_z() const { return load<float>(at(20)); }
    void set_result_x(float v) const { store<float>(at(24), v); }
    void set_result_y(float v) const { store<float>(at(28), v); }
    void set_result_z(float v) const { store<float>(at(32), v); }
};

// An effect owner: the table of its slots.
class EffectOwner : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t slots() const { return load<uint32_t>(at(12)); }  // address of the EffectSlot table
};

// An effect record: the model number it draws.
class EffectModelRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t model() const { return load<uint32_t>(at(24)); }
};

// A 176-byte entry of the entry table.
class TableEntry : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kAddress = 0x0C1AC6B4, kBytes = 176;
    int16_t dirty_word() const { return load<int16_t>(at(0)); }
    void set_flag_0x00(uint16_t v) const {
        store<uint16_t>(at(0), v);
    }  // halfword; its entry bit is mirrored in the mask word
    void set_flag_0x02(uint16_t v) const { store<uint16_t>(at(2), v); }
    uint32_t vector_word(uint32_t i) const { return load<uint32_t>(at(20 + 4 * i)); }  // four words from +20
    void set_vector_word(uint32_t i, uint32_t v) const { store<uint32_t>(at(20 + 4 * i), v); }
    uint32_t values_address() const { return at(64); }  // a float triple, set by gfx_store_entry
};

// --- Graphics state blocks (gfx_state.cpp) ---------------------------------------------------------------

// The graphics context block filled by gfx_setup_ctx_block (0x0C1AC028).
class GfxContext : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kAddress = 0x0C1AC028;
    void set_size(int32_t v) const { store<int32_t>(at(0), v); }
    uint32_t change_flags() const { return load<uint32_t>(at(4)); }  // bit 4: latency changed
    void set_change_flags(uint32_t v) const { store<uint32_t>(at(4), v); }
    void set_sub_block(uint32_t v) const { store<uint32_t>(at(8), v); }  // address of the pointer pair at +96
    void set_word_0x0c(int32_t v) const { store<int32_t>(at(12), v); }
    void set_width(int32_t v) const { store<int32_t>(at(16), v); }
    void set_word_0x14(uint32_t v) const { store<uint32_t>(at(20), v); }
    void set_word_0x18(uint32_t v) const { store<uint32_t>(at(24), v); }
    void set_pointer(uint32_t v) const { store<uint32_t>(at(28), v); }  // also set by gfx_set_ctx_ptr
    void set_buffer(uint32_t v) const { store<uint32_t>(at(32), v); }
    void set_uncached_address(uint32_t v) const { store<uint32_t>(at(36), v); }
    void set_buffer_size(uint32_t v) const { store<uint32_t>(at(40), v); }
    void set_float_0x2c(float v) const { store<float>(at(44), v); }
    void set_float_0x30(float v) const { store<float>(at(48), v); }
    void set_float_0x34(float v) const { store<float>(at(52), v); }
    void set_float_0x38(float v) const { store<float>(at(56), v); }
    void set_float_0x3c(float v) const { store<float>(at(60), v); }
    void set_latency(uint32_t v) const { store<uint32_t>(at(92), v); }  // pending latency model
    uint32_t configuration_pending() const {
        return load<uint32_t>(at(112));
    }  // 1: settings are stored for the later Kamui init
    uint32_t sub_block_address() const { return at(96); }
    void set_sub_pointer_first(uint32_t v) const { store<uint32_t>(at(96), v); }
    void set_sub_pointer_second(uint32_t v) const { store<uint32_t>(at(100), v); }
    void set_counter(uint32_t v) const { store<uint32_t>(at(104), v); }
    void set_counter_b(uint32_t v) const { store<uint32_t>(at(108), v); }
};

// Shadow words of the polygon/TA control registers (0x0C1AC470).
class RegisterShadow : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kAddress = 0x0C1AC470;
    uint32_t word_0x00() const { return load<uint32_t>(at(0)); }
    void set_word_0x00(uint32_t v) const { store<uint32_t>(at(0), v); }
    uint32_t word_0x08() const { return load<uint32_t>(at(8)); }
    void set_word_0x08(uint32_t v) const { store<uint32_t>(at(8), v); }
    void set_word_0x04(uint32_t v) const { store<uint32_t>(at(4), v); }
    void set_word_0x10(int32_t v) const { store<int32_t>(at(16), v); }
    void set_packed_control(uint32_t v) const { store<uint32_t>(at(12), v); }  // packed by gfx_pack_control_word
    void set_control_argument(uint32_t v) const { store<uint32_t>(at(20), v); }
};

// The block whose flags gfx_pack_control_word packs (0x0C1AC488).
class ControlSource : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kAddress = 0x0C1AC488;
    uint32_t word_0x08() const { return load<uint32_t>(at(8)); }
    uint32_t flags() const { return load<uint32_t>(at(24)); }
    uint32_t word_0x1c() const { return load<uint32_t>(at(28)); }
};

// --- Small records (effect_records.cpp, matrix_stack_setup.cpp, object_pair.cpp) -----------------------------

// An effect record: type tag and two state bytes.
class EffectRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_type_tag(uint32_t v) const { store<uint32_t>(at(4), v); }
    void set_state_0x08(uint8_t v) const { store<uint8_t>(at(8), v); }
    void set_state_0x09(uint8_t v) const { store<uint8_t>(at(9), v); }
};

// A matrix stack descriptor (see MatrixStack in matrix.h): depth and capacity, base and the address where the
// next push stores.
class MatrixStackRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_depth(uint16_t v) const { store<uint16_t>(at(0), v); }
    void set_capacity(uint16_t v) const { store<uint16_t>(at(2), v); }
    uint32_t base() const { return load<uint32_t>(at(4)); }
    void set_base(uint32_t v) const { store<uint32_t>(at(4), v); }
    uint32_t top() const { return load<uint32_t>(at(8)); }
    void set_top(uint32_t v) const { store<uint32_t>(at(8), v); }
};

// A pair record binding two entries of an object's table.
class ObjectPair : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t first_index() const { return load<uint32_t>(at(0)); }
    uint32_t second_index() const { return load<uint32_t>(at(4)); }
    uint32_t word_0x28() const { return load<uint32_t>(at(40)); }
    uint32_t word_0x2c() const { return load<uint32_t>(at(44)); }
    void set_first_index(uint32_t v) const { store<uint32_t>(at(0), v); }
    void set_second_index(uint32_t v) const { store<uint32_t>(at(4), v); }
    void set_first_entry(uint32_t v) const { store<uint32_t>(at(8), v); }  // cached entry pointer
    void set_second_entry(uint32_t v) const { store<uint32_t>(at(12), v); }  // cached entry pointer
    void set_word_0x28(uint32_t v) const { store<uint32_t>(at(40), v); }
    void set_word_0x2c(uint32_t v) const { store<uint32_t>(at(44), v); }
    uint32_t block_0x10() const { return at(16); }  // 22 bytes, cleared by the reset
    uint32_t block_0x30() const { return at(48); }  // 136 bytes
    uint32_t block_0x140() const { return at(320); }  // 88 bytes
    uint32_t block_0x1f0() const { return at(496); }  // 88 bytes
    uint32_t block_0x2f8() const { return at(760); }  // 280 bytes
    uint32_t block_0x410() const { return at(1040); }  // 88 bytes
};

// --- Font banks (text_glyphs.cpp) --------------------------------------------------------------------------

// An 8-byte entry of the font-bank table: whether token lookup is indexed by the cursor, and the bank's string.
class FontBank : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kBytes = 8;
    uint32_t uses_cursor() const { return load<uint32_t>(at(0)); }
    uint32_t string() const { return load<uint32_t>(at(4)); }
};

// --- Model drawing (model_draw.cpp) --------------------------------------------------------------------------------

// An entry of the model table.
class ModelEntry : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int32_t first_word() const { return load<int32_t>(at(0)); }  // negative: skipped by the submit path
    uint32_t flags() const { return load<uint32_t>(at(4)); }  // bit 0 whole draw, bit 1 camera basis valid
    uint32_t attributes() const { return load<uint32_t>(at(24)); }  // 0: nothing to draw
};

// The 12-byte parameter block handed to the vertex emitter.
class DrawParameters : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_attributes(uint32_t v) const { store<uint32_t>(at(0), v); }
    void set_word_0x04(uint32_t v) const { store<uint32_t>(at(4), v); }
    void set_source(uint32_t v) const { store<uint32_t>(at(8), v); }
};

// A 24-byte vertex of a normal-mapped strip: position (+0) and normal (+12), three floats each.
class NormalVertex : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kBytes = 24;
    uint32_t position() const { return at(0); }
    uint32_t normal() const { return at(12); }
};

// --- Textures (texture_pool.cpp, texture_slots.cpp) ---------------------------------------------------------

// A texture header of the texture pool.
class TextureHeader : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_control_word(uint32_t v) const { store<uint32_t>(at(0), v); }
    void set_word_0x04(uint32_t v) const { store<uint32_t>(at(4), v); }
    uint32_t size_word() const { return load<uint32_t>(at(8)); }  // size codes in bits 0-2 and 3-5
    void set_size_word(uint32_t v) const { store<uint32_t>(at(8), v); }
    uint32_t format_word() const { return load<uint32_t>(at(12)); }  // pixel format in bits 27-29
    void set_format_word(uint32_t v) const { store<uint32_t>(at(12), v); }
    void set_alpha_flag(uint16_t v) const { store<uint16_t>(at(20), v); }  // 1 for the formats with alpha
    void set_scale_u(float v) const { store<float>(at(24), v); }
    void set_scale_v(float v) const { store<float>(at(28), v); }
};

// An 8-byte entry of a texture entry table.
class TextureEntry : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_link_0x00(uint16_t v) const { store<uint16_t>(at(0), v); }  // 0xFFFF: free
    void set_byte_0x02(uint8_t v) const { store<uint8_t>(at(2), v); }
    void set_byte_0x03(uint8_t v) const { store<uint8_t>(at(3), v); }
    void set_half_0x04(uint16_t v) const { store<uint16_t>(at(4), v); }
    void set_link_0x06(uint16_t v) const { store<uint16_t>(at(6), v); }  // 0xFFFF: free
};

// A block of consecutive 32-bit words addressed by word index.
class WordBlock : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t word(uint32_t index) const { return load<uint32_t>(at(4 * index)); }
    void set_word(uint32_t index, uint32_t v) const { store<uint32_t>(at(4 * index), v); }
};

// The display block's frame geometry (0x0C20F31C, fields from +72).
class FrameGeometry : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kAddress = 0x0C20F31C;
    void set_width(uint32_t v) const { store<uint32_t>(at(72), v); }
    uint32_t width() const { return load<uint32_t>(at(72)); }
    void set_height(int32_t v) const { store<int32_t>(at(76), v); }
    uint32_t height() const { return load<uint32_t>(at(76)); }
    void set_depth_code(uint32_t v) const { store<uint32_t>(at(80), v); }
    uint32_t depth_code() const { return load<uint32_t>(at(80)); }
    void set_area(uint32_t v) const { store<uint32_t>(at(96), v); }
};

// --- Models (model_motion.cpp, anim_pose.cpp) ---------------------------------------------------------------

// The mesh and animation fields of a model record.
class Model : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t flags() const { return load<uint32_t>(at(24)); }  // bit 1: mirrored
    int16_t mesh_frame() const { return load<int16_t>(at(68)); }  // index into the mesh bank
    uint16_t animation_length() const { return load<uint16_t>(at(70)); }  // frames
    void set_mesh_header_word(int16_t v) const { store<int16_t>(at(70), v); }  // first halfword of the mesh header
    uint16_t time_frame() const { return load<uint16_t>(at(72)); }
    uint16_t time_subframe() const { return load<uint16_t>(at(74)); }
    uint32_t channel_mask() const { return load<uint32_t>(at(84)); }
    int16_t envelope_start() const { return load<int16_t>(at(88)); }
    int16_t envelope_peak() const { return load<int16_t>(at(90)); }
    int16_t envelope_end() const { return load<int16_t>(at(92)); }
    float envelope_amount() const { return load<float>(at(96)); }
    uint32_t mesh_descriptor() const { return load<uint32_t>(at(100)); }  // also the animation header pointer
    uint32_t animation() const { return load<uint32_t>(at(100)); }
    uint32_t envelope_channel(uint32_t index) const {
        return at(132 + 12 * index);
    }  // 12-byte channels; first float used
    uint32_t pose() const { return at(212); }
};

// An entry of the mesh bank (12 bytes): three offsets from the bank start.
class MeshBankEntry : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kBytes = 12;
    uint32_t header_offset() const { return load<uint32_t>(at(0)); }
    uint32_t second_offset() const { return load<uint32_t>(at(4)); }
    uint32_t third_offset() const { return load<uint32_t>(at(8)); }
};

// The descriptor a model's mesh is unpacked into.
class MeshDescriptor : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_vertex_data(uint32_t v) const { store<uint32_t>(at(0), v); }
    void set_second(uint32_t v) const { store<uint32_t>(at(4), v); }
    void set_third(uint32_t v) const { store<uint32_t>(at(8), v); }
    void set_unpacked(uint32_t i, uint32_t v) const { store<uint32_t>(at(12 + 4 * i), v); }
};

// Per-parity TA buffer record (32 bytes at 0x0C23AACC + 32 * parity): the region base, the object list buffer
// bounds and the ISP/parameter buffer bounds handed to the PVR.
class TaBuffers : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kBase = 0x0C23AACC, kBytes = 32;
    uint32_t region_base() const { return load<uint32_t>(at(0)); }
    uint32_t list_base() const { return load<uint32_t>(at(8)); }  // object list start
    uint32_t list_limit() const { return load<uint32_t>(at(12)); }
    uint32_t next_block_init() const { return load<uint32_t>(at(16)); }
    uint32_t isp_base() const { return load<uint32_t>(at(20)); }  // ISP/parameter start
    uint32_t isp_limit() const { return load<uint32_t>(at(24)); }
};

}  // namespace vs2::game::gfx
