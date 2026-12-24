// Fills, copies and resets of fixed game tables and records (no calls, no float arithmetic: floats are only
// moved, so they are handled as raw 32-bit words).
#include <cstdint>

#include "abi.h"
#include "gfx/native_mesh.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kFlagTriplet = 0x0C2E46B0;  // three byte flags

// Two tables reset together: the particle pool, 64 records of 28 bytes (two halfwords cleared), and the foot tracks,
// two 3-float points per player for 22 players in records of 24 bytes (six floats set to -200000).
constexpr uint32_t kParticlePool = 0x0C25AE28;
constexpr uint32_t kParticlePoolBytes = 1792;
constexpr uint32_t kParticleStride = 28;
constexpr uint32_t kFootTracks = 0x0C25B528;
constexpr uint32_t kFootTracksBytes = 528;
constexpr uint32_t kFootTrackStride = 24;
constexpr float kFarAway = -200000.0f;  // 0xC8435000

constexpr uint32_t kSlotWords = 0x0C2E6750;  // words, indexed by an 8-bit slot number

// Model point lists: per-model base addresses, and the vertex table the points are copied into.
constexpr uint32_t kModelBases = 0x0C302CCC;
constexpr uint32_t kVertexTablePointer = 0x0C31EF84;  // word: address of the 64-byte vertex records
constexpr uint32_t kVertexStride = 64;
constexpr uint32_t kVertexSetA = 144;  // first set of six words in each record
constexpr uint32_t kVertexSetB = 112;  // second set
constexpr uint32_t kVertexCount = 33;
constexpr uint32_t kVertexMarkBit = 1;  // ORed into the first word of each copied set

uint32_t word(uint32_t address) { return load<uint32_t>(address); }

// The three byte flags at kFlagTriplet.
class FlagTriplet : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_flag_0(uint8_t v) const { store<uint8_t>(at(0), v); }
    void set_flag_1(uint8_t v) const { store<uint8_t>(at(1), v); }
    void set_flag_2(uint8_t v) const { store<uint8_t>(at(2), v); }
};

// A 28-byte particle record: two halfwords at the start are cleared by the reset.
class ParticleRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_half_0(uint16_t v) const { store<uint16_t>(at(0), v); }
    void set_half_2(uint16_t v) const { store<uint16_t>(at(2), v); }
};

// A 44-byte sub-record whose bytes +38/+39 are reset to -2.
class SubRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_byte_38(int8_t v) const { store<int8_t>(at(38), v); }
    void set_byte_39(int8_t v) const { store<int8_t>(at(39), v); }
};

// The record reset by reset_record_defaults (three 44-byte sub-records from +0, then scattered fields).
class ResetRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t sub_record_address(uint32_t index) const { return at(index * 44); }
    void set_word_168(uint32_t v) const { store<uint32_t>(at(168), v); }
    void set_byte_174(uint8_t v) const { store<uint8_t>(at(174), v); }
    void set_byte_281(uint8_t v) const { store<uint8_t>(at(281), v); }
    void set_word_244(uint32_t v) const { store<uint32_t>(at(244), v); }
    void set_word_240(uint32_t v) const { store<uint32_t>(at(240), v); }
    void set_word_232(uint32_t v) const { store<uint32_t>(at(232), v); }
    void set_word_228(uint32_t v) const { store<uint32_t>(at(228), v); }
    void set_byte_236(uint8_t v) const { store<uint8_t>(at(236), v); }
    void set_signed_byte_248(int8_t v) const { store<int8_t>(at(248), v); }
    void set_word_216(uint32_t v) const { store<uint32_t>(at(216), v); }
    void set_word_224(uint32_t v) const { store<uint32_t>(at(224), v); }
    void set_float_212(float v) const { store<float>(at(212), v); }
    void set_signed_byte_269(int8_t v) const { store<int8_t>(at(269), v); }
    void set_signed_byte_268(int8_t v) const { store<int8_t>(at(268), v); }
    void set_word_272(uint32_t v) const { store<uint32_t>(at(272), v); }
    void set_word_316(uint32_t v) const { store<uint32_t>(at(316), v); }
    void set_word_312(uint32_t v) const { store<uint32_t>(at(312), v); }
    void set_word_308(uint32_t v) const { store<uint32_t>(at(308), v); }
};

