// Small writers of engine records: a pair of words at +8/+12 and the clearing of a per-player state record.
#include <cstdint>
#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::engine {
namespace {

// A record with two words at +8 and +12.
class WordPairRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_word_8(uint32_t value) const { store<uint32_t>(at(8), value); }
    void set_word_12(uint32_t value) const { store<uint32_t>(at(12), value); }
};

// Per-player state record (0x28 bytes) cleared by clear_state_record.
class PlayerStateRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_byte_0(uint8_t v) const { store<uint8_t>(at(0), v); }
    void set_byte_1(uint8_t v) const { store<uint8_t>(at(1), v); }
    void set_half_2(uint16_t v) const { store<uint16_t>(at(2), v); }
    void set_float_4(float v) const { store<float>(at(4), v); }
    void set_float_8(float v) const { store<float>(at(8), v); }
    void set_half_12(uint16_t v) const { store<uint16_t>(at(12), v); }
    void set_float_16(float v) const { store<float>(at(16), v); }
    void set_float_20(float v) const { store<float>(at(20), v); }
    void set_float_24(float v) const { store<float>(at(24), v); }
    void set_word_28(uint32_t v) const { store<uint32_t>(at(28), v); }
    void set_float_32(float v) const { store<float>(at(32), v); }
    void set_float_36(float v) const { store<float>(at(36), v); }
};

}  // namespace

// Stores two words at +8 and +12.
void set_words_8_12(uint32_t record, uint32_t a, uint32_t b) {
    const WordPairRecord pair(record);
    pair.set_word_8(a);
    pair.set_word_12(b);
}

// Clears a per-player state record (fields at +0..+36).
void clear_state_record(uint32_t record_address) {
    const PlayerStateRecord record(record_address);
    record.set_byte_1(0);
    record.set_byte_0(0);
    record.set_half_2(0);
    record.set_half_12(0);
    record.set_float_8(0.0f);
    record.set_float_4(0.0f);
    record.set_float_24(0.0f);
    record.set_float_20(0.0f);
    record.set_float_16(0.0f);
    record.set_word_28(0);
    record.set_float_36(0.0f);
    record.set_float_32(0.0f);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C09C768, util_set_xy, game::engine::set_words_8_12)
VS2_GAME_FUNCTION(0x0C0BC418, util_clear_struct, game::engine::clear_state_record)
