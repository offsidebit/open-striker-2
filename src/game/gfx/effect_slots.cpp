// The 56 animated effect slots (80-byte records from 0C2E3128): each has its own 4x4 matrix and plays a sequence of
// models frame by frame.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/fsca.h"
#include "sh4ctx.h"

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

// The layout the slots are set up from: a table of 16-byte entries chosen by the game state and the match phase.
// Its address and length are kept in two globals that later set-ups of the same pass reuse.
constexpr uint32_t kLayoutCount = 0x0C2E45E8;   // word: entries in the current layout table
constexpr uint32_t kLayoutTable = 0x0C2E45EC;   // word: address of the current layout table
constexpr uint32_t kFacingWindow = 0x0C2E45E4;  // u16: heading window written by player_refresh_poses

class LayoutEntry : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kBytes = 16;
    float x() const { return load<float>(at(0)); }
    float y() const { return load<float>(at(4)); }
    float z() const { return load<float>(at(8)); }
    uint8_t kind() const { return load<uint8_t>(at(13)); }   // model sequence: 1, 2, 3, anything else as 0
};

constexpr uint32_t kContextState = 32;  // context word: record whose first byte is the game state
constexpr uint32_t kContextPhase = 52;  // context word: record whose s16 at +16 is the match phase
constexpr uint32_t kPhaseCode = 16;
constexpr int16_t kLayoutPhase = 9;     // the phase with its own layouts
constexpr uint8_t kStateKeepLayout = 12;  // state that keeps the table chosen before

constexpr uint32_t kRandFloat = 0x0C10AA1C;  // rand_float_abs() -> [0, 1], uses the context

struct LayoutChoice {
    int32_t count;
    uint32_t table;
};

// Picks the layout table for the current game state and phase. The entry count is stored even when `index` is
// past it (then the slot is left alone and false returned); the table address only when the entry exists. States
// 0..3 have fixed tables, state 12 keeps the previous choice, and every other state indexes two lists (signed
// byte counts, table addresses) by state - 4. The game state and phase are re-read at each test, as the original
// does.
bool choose_layout(ContextPointer context, int32_t index) {
    const auto state = [&] { return load<uint8_t>(load<uint32_t>(context.address + kContextState)); };
    const auto in_layout_phase = [&] {
        return load<int16_t>(load<uint32_t>(context.address + kContextPhase) + kPhaseCode) == kLayoutPhase;
    };
    const auto choose = [&](LayoutChoice inPhase, LayoutChoice otherwise) {
        const LayoutChoice choice = in_layout_phase() ? inPhase : otherwise;
        store<int32_t>(kLayoutCount, choice.count);
        if (index >= choice.count) return false;
        store<uint32_t>(kLayoutTable, choice.table);
        return true;
    };
    switch (state()) {
        case 0: return choose({34, 0x0C132454}, {45, 0x0C132184});
        case 1: return choose({48, 0x0C1328D4}, {38, 0x0C132674});
        case 2: return choose({44, 0x0C132EE4}, {45, 0x0C132C14});
        case 3: return choose({24, 0x0C1331A4}, {38, 0x0C133324});
        default: break;
    }
    if (state() == kStateKeepLayout) return true;

    constexpr uint32_t kFirstListedState = 4;
    constexpr uint32_t kPhaseCounts = 0x0C13217C, kPhaseTables = 0x0C192E08;   // s8 / word per state - 4
    constexpr uint32_t kOtherCounts = 0x0C132174, kOtherTables = 0x0C192DE8;
    const uint32_t row = state() - kFirstListedState;
    const bool phase = in_layout_phase();
    const int32_t count = load<int8_t>((phase ? kPhaseCounts : kOtherCounts) + row);
    store<int32_t>(kLayoutCount, count);
    if (index >= count) return false;
    store<uint32_t>(kLayoutTable, load<uint32_t>((phase ? kPhaseTables : kOtherTables) + 4 * row));
    return true;
}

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