// A model record: +16 is the address of the point list (8-byte entries), +24 the model number.
class ModelRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t point_list() const { return word(at(16)); }
    uint32_t model_number() const { return word(at(24)); }
};

// A record with a table of 32 three-float entries from +12 and a flag byte at +9.
class SlotTableRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_flag_byte_9(uint8_t v) const { store<uint8_t>(at(9), v); }
};

// One 12-byte entry of three words.
class WordTriple : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_word_0(uint32_t v) const { store<uint32_t>(at(0), v); }
    void set_word_4(uint32_t v) const { store<uint32_t>(at(4), v); }
    void set_word_8(uint32_t v) const { store<uint32_t>(at(8), v); }
};

}  // namespace

// Packed BCD (any number of digits, units in the low nibble) to binary; arithmetic wraps at 32 bits.
// The original saves and restores MACL around its multiplications, so it is left untouched here.
uint32_t bcd_to_binary(uint32_t bcd) {
    uint32_t weight = 1, value = 0;
    for (; bcd != 0; bcd >>= 4) {
        value += (bcd & 15) * weight;
        weight *= 10;
    }
    return value;
}

// Clears the three byte flags (last first); leaves 0 as the result, as the original does.
int clear_flag_triplet() {
    const FlagTriplet flags(kFlagTriplet);
    flags.set_flag_2(0);
    flags.set_flag_1(0);
    flags.set_flag_0(0);
    return 0;
}

// Resets the two tables above (the foot track points are parked far away); each loop runs at least once and stops at
// the first address past the end.
void reset_particles_and_foot_tracks() {
    uint32_t record = kParticlePool;
    do {
        ParticleRecord(record).set_half_0(0);
        ParticleRecord(record).set_half_2(0);
        record += kParticleStride;
    } while (record < kParticlePool + kParticlePoolBytes);
    record = kFootTracks;
    do {
        for (uint32_t offset : {20u, 8u, 16u, 4u, 12u, 0u}) store<float>(record + offset, kFarAway);
        record += kFootTrackStride;
    } while (record < kFootTracks + kFootTracksBytes);
}

// Resets a record: bytes +38/+39 of its three 44-byte sub-records (last first) to -2, then a list of fields
// to 0 or -1, in the original's order.
void reset_record_defaults(uint32_t record_address) {
    constexpr uint32_t kSubRecordStride = 44;
    const ResetRecord record(record_address);
    uint32_t sub = record.sub_record_address(2);
    do {
        SubRecord(sub).set_byte_39(-2);
        SubRecord(sub).set_byte_38(-2);
        sub -= kSubRecordStride;
    } while (sub >= record_address);
    record.set_word_168(0);
    record.set_byte_174(0);
    record.set_byte_281(0);
    record.set_word_244(0);
    record.set_word_240(0);
    record.set_word_232(0);
    record.set_word_228(0);
    record.set_byte_236(0);
    record.set_signed_byte_248(-1);
    record.set_word_216(0);
    record.set_word_224(0);
    record.set_float_212(0.0f);
    record.set_signed_byte_269(-1);
    record.set_signed_byte_268(-1);
    record.set_word_272(0);
    record.set_word_316(0);
    record.set_word_312(0);
    record.set_word_308(0);
}

// Copies `count` points (at least one) of a model's point list into 32-byte vertex records at `vertices`.
// The model record holds the list (8-byte entries, the first word an offset from the model's base) at +16
// and the model number at +24. Nothing is copied when the first entry's offset is zero.
void gather_points(uint32_t model_address, uint32_t vertices, int32_t count) {
    const ModelRecord model(model_address);
    uint32_t entry = model.point_list();
    const uint32_t base = word(kModelBases + (model.model_number() << 2));
    if (word(entry) == 0) return;
    uint32_t out = vertices + 8;
    do {
        const uint32_t x = word(word(entry) + base);
        const uint32_t y = word(word(entry) + base + 4);
        const uint32_t point = word(entry) + base;
        entry += 8;
        const uint32_t z = word(point + 8);
        store<uint32_t>(out, z);
        store<uint32_t>(out - 4, y);
        store<uint32_t>(out - 8, x);
        out += 32;
    } while (--count > 0);
}

