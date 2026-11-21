// Small helpers from the 0x0C0F0000 code block: a timed smoothstep curve, halfword <-> word table copies
// and resets of a small state record (bytes +0..+12, words +20/+24) owned by the current object.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

// The pairs are likely 16-bit binary angles (0x10000 = one turn): 7281 ~ 40 degrees, 2730 ~ 15 degrees.
constexpr int16_t kAngle40Degrees = 7281;
constexpr int16_t kAngle15Degrees = 2730;

// Timed curve record.
constexpr float kTwoTo32 = 0x1p32f;       // tick differences are unsigned 32-bit

// Scratch table the halfword/word copies go through.
constexpr uint32_t kWideTable = 0x0C2E68B4;

// Small state record.
constexpr int32_t kStateDelayTicks = 1080;
constexpr int8_t kStateUnset = -2;           // bytes +2..+6 start out as this marker

// Current object.
constexpr int16_t kModeKindForced = 3;
constexpr uint8_t kForcedValue = 2;
constexpr uint32_t kValueForIndex = 0x0C16E850;  // bytes, indexed by state byte +1

// A record holding a pair of angles.
class AnglePair : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    void set_negative(int16_t v) const { store<int16_t>(at(0x42), v); }  // receives the negated value (written first)
    void set_positive(int16_t v) const { store<int16_t>(at(0x40), v); }  // receives the positive value
};

// Timed curve record.
class CurveRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t start_time() const { return load<uint32_t>(at(8)); }    // start tick
    uint32_t end_time() const { return load<uint32_t>(at(12)); }     // end tick
    float from_value() const { return load<float>(at(16)); }         // value at the start time
    float to_value() const { return load<float>(at(20)); }           // value at the end time
    void set_scale_a(float v) const { store<float>(at(24), v); }     // set to 1 on every evaluation
    void set_scale_b(float v) const { store<float>(at(32), v); }     // set to 1 on every evaluation
};

// Small state record.
class StateRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t value() const { return load<uint8_t>(at(0)); }          // current value
    void set_value(uint8_t v) const { store<uint8_t>(at(0), v); }
    // Non-zero keeps an unchanged value; also indexes kValueForIndex.
    int32_t keep_flag_signed() const { return load<int8_t>(at(1)); }
    uint32_t keep_flag() const { return load<uint8_t>(at(1)); }
    void set_keep_flag(uint8_t v) const { store<uint8_t>(at(1), v); }
    void set_mark(uint32_t index, int8_t v) const { store<int8_t>(at(index), v); }  // bytes +2..+6
    void set_byte_7(uint8_t v) const { store<uint8_t>(at(7), v); }
    void set_half_8(uint16_t v) const { store<uint16_t>(at(8), v); }
    void set_byte_10(uint8_t v) const { store<uint8_t>(at(10), v); }
    void set_byte_11(uint8_t v) const { store<uint8_t>(at(11), v); }
    void set_byte_12(uint8_t v) const { store<uint8_t>(at(12), v); }
    void set_timer(uint32_t v) const { store<uint32_t>(at(20), v); }  // cleared whenever the value is (re)stored
    void set_delay(int32_t v) const { store<int32_t>(at(24), v); }    // reset to kStateDelayTicks
};

// The current object: +12 owner record, +52 mode record.
class StateObject : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t owner() const { return load<uint32_t>(at(12)); }
    uint32_t mode() const { return load<uint32_t>(at(52)); }
};

// The owner record: byte +11 non-zero freezes the value.
class StateOwner : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int32_t frozen() const { return load<int8_t>(at(11)); }
};

// The mode record: halfword +4 kind, halfword +8 active flag.
class ModeRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int32_t kind() const { return load<int16_t>(at(4)); }
    int32_t active() const { return load<int16_t>(at(8)); }
};

}  // namespace

// Stores the pair -7281/+7281 (likely +/-40 degrees).
void set_pair_40_degrees(uint32_t record) {
    const AnglePair pair(record);
    pair.set_negative(static_cast<int16_t>(-kAngle40Degrees));
    pair.set_positive(kAngle40Degrees);
}

// Stores the pair -2730/+2730 (likely +/-15 degrees).
void set_pair_15_degrees(uint32_t record) {
    const AnglePair pair(record);
    pair.set_negative(static_cast<int16_t>(-kAngle15Degrees));
    pair.set_positive(kAngle15Degrees);
}