// Draws the 64-particle pool (28-byte records at 0C25AE28): for each live particle (s16 +0 non-zero) the frame
// min(age / 1024, 4) is taken from its age (s16 +2), the age is advanced by the frame step, and the particle's
// model (s16 table at 0C134584, one per frame) is drawn with the model matrix translated to the particle's
// position (+4, +8, +12) and its rotation part replaced by the identity.
void effect_draw_particle_pool() {
    vector_unit::require_single_moves("effect_draw_particle_pool entered with FPSCR.SZ=1");
    constexpr uint32_t kPool = 0x0C25AE28, kParticleBytes = 28, kPoolBytes = 64 * kParticleBytes;
    constexpr uint32_t kFrameModels = 0x0C134584;
    constexpr uint32_t kGetModelMatrix = 0x0C11442C, kModelDrawIndexFast = 0x0C1146EE;
    constexpr int kAgeShift = 10;
    constexpr uint32_t kLastFrame = 4;
    GuestFrame frame(44);   // r8-r13, pr and 16 bytes of locals
    for (uint32_t particle = kPool; particle < kPool + kPoolBytes; particle += kParticleBytes) {
        if (load<int16_t>(particle) == 0) continue;
        uint32_t index = static_cast<uint32_t>(load<int16_t>(particle + 2) >> kAgeShift) & 0xFFFF;
        if (index > kLastFrame) index = kLastFrame;
        store<int16_t>(particle + 2, static_cast<int16_t>(load<int16_t>(particle + 2) + load<int32_t>(kFrameStep)));
        vector_unit::load_matrix(call_game<uint32_t>(kGetModelMatrix));
        vector_unit::set_column(3, vector_unit::transform({load<float>(particle + 4), load<float>(particle + 8),
                                                           load<float>(particle + 12), 1.0f}));
        float* m = vector_unit::xmtrx();
        m[0] = 1.0f, m[1] = 0.0f, m[2] = 0.0f;
        m[4] = 0.0f, m[5] = 1.0f, m[6] = 0.0f;
        m[8] = 0.0f, m[9] = 0.0f, m[10] = 1.0f;
        const int32_t model = load<int16_t>(kFrameModels + 2 * index);
        call_game(kModelDrawIndexFast, static_cast<uint32_t>(model));
    }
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

// Sets slot `record` up from entry `index` of the layout for the current game state (see choose_layout; nothing
// happens when the layout has fewer entries). The entry's kind picks the model sequence and its length, the start
// frame and the speed are random, and the slot's matrix - also left in XMTRX - places the model at the entry's
// position (z mirrored) turned to face back along its bearing atan2(x, -z), at double size for kind 3. The variant
// flag is set when the bearing atan2(-z, x) falls outside the heading window [w, 0x10000 - w].
void effect_setup_slot_from_table(uint32_t record, int32_t index, ContextPointer context) {
    vector_unit::require_single_moves("effect_setup_slot_from_table entered with FPSCR.SZ=1");
    constexpr uint32_t kHalfTurn = 0x8000;
    constexpr float kStartFrames = 128.0f, kSpeedRange = 64.0f;
    constexpr uint32_t kFrameShift = 8, kBaseSpeed = 224;
    constexpr uint8_t kKindDoubleSize = 3;
    constexpr float kDoubleSize = 2.0f;   // fldi1 + fadd
    constexpr int32_t kFullTurn = 0x10000;

    GuestFrame frame(32);   // r12, r13, fr13-fr15, pr and two local words
    if (!choose_layout(context, index)) return;

    // The table address is re-read from its global each time the entry is used.
    const uint32_t entryOffset = static_cast<uint32_t>(index) * LayoutEntry::kBytes;
    store<uint32_t>(frame[0], entryOffset);
    const auto entry = [&] { return LayoutEntry(load<uint32_t>(kLayoutTable) + entryOffset); };
    const LayoutEntry position = entry();
    const float x = position.x(), y = position.y(), mirroredZ = -position.z();

    const auto atan2 = [&](float a, float b) { return context_angle(context.address, a, b); };
    const int16_t bearing = static_cast<int16_t>(atan2(x, mirroredZ));

    const AnimatedEffect slot(record);
    uint32_t sequence = 0x0C133584;
    uint16_t frameCount = 128;
    switch (entry().kind()) {
        case 1: sequence = 0x0C133684, frameCount = 128; break;
        case 2: sequence = 0x0C133784, frameCount = 32; break;
        case 3: sequence = 0x0C1337C4, frameCount = 256; break;
        default: break;
    }
    slot.set_sequence(sequence);
    slot.set_frame_count(frameCount);

    // The facing is kept as a halfword local and read back from there for the rotation.
    store<uint16_t>(frame[4], static_cast<uint16_t>(bearing + kHalfTurn));
    slot.set_position(static_cast<uint16_t>(op_ftrc(call_game<float>(kRandFloat) * kStartFrames) << kFrameShift));
    slot.set_speed(static_cast<uint16_t>(op_ftrc(call_game<float>(kRandFloat) * kSpeedRange) + kBaseSpeed));

    vector_unit::load_identity();
    vector_unit::translate(x, y, mirroredZ);
    const math::SineCosine facing = math::fsca_sin_cos(load<uint16_t>(frame[4]));
    vector_unit::rotate_y(facing.sin, facing.cos);
    if (entry().kind() == kKindDoubleSize) vector_unit::scale_columns(kDoubleSize, kDoubleSize, kDoubleSize);
    vector_unit::store_matrix(slot.matrix());

    const int32_t side = static_cast<uint16_t>(atan2(mirroredZ, x));
    const int32_t window = load<uint16_t>(kFacingWindow);
    slot.set_variant(side > kFullTurn - window || side < window ? 1 : 0);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C092E9C, effect_slot_draw_animated, game::gfx::effect_slot_draw_animated)
VS2_GAME_FUNCTION(0x0C092AD2, effect_slot_init_record, game::gfx::effect_slot_init_record)
VS2_GAME_FUNCTION(0x0C0959C8, effect_draw_particle_pool, game::gfx::effect_draw_particle_pool)
VS2_GAME_FUNCTION(0x0C092B64, effect_setup_slot_from_table, game::gfx::effect_setup_slot_from_table)
