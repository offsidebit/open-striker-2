// Random-initialised particle/effect tables: each table entry is filled with
// values drawn from the object's random generator.
#include <cstdint>

#include "abi.h"
#include "engine/engine.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kRandomFloat = 0x0C10AA1C;      // float in [0, 1]
constexpr uint32_t kRandomNext = 0x0C10A9AA;       // advances the generator
constexpr uint32_t kClearAiSlot = 0x0C08F002;
constexpr uint32_t kSetLayerPosition = 0x0C1226E8;  // (layer, x, y, z)
constexpr uint32_t kInitEffectEntry = 0x0C090DDC;
constexpr uint32_t kRefreshEffectEntry = 0x0C090E94;
constexpr uint32_t kInitEffectTable = 0x0C090EF0;

// Two-slot AI table: slots are 16 bytes apart in the first table and the
// slot addresses are stored in the second.
constexpr uint32_t kAiSlotPointers = 0x0C2E6528;
constexpr uint32_t kAiSlots = 0x0C2E6508;
constexpr uint32_t kAiSlotCount = 2;
constexpr uint32_t kAiSlotStride = 16;
constexpr uint32_t kAiCountWord = 0x0C2E6530;
constexpr uint32_t kAiCountByte = 0x0C2E6532;

// Effect table: 48 pointers to entries of 128 bytes.
constexpr uint32_t kEffectPointers = 0x0C2E6404;
constexpr uint32_t kEffectEntries = 0x0C2E4C04;
constexpr uint32_t kEffectEntryStride = 128;
constexpr uint32_t kEffectCount = 48;
constexpr uint32_t kEffectModeByte = 0x0C2E6506;  // low 2 bits: whether the table is refreshed

// One effect entry (128 bytes).
class EffectEntry : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_spawn_slot(uint8_t v) const { store<uint8_t>(at(0), v); }   // 6 * random digit
    void set_flag(uint8_t v) const { store<uint8_t>(at(1), v); }
    void set_angle_a(uint16_t v) const { store<uint16_t>(at(2), v); }
    void set_angle_b(uint16_t v) const { store<uint16_t>(at(4), v); }
    void set_timer(uint16_t v) const { store<uint16_t>(at(6), v); }
    float velocity_a() const { return load<float>(at(12)); }
    void set_velocity_a(float v) const { store<float>(at(12), v); }
    float velocity_b() const { return load<float>(at(16)); }
    void set_velocity_b(float v) const { store<float>(at(16), v); }
    void set_zero_a(float v) const { store<float>(at(20), v); }
    void set_zero_b(float v) const { store<float>(at(24), v); }
    void set_zero_c(float v) const { store<float>(at(28), v); }
    // 4 trail points of 12 bytes from +32 (copies of the two velocities in words 1 and 2), then
    // 4 zeroed triples of 12 bytes from +80.
    uint32_t trail_point_address(uint32_t offset) const { return at(32 + offset); }
    uint32_t history_address(uint32_t offset) const { return at(80 + offset); }
};

// One trail point: x unused, then the two velocities.
class TrailPoint : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_velocity_a(float v) const { store<float>(at(4), v); }
    void set_velocity_b(float v) const { store<float>(at(8), v); }
};

// One history triple of three floats.
class HistoryTriple : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_float_0(float v) const { store<float>(at(0), v); }
    void set_float_4(float v) const { store<float>(at(4), v); }
    void set_float_8(float v) const { store<float>(at(8), v); }
};

constexpr uint32_t kTrailPoints = 4;
constexpr uint32_t kTrailStride = 12;

constexpr uint32_t kLayerCount = 6;
constexpr uint32_t kLayerStateWord = 0x0C2E4A88;

constexpr uint32_t kRandomMultiplierWord = 0x0C2CB0E8;
constexpr uint32_t kRoundsLowMask = 3;
constexpr uint32_t kRoundsHighMask = 768;

}  // namespace

// Clears the two AI slots (16 bytes apart starting at 0x0C2E6508), recording
// each slot address in the pointer table first, then resets the counters.
void init_ai_slots() {
    GuestFrame frame(16);
    uint32_t slot = kAiSlots;
    for (uint32_t i = 0; i < kAiSlotCount; ++i) {
        store<uint32_t>(kAiSlotPointers + 4 * i, slot);
        call_game<void>(kClearAiSlot, slot);
        slot += kAiSlotStride;
    }
    store<uint16_t>(kAiCountWord, 0);
    store<uint8_t>(kAiCountByte, 0);
}

