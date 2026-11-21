// The 56 animated effect slots (80-byte records from 0C2E3128): each has its own 4x4 matrix and plays a sequence of
// models frame by frame.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kPaused = 0x0C2D82B0;      // s16: non-zero while the game is paused
constexpr uint32_t kFrameStep = 0x0C29E120;   // word: time elapsed this tick, in 1/256 frames
constexpr uint32_t kModelDrawIndexUnit = 0x0C1145A6;

// An animated effect slot. The frame position is in 1/256 frames; the model sequence is a table of u16 model
// indices, one per frame.
class AnimatedEffect : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t matrix() const { return at(0); }                                // 4x4 matrix, 16 floats
    uint16_t position() const { return load<uint16_t>(at(64)); }            // current frame << 8
    void set_position(uint16_t v) const { store<uint16_t>(at(64), v); }
    uint16_t speed() const { return load<uint16_t>(at(66)); }
    void set_speed(uint16_t v) const { store<uint16_t>(at(66), v); }
    uint16_t frame_count() const { return load<uint16_t>(at(68)); }
    void set_frame_count(uint16_t v) const { store<uint16_t>(at(68), v); }
    uint32_t sequence() const { return load<uint32_t>(at(72)); }            // address of the u16 model table
    void set_sequence(uint32_t v) const { store<uint32_t>(at(72), v); }
    uint8_t variant() const { return load<uint8_t>(at(76)); }               // 1: use the alternate model set
    void set_variant(uint8_t v) const { store<uint8_t>(at(76), v); }
};

}  // namespace

// Resets slot `record` for `index`: its matrix becomes the identity (which is also left in XMTRX), the position,
// speed and frame count are all set to the index, and the sequence and variant are cleared.
void effect_slot_init_record(uint32_t record, uint32_t index) {
    vector_unit::require_single_moves("effect_slot_init_record entered with FPSCR.SZ=1");
    const AnimatedEffect slot(record);
    vector_unit::load_identity();
    vector_unit::store_matrix(slot.matrix());
    slot.set_frame_count(static_cast<uint16_t>(index));
    slot.set_speed(static_cast<uint16_t>(index));
    slot.set_position(static_cast<uint16_t>(index));
    slot.set_sequence(0);
    slot.set_variant(0);
}

// Unless the game is paused, advances the slot's position by speed * frame step / 256, wrapping at the frame count;
// then makes the slot's matrix current and draws the model of the current frame (from the alternate set, 544
// further on, for variant 1).
void effect_slot_draw_animated(uint32_t record) {
    vector_unit::require_single_moves("effect_slot_draw_animated entered with FPSCR.SZ=1");
    constexpr uint32_t kAlternateModels = 544;
    const AnimatedEffect slot(record);
    if (load<int16_t>(kPaused) == 0) {
        // The original multiplies with mul.l but saves and restores MACL around it, and divides with the game's
        // float-based remainder helper (math_mod_int).
        const uint32_t advance = ((load<uint32_t>(kFrameStep) * slot.speed()) >> 8) & 0xFFFF;
        const int32_t length = static_cast<int32_t>(slot.frame_count()) << 8;
        slot.set_position(static_cast<uint16_t>(game_mod(static_cast<int32_t>(slot.position() + advance), length)));
    }
    vector_unit::load_matrix(slot.matrix());
    uint32_t model = load<uint16_t>(slot.sequence() + 2 * (slot.position() >> 8));
    if (slot.variant() == 1) model += kAlternateModels;
    tail_call_game(kModelDrawIndexUnit, model);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C092E9C, effect_slot_draw_animated, game::gfx::effect_slot_draw_animated)
VS2_GAME_FUNCTION(0x0C092AD2, effect_slot_init_record, game::gfx::effect_slot_init_record)
