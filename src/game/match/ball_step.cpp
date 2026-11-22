// The per-frame step of the moving object whose positions the match's event
// ring records (the record that holds the ring; presumably the ball, not
// verified): it is pushed against the stadium bounds, moved, bounced off
// the corner flag of its quarter, drawn for the current stadium mode, and finally its
// current position becomes its previous one.
//
// The bound constants mirror on the object's side of the pitch: the x half
// of the bounds by the sign of the current x, the z half by the sign of the
// current z.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

class MovingObject : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    // Position at the previous step (+0x20) and now (+0x2C).
    uint32_t previous_address(uint32_t axis) const { return at(0x20 + 4 * axis); }
    uint32_t current_address(uint32_t axis) const { return at(0x2C + 4 * axis); }
    float current(uint32_t axis) const { return load<float>(current_address(axis)); }
    uint32_t word_76() const { return load<uint32_t>(at(0x4C)); }
    float value_68() const { return load<float>(at(0x44)); }
    float value_72() const { return load<float>(at(0x48)); }
    float planar_a() const { return load<float>(at(0x50)); }    // with planar_b: a planar vector (its length
    float planar_b() const { return load<float>(at(0x54)); }    // and heading go into the snapshot)
    int32_t snapshot_sequence() const { return load<int32_t>(at(0x3990)); }    // ring counter of the snapshot; -2: none
    uint32_t word_38a8() const { return load<uint32_t>(at(0x38A8)); }
    uint32_t motion_mode() const { return load<uint32_t>(at(0x3B18)); }  // non-zero: sub_0c07452c runs
    uint32_t word_3c88() const { return load<uint32_t>(at(0x3C88)); }
};

// Snapshot of the object kept in a global record when its state block was
// swapped in and the bounds collision reported a change.
struct Snapshot {
    static constexpr uint32_t kWord38a8 = 0x00, kWord76 = 0x04, kHeading = 0x08, kWord3c88 = 0x0C;
    static constexpr uint32_t kPlanarLength = 0x10, kValue68 = 0x14, kValue72 = 0x18, kPosition = 0x1C;
};
constexpr uint32_t kSnapshot = 0x0C2C02D8;

constexpr uint32_t kSwapStateBlock = 0x0C072CE4;     // obj_swap_state_block(object, direction)
constexpr uint32_t kCollideBounds = 0x0C0750AC;      // ball_collide_goal_frame(context, object, x, z): non-zero on change
constexpr uint32_t kClampStep = 0x0C07436C;          // ball_check_out_of_play(object)
constexpr uint32_t kStepMotion = 0x0C073996;         // ball_step_goal_nets(context, object, four bounds)
constexpr uint32_t kCornerFlagBounce = 0x0C074C94;   // stadium_corner_flag_bounce(context, object, pole x, z)
constexpr uint32_t kModeMotion = 0x0C07452C;         // obj_update_motion(context, object)

// Per stadium mode (byte pointed at by the context's +0x20): the drawer of the
// mode's model zone.
constexpr uint32_t kModePointer = 0x20;
constexpr uint32_t kDrawZoneB = 0x0C075CDA, kDrawZoneA = 0x0C075C68, kDrawExtraQuads = 0x0C075F54;
constexpr uint32_t kDrawMode4 = 0x0C076430, kDrawMode5 = 0x0C075D4C, kDrawZoneC = 0x0C075DA4;
constexpr uint32_t kDrawMode10 = 0x0C075ED0;

// Bound constants for the positive side; the negative side uses their
// negations. Several are one unit in the last place below the decimal value.
constexpr float kBoundX1 = 52.375f;
constexpr float kBoundX2 = 1.5f;
constexpr float kBoundX3 = 0x1.3851EAp+1f;    // 2.44 (0x401C28F5)
constexpr float kBoundX4 = 0x1.A3C28Ep+5f;    // 52.47 (0x4251E147)
constexpr float kBoundZ1 = 0x1.E47AE0p+1f;    // 3.785 (0x40723D70)
constexpr float kBoundZ2 = 0x1.D47AE0p+1f;    // 3.66 (0x406A3D70)
constexpr float kBoundZ3 = 0x1.0FC28Ep+5f;    // 33.97 (0x4207E147)
constexpr float kMinSquaredLength = 0x1.AD7F28p-24f;    // ~1e-7 (0x33D6BF94)

constexpr uint32_t kX = 0, kY = 1, kZ = 2;

}  // namespace