// Copies 2 x 33 sets of six words from `source` into the vertex table: first into set A of each record, then
// into set B. Bit 0 of each set's first word is set after it is stored (a second write, as in the original).
void load_vertex_sets(uint32_t source) {
    for (uint32_t set : {kVertexSetA, kVertexSetB}) {
        uint32_t out = word(kVertexTablePointer) + set;
        gfx::native_meshes_written(out, kVertexCount * kVertexStride);
        for (uint32_t i = 0; i < kVertexCount; ++i, source += 24, out += kVertexStride) {
            store<uint32_t>(out, word(source));
            store<uint32_t>(out, word(out) | kVertexMarkBit);
            for (uint32_t k = 1; k < 6; ++k) store<uint32_t>(out + 4 * k, word(source + 4 * k));
        }
    }
}

// Zeroes the three floats of each 12-byte entry from +12 to +396 (32 entries, highest field first), then
// the byte at +9; leaves 0 as the result.
int clear_slots(uint32_t record) {
    constexpr uint32_t kFirstEntry = 12, kEntriesBytes = 384, kEntryStride = 12;
    uint32_t entry = record + kFirstEntry;
    do {
        const WordTriple triple(entry);
        triple.set_word_8(0);
        triple.set_word_4(0);
        triple.set_word_0(0);
        entry += kEntryStride;
    } while (entry < record + kFirstEntry + kEntriesBytes);
    SlotTableRecord(record).set_flag_byte_9(0);
    return 0;
}

void clear_slot_word(uint32_t slot) { store<uint32_t>(kSlotWords + ((slot & 0xFF) << 2), 0); }

// Copies `count` words (the count is decremented before it is tested, so 0 means 2^32).
void copy_words_counted(uint32_t destination, uint32_t source, uint32_t count) {
    do {
        store<uint32_t>(destination, word(source));
        source += 4;
        destination += 4;
    } while (--count != 0);
}

// Copies 384 words from `source` to `destination`, one at a time.
void copy_384_words(uint32_t source, uint32_t destination) {
    constexpr int kWords = 384;
    for (int i = 0; i < kWords; ++i, source += 4, destination += 4) store<uint32_t>(destination, word(source));
}

// Stores four masks into row `row` of the 44-byte table at 0C192EC8, each shifted left by 16 bits per row (the
// shift count taken modulo 32, so rows 0 and 2 use the low halfword, rows 1 and 3 the high one): `third` at +8,
// `fourth` at +12, `second` at +16 and `fifth` at +20, in that order.
void store_row_masks(uint32_t row, uint32_t second, uint32_t third, uint32_t fourth, uint32_t fifth) {
    constexpr uint32_t kRows = 0x0C192EC8, kRowBytes = 44;
    constexpr uint32_t kShiftPerRow = 16;
    const uint32_t shift = row * kShiftPerRow;
    const uint32_t address = kRows + row * kRowBytes;
    store<uint32_t>(address + 8, logical_shift(third, shift));
    store<uint32_t>(address + 12, logical_shift(fourth, shift));
    store<uint32_t>(address + 16, logical_shift(second, shift));
    store<uint32_t>(address + 20, logical_shift(fifth, shift));
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C093CF2, util_bcd_to_int, game::engine::bcd_to_binary)
VS2_GAME_FUNCTION(0x0C095598, util_clear_flag_triplet, game::engine::clear_flag_triplet)
VS2_GAME_FUNCTION(0x0C0955A4, util_clear_flag_triplet_thunk, game::engine::clear_flag_triplet)
VS2_GAME_FUNCTION(0x0C0955CC, engine_reset_particles_and_foot_tracks, game::engine::reset_particles_and_foot_tracks)
VS2_GAME_FUNCTION(0x0C0AD772, ai_reset_slot_record, game::engine::reset_record_defaults)
VS2_GAME_FUNCTION(0x0C0CBE30, engine_gather_model_points, game::engine::gather_points)
VS2_GAME_FUNCTION(0x0C0CBEB4, engine_load_vertex_sets, game::engine::load_vertex_sets)
VS2_GAME_FUNCTION(0x0C0CC0AC, util_clear_slots, game::engine::clear_slots)
VS2_GAME_FUNCTION(0x0C0CD32C, engine_clear_slot_word, game::engine::clear_slot_word)
VS2_GAME_FUNCTION(0x0C0CDA18, mem_copy_words, game::engine::copy_words_counted)
VS2_GAME_FUNCTION(0x0C10C6E6, util_copy_words_384, game::engine::copy_384_words)
VS2_GAME_FUNCTION(0x0C11553C, util_store_row_shifted4, game::engine::store_row_masks)