// Fills one effect entry: velocities from the random generator, three random
// angles/digit, four trail points copying the velocities and zeroed history.
void init_effect_entry(uint32_t entry_address) {
    const EffectEntry entry(entry_address);
    GuestFrame frame(20);
    const float velocity_a_bias = float_from_bits(0x3DCCCCCC);  // 0.099999994
    const float velocity_a_scale = float_from_bits(0x40A00000);  // 5
    const float velocity_b_base = float_from_bits(0x41880000);   // 17
    const float angle_scale = float_from_bits(0x47800000);       // 65536
    const float digit_scale = float_from_bits(0x41000000);       // 8

    const float velocity_a = call_game<float>(kRandomFloat) * velocity_a_scale + velocity_a_bias;
    entry.set_velocity_a(velocity_a);
    const float random_b = call_game<float>(kRandomFloat);
    const float velocity_b = -((random_b * velocity_b_base + velocity_b_base) * 1.0f);
    entry.set_velocity_b(velocity_b);
    entry.set_zero_c(0.0f);
    entry.set_zero_b(0.0f);
    entry.set_zero_a(0.0f);
    entry.set_timer(0);
    entry.set_flag(0);
    const float angle_a = call_game<float>(kRandomFloat) * angle_scale;
    entry.set_angle_a(static_cast<uint16_t>(op_ftrc(angle_a)));
    const float angle_b = call_game<float>(kRandomFloat) * angle_scale;
    entry.set_angle_b(static_cast<uint16_t>(op_ftrc(angle_b)));
    const float digit = call_game<float>(kRandomFloat) * digit_scale;
    const uint32_t whole = static_cast<uint32_t>(op_ftrc(digit));
    entry.set_spawn_slot(static_cast<uint8_t>(whole * 6));
    for (uint32_t offset = 0; offset < kTrailPoints * kTrailStride; offset += kTrailStride) {
        const TrailPoint trail(entry.trail_point_address(offset));
        trail.set_velocity_a(entry.velocity_a());
        trail.set_velocity_b(entry.velocity_b());
        const HistoryTriple history(entry.history_address(offset));
        history.set_float_8(0.0f);
        history.set_float_4(0.0f);
        history.set_float_0(0.0f);
    }
}

// Fills the whole effect table: entry i points at kEffectEntries + 128 * i.
void init_effect_table() {
    GuestFrame frame(20);
    uint32_t entry = kEffectEntries;
    for (uint32_t i = 0; i < kEffectCount; ++i) {
        store<uint32_t>(kEffectPointers + 4 * i, entry);
        call_game<void>(kInitEffectEntry, entry);
        entry += kEffectEntryStride;
    }
}

// Same as init_effect_table (the original jumps straight to it).
void init_effect_table_thunk() { tail_call_game<void>(kInitEffectTable); }

// When the low two bits of the mode byte are set: re-randomise every effect
// entry, then refresh it with its index.
void reinit_effect_entries() {
    GuestFrame frame(20);
    if ((load<uint8_t>(kEffectModeByte) & 3) == 0) return;
    for (uint32_t i = 0; i < kEffectCount; ++i) {
        const uint32_t entry = load<uint32_t>(kEffectPointers + 4 * i);
        call_game<void>(kInitEffectEntry, entry);
        call_game<void>(kRefreshEffectEntry, load<uint32_t>(kEffectPointers + 4 * i), i);
    }
}

// Resets the six sprite layers to position zero and clears the layer state word.
void reset_layers() {
    GuestFrame frame(16);
    for (uint32_t layer = 0; layer < kLayerCount; ++layer) {
        call_game<void>(kSetLayerPosition, layer, 0u, 0u, 0u);
    }
    store<uint32_t>(kLayerStateWord, 0);
}

// Reseeds the object's generator: state = multiplier * seed + 1, halves
// swapped, stored in the object's random block; then the generator is run a
// number of times given by the low bits of the new state.
void reseed_random(ContextPointer object, uint32_t seed) {
    GuestFrame frame(12);
    const uint32_t state = load<uint32_t>(kRandomMultiplierWord) * seed + 1;
    const uint32_t swapped = (state << 16) | (state >> 16);
    RandomStateBlock(RandomObject(object.address).state_block()).set_state(swapped);
    int32_t rounds = static_cast<int32_t>(((swapped & kRoundsHighMask) >> 12) | (swapped & kRoundsLowMask));
    do {
        call_game<uint32_t>(kRandomNext);
        --rounds;
    } while (rounds > 0);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C08EFD0, util_init_ai_slots, game::engine::init_ai_slots)
VS2_GAME_FUNCTION(0x0C090DDC, effect_entry_randomise, game::engine::init_effect_entry)
VS2_GAME_FUNCTION(0x0C090EF0, rand_init_pos_table, game::engine::init_effect_table)
VS2_GAME_FUNCTION(0x0C090F8C, rand_init_pos_table_thunk, game::engine::init_effect_table_thunk)
VS2_GAME_FUNCTION(0x0C090F50, effect_table_refresh, game::engine::reinit_effect_entries)
VS2_GAME_FUNCTION(0x0C0EC0FC, util_init_six_slots, game::engine::reset_layers)
VS2_GAME_FUNCTION(0x0C10A964, rand_seed_mul, game::engine::reseed_random)