// Smoothstep from the curve's start value to its end value at tick `now`:
// t = (now - start) / (end - start), result = from * (2t^3 - 3t^2 + 1) + to * (3t^2 - 2t^3).
// Tick differences are converted as signed values and moved up by 2^32 when negative (the period is tested
// as a float, the elapsed time as an integer). Also stores 1.0 in the two scale fields (+32 first, then +24).
float curve_smoothstep(uint32_t curve_address, uint32_t now) {
    const CurveRecord curve(curve_address);
    const uint32_t start = curve.start_time();
    float period = static_cast<float>(static_cast<int32_t>(curve.end_time() - start));
    if (0.0f > period) period += kTwoTo32;
    const int32_t elapsedTicks = static_cast<int32_t>(now - start);
    float elapsed = static_cast<float>(elapsedTicks);
    if (elapsedTicks < 0) elapsed += kTwoTo32;

    const float t = elapsed / period;
    const float two = 1.0f + 1.0f;
    const float t2 = t * t;
    const float t3 = t * t2;
    curve.set_scale_b(1.0f);
    curve.set_scale_a(1.0f);
    const float threeT2 = t2 * 3.0f;
    const float twoT3 = t3 * two;
    float toWeighted = threeT2 - twoT3;
    toWeighted *= curve.to_value();
    float fromWeight = twoT3 - threeT2;
    fromWeight += 1.0f;
    return curve.from_value() * fromWeight + toWeighted;
}

// Widens `bytes / 2` halfwords from `source` into the high halves of words of the table at `offset`;
// returns the table position. `bytes` is counted down by 2 until it reaches zero.
uint32_t widen_to_table(uint32_t source, uint32_t offset, uint32_t bytes) {
    const uint32_t start = kWideTable + offset;
    for (uint32_t word = start; bytes != 0; bytes -= 2, source += 2, word += 4) {
        store<uint32_t>(word, static_cast<uint32_t>(load<uint16_t>(source)) << 16);
    }
    return start;
}

// The reverse: the high halves of the table's words back into halfwords at `destination`.
uint32_t narrow_from_table(uint32_t destination, uint32_t offset, uint32_t bytes) {
    const uint32_t start = kWideTable + offset;
    for (uint32_t word = start; bytes != 0; bytes -= 2, destination += 2, word += 4) {
        store<uint16_t>(destination, static_cast<uint16_t>(load<uint32_t>(word) >> 16));
    }
    return start;
}

// Resets a state record: clears the value bytes and timer, marks bytes +2..+6 unset, restarts the delay.
void state_reset(uint32_t state_address) {
    const StateRecord state(state_address);
    state.set_byte_12(0);
    state.set_timer(0);
    state.set_byte_11(0);
    state.set_half_8(0);
    state.set_byte_10(0);
    state.set_byte_7(0);
    state.set_keep_flag(0);
    state.set_value(0);
    state.set_delay(kStateDelayTicks);
    state.set_mark(4, kStateUnset);
    state.set_mark(3, kStateUnset);
    state.set_mark(2, kStateUnset);
    state.set_mark(6, kStateUnset);
    state.set_mark(5, kStateUnset);
}

// Stores `value` in the state record unless it is unchanged and either the owner is frozen or the record
// byte +1 is set; in every case restarts the delay and clears the timer.
void state_store_value(ContextPointer object, uint32_t state_address, uint32_t value) {
    const StateRecord state(state_address);
    const bool unchanged = value == state.value();
    const bool keep = unchanged && (StateOwner(StateObject(object.address).owner()).frozen() != 0 ||
                                    state.keep_flag_signed() != 0);
    if (!keep) state.set_value(static_cast<uint8_t>(value));
    state.set_delay(kStateDelayTicks);
    state.set_timer(0);
}

// Stores the value the object's mode calls for: 2 while an active mode of kind 3 runs, otherwise the table
// entry selected by the record's byte +1.
void state_store_mode_value(ContextPointer object, uint32_t state) {
    const ModeRecord mode(StateObject(object.address).mode());
    if (mode.active() != 0 && mode.kind() == kModeKindForced) {
        state_store_value(object, state, kForcedValue);
        return;
    }
    state_store_value(object, state, load<uint8_t>(kValueForIndex + StateRecord(state).keep_flag()));
}

// Signed byte `index` (0..12) of the table at 0x0C17AAF1; 0 outside that range.
int32_t lookup_checked_byte(int32_t index) {
    constexpr uint32_t kTable = 0x0C17AAF1;
    constexpr int32_t kLastIndex = 12;
    if (index < 0 || index > kLastIndex) return 0;
    return load<int8_t>(kTable + static_cast<uint32_t>(index));
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C0F0AAC, util_set_fixed_pair_a, game::engine::set_pair_40_degrees)
VS2_GAME_FUNCTION(0x0C0F0ABA, util_set_fixed_pair_b, game::engine::set_pair_15_degrees)
VS2_GAME_FUNCTION(0x0C0F9230, curve_smoothstep_eval, game::engine::curve_smoothstep)
VS2_GAME_FUNCTION(0x0C0F92A4, util_copy_words_shift16, game::engine::widen_to_table)
VS2_GAME_FUNCTION(0x0C0F92C0, util_copy_words_shr16, game::engine::narrow_from_table)
VS2_GAME_FUNCTION(0x0C0F92F4, engine_reset_state_record, game::engine::state_reset)
VS2_GAME_FUNCTION(0x0C0F9532, util_store_byte_if_changed, game::engine::state_store_value)
VS2_GAME_FUNCTION(0x0C0F9554, engine_state_store_mode_value, game::engine::state_store_mode_value)
VS2_GAME_FUNCTION(0x0C0FD11C, util_lookup_byte_0c, game::engine::lookup_checked_byte)
