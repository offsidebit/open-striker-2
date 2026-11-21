// Record views of the engine rewrites: asset blocks and sprite rectangles.
// Offsets are bytes from the start of the record in game memory.
#pragma once
#include <cstdint>

#include "guest.h"

namespace vs2::game::engine {

// Header of an asset block (an "asset entry" to the texture-bank code).
class AssetBlock : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t flags_address() const { return at(0); }
    uint32_t flags() const { return load<uint32_t>(at(0)); }
    uint32_t part_count() const { return load<uint16_t>(at(12)); }         // entries in the table at +16
    uint32_t entry_count() const { return part_count(); }
    uint32_t sub_entry_count() const { return load<uint16_t>(at(14)); }    // 16-byte records in the table at +20
    uint32_t table_address() const { return at(16); }
    uint32_t table() const { return load<uint32_t>(at(16)); }              // pointer to the part pointers
    uint32_t sub_entries_address() const { return at(20); }
    uint32_t sub_entries() const { return load<uint32_t>(at(20)); }
    uint32_t bank_address() const { return at(32); }
    uint32_t bank() const { return load<uint16_t>(at(32)); }               // texture bank id
    uint32_t sub_bank() const { return load<uint16_t>(at(34)); }           // second bank id
    uint32_t sub_bank_address() const { return at(34); }
    void clear_sub_bank() const { store<uint16_t>(at(34), 0); }
    void clear_bank() const { store<uint16_t>(at(32), 0); }
};

// A 16-byte sub-entry (child) record of an asset block.
class AssetSubEntry : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t data_offset() const { return load<uint32_t>(at(8)); }          // address of the child's data
};

// A part of an asset block: +4 holds the flag word (bit 0 = textured model part) or the memory block.
class AssetPart : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t flags_or_memory() const { return load<uint32_t>(at(4)); }
};

// Source record of asset_fill_info: six floats, two scale floats, a texture halfword.
class SpriteSource : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    float a() const { return load<float>(at(0)); }
    float b() const { return load<float>(at(4)); }
    float c() const { return load<float>(at(8)); }
    float d() const { return load<float>(at(12)); }
    float scale_x() const { return load<float>(at(16)); }
    float scale_y() const { return load<float>(at(20)); }
    float copy_x() const { return load<float>(at(24)); }
    float copy_y() const { return load<float>(at(28)); }
    uint32_t texture() const { return load<uint16_t>(at(32)); }
};

// Output record of asset_fill_info.
class SpriteInfoOutput : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_texture(uint32_t value) const { store<uint32_t>(at(0), value); }
    void set_zero_4(float v) const { store<float>(at(4), v); }
    void set_zero_8(float v) const { store<float>(at(8), v); }
    void set_zero_12(float v) const { store<float>(at(12), v); }
    void set_copy_x(float v) const { store<float>(at(16), v); }
    void set_copy_y(float v) const { store<float>(at(20), v); }
    void set_width_scaled(float v) const { store<float>(at(24), v); }
    void set_height_scaled(float v) const { store<float>(at(28), v); }
    void set_right_scaled(float v) const { store<float>(at(32), v); }
    void set_bottom_scaled(float v) const { store<float>(at(36), v); }
};

// Asset info record (0x50 bytes).
class AssetInfo : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_vector(float x, float y, float z) const {
        store<float>(at(4), x);
        store<float>(at(8), y);
        store<float>(at(12), z);
    }
    void set_word_40(uint32_t v) const { store<uint32_t>(at(40), v); }
    void set_scale(float v) const { store<float>(at(44), v); }              // defaults to 1.0
    void set_word_a(uint32_t v) const { store<uint32_t>(at(48), v); }       // default 2
    void set_word_b(uint32_t v) const { store<uint32_t>(at(52), v); }       // default 0x405
};

// Sprite rectangle filled by asset_get_rect (one shared record).
class SpriteRect : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    float width() const { return load<float>(at(8)); }
    float height() const { return load<float>(at(12)); }
    float inverse_tex_width() const { return load<float>(at(16)); }
    float inverse_tex_height() const { return load<float>(at(20)); }
    void set_x(float v) const { store<float>(at(0), v); }                   // left edge in the texture, pixels
    void set_y(float v) const { store<float>(at(4), v); }                   // top edge, pixels
    void set_width(float v) const { store<float>(at(8), v); }               // pixels
    void set_height(float v) const { store<float>(at(12), v); }
    void set_inverse_tex_width(float v) const { store<float>(at(16), v); }
    void set_inverse_tex_height(float v) const { store<float>(at(20), v); }
    void set_width_uv(float v) const { store<float>(at(24), v); }           // width * inverse texture width
    void set_height_uv(float v) const { store<float>(at(28), v); }
    void set_texture(uint16_t v) const { store<uint16_t>(at(32), v); }      // texture index
};

// The shared texture descriptor of the texture-list helpers (20 bytes) and the descriptor passed to asset_bind.
class TextureDescriptor : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint16_t half_0() const { return load<uint16_t>(at(0)); }
    uint16_t half_2() const { return load<uint16_t>(at(2)); }
    uint32_t word_4() const { return load<uint32_t>(at(4)); }
    uint32_t data_address() const { return load<uint32_t>(at(8)); }
    uint32_t word_12() const { return load<uint32_t>(at(12)); }
    void set_half_0(uint16_t v) const { store<uint16_t>(at(0), v); }
    void set_half_2(uint16_t v) const { store<uint16_t>(at(2), v); }
    void set_word_4(uint32_t v) const { store<uint32_t>(at(4), v); }
    void set_data_address(uint32_t v) const { store<uint32_t>(at(8), v); }
    void set_word_12(uint32_t v) const { store<uint32_t>(at(12), v); }
};

// A frame callback node (16 bytes): function, next node, argument word.
class CallbackNode : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t function() const { return load<uint32_t>(at(0)); }
    uint32_t next() const { return load<uint32_t>(at(4)); }
    uint32_t argument() const { return load<uint32_t>(at(8)); }
    void set_next(uint32_t node) const { store<uint32_t>(at(4), node); }
};

// Control block of the two memory pools (A and B): cursor/limit words of each pool.
class PoolControl : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_allocation_count(uint16_t v) const { store<uint16_t>(at(6), v); }
    void set_a_cursor(uint32_t v) const { store<uint32_t>(at(44), v); }
    void set_a_limit(uint32_t v) const { store<uint32_t>(at(48), v); }
    void set_a_size(uint32_t v) const { store<uint32_t>(at(52), v); }
    void set_b_cursor(uint32_t v) const { store<uint32_t>(at(56), v); }
    void set_b_limit(uint32_t v) const { store<uint32_t>(at(60), v); }
    void set_b_size(uint32_t v) const { store<uint32_t>(at(64), v); }
};

// A game object that owns a random generator: +52 is the address of the block holding the state.
class RandomObject : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t state_block() const { return load<uint32_t>(at(52)); }
};

// The block holding a generator state: +64 is the 32-bit state word.
class RandomStateBlock : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t state() const { return load<uint32_t>(at(64)); }
    void set_state(uint32_t value) const { store<uint32_t>(at(64), value); }
};

}  // namespace vs2::game::engine