// match_step_moving_object: one step of the moving object (see the file comment). The
// heading stored in the snapshot comes from the current object's first
// method, given the planar vector in fr4/fr5 (as math_read_angle_signed
// does).
void step_moving_object(ContextPointer context, uint32_t objectAddress) {
    const MovingObject object(objectAddress);
    // Two saved registers, fr12..fr15, pr and 12 bytes of locals.
    GuestFrame frame(40);

    int32_t changed = 0;
    const uint32_t swapped = call_game<uint32_t>(kSwapStateBlock, objectAddress, 0u);

    const bool positiveX = object.current(kX) > 0.0f;
    const float boundX1 = positiveX ? kBoundX1 : -kBoundX1;
    const float boundX2 = positiveX ? kBoundX2 : -kBoundX2;
    const float boundX3 = positiveX ? kBoundX3 : -kBoundX3;
    const float boundX4 = positiveX ? kBoundX4 : -kBoundX4;
    const bool positiveZ = object.current(kZ) > 0.0f;
    const float boundZ1 = positiveZ ? kBoundZ1 : -kBoundZ1;
    const float boundZ2 = positiveZ ? kBoundZ2 : -kBoundZ2;
    const float boundZ3 = positiveZ ? kBoundZ3 : -kBoundZ3;

    if (object.snapshot_sequence() == -2) {
        changed = call_game<int32_t>(kCollideBounds, context, objectAddress, boundX1, boundZ1);
    }

    if (swapped != 0 && changed != 0) {
        constexpr uint32_t snapshot = kSnapshot;
        store<uint32_t>(snapshot + Snapshot::kWord38a8, object.word_38a8());
        store<uint32_t>(snapshot + Snapshot::kWord76, object.word_76());
        const uint32_t heading = call_game<uint32_t>(load<uint32_t>(context.address), context, object.planar_b(),
                                                     object.planar_a());
        store<int32_t>(snapshot + Snapshot::kHeading, static_cast<int16_t>(heading));
        // The original's fmac: b * b added to the rounded a * a.
        const float squaredA = object.planar_a() * object.planar_a();
        const float sum = object.planar_b() * object.planar_b() + squaredA;
        store<float>(snapshot + Snapshot::kPlanarLength, kMinSquaredLength > sum ? 0.0f : std::sqrt(sum));
        store<float>(snapshot + Snapshot::kValue68, object.value_68());
        store<float>(snapshot + Snapshot::kValue72, object.value_72());
        for (uint32_t axis = kX; axis <= kZ; ++axis) {
            store<float>(snapshot + Snapshot::kPosition + 4 * axis, object.current(axis));
        }
        store<uint32_t>(snapshot + Snapshot::kWord3c88, object.word_3c88());
        call_game(kSwapStateBlock, objectAddress, 1u);
    }

    call_game(kClampStep, objectAddress);
    call_game(kStepMotion, context, objectAddress, boundX1, boundX2, boundX3, boundZ2);
    call_game(kCornerFlagBounce, context, objectAddress, boundX4, boundZ3);

    uint32_t drawer = 0;
    switch (load<uint8_t>(load<uint32_t>(context.address + kModePointer))) {
    case 1: drawer = kDrawZoneB; break;
    case 3: drawer = kDrawZoneA; break;
    case 2: drawer = kDrawExtraQuads; break;
    case 4: drawer = kDrawMode4; break;
    case 5: drawer = kDrawMode5; break;
    case 8: drawer = kDrawZoneC; break;
    case 10: drawer = kDrawMode10; break;
    default: break;
    }
    if (drawer != 0) call_game(drawer, context, objectAddress);

    if (object.motion_mode() != 0) call_game(kModeMotion, context, objectAddress);

    for (uint32_t axis = kX; axis <= kZ; ++axis) {
        store<float>(object.previous_address(axis), object.current(axis));
    }
}

// match_replay_snapshot_to_ring: when the object's snapshot sequence (+0x3990) equals the ring's
// counter (+4), replays the snapshot into the event ring: pushes its position
// (sub_0c070c16), inserts its words and planar values (sub_0c070fa8), restores
// the word at +0x3C88 and commits the replay note. A set one-shot byte at
// +0x398C is then cleared and sound effect 249 played.
void replay_snapshot(ContextPointer context, uint32_t objectAddress) {
    constexpr uint32_t kRingCounter = 0x04;
    constexpr uint32_t kPushPosition = 0x0C070C16;    // match_ring_begin_at_point(object, x, y, z)
    constexpr uint32_t kInsertEvent = 0x0C070FA8;     // match_ring_launch(context, object, three words, three floats)
    constexpr uint32_t kCommitNote = 0x0C0D77DE;      // replay_commit_note(context)
    constexpr uint32_t kPlaySoundEffect = 0x0C11603E; // snd_play_se_a(effect)
    constexpr uint32_t kOneShot = 0x398C;             // s8
    constexpr uint32_t kRestoredWord = 0x3C88;
    constexpr uint32_t kEffect = 249;
    const MovingObject object(objectAddress);

    if (object.snapshot_sequence() != load<int32_t>(objectAddress + kRingCounter)) return;
    {
        GuestFrame frame(12);   // two saved registers and pr
        const auto snapshot_float = [](uint32_t offset) { return load<float>(kSnapshot + offset); };
        const auto snapshot_word = [](uint32_t offset) { return load<uint32_t>(kSnapshot + offset); };
        call_game(kPushPosition, objectAddress, snapshot_float(Snapshot::kPosition),
                  snapshot_float(Snapshot::kPosition + 4), snapshot_float(Snapshot::kPosition + 8));
        call_game(kInsertEvent, context, objectAddress, snapshot_word(Snapshot::kWord38a8),
                  snapshot_word(Snapshot::kWord76), snapshot_word(Snapshot::kHeading),
                  snapshot_float(Snapshot::kPlanarLength), snapshot_float(Snapshot::kValue68),
                  snapshot_float(Snapshot::kValue72));
        store<uint32_t>(objectAddress + kRestoredWord, snapshot_word(Snapshot::kWord3c88));
        call_game(kCommitNote, context);
        if (load<int8_t>(objectAddress + kOneShot) != 1) return;
        store<int8_t>(objectAddress + kOneShot, 0);
    }
    // The original jumps to the sound effect after popping its frame.
    tail_call_game(kPlaySoundEffect, kEffect);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C072D70, match_step_moving_object, game::match::step_moving_object)
VS2_GAME_FUNCTION(0x0C073110, match_replay_snapshot_to_ring, game::match::replay_snapshot)
