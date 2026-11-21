// Animation slots: a slot record holds its kind (+20), the resource id derived from it (+24), a point count
// (+4), a table of 40-byte point records (+12) and a table of target pointer pairs (+16).
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kPointBytes = AnimPoint::kBytes;

// Copies each point's position (its first three words, bit for bit) to its two targets, at the offset the
// resource's entry of 0C302CCC gives, and sets bit 0 of the first copied word (a flag in the target).
void copy_points_to_targets(AnimSlot slot, uint32_t points, int32_t count) {
    constexpr uint32_t kTargetOffsets = 0x0C302CCC;
    constexpr uint32_t kTargetsPerPoint = 2;
    const uint32_t offset = load<uint32_t>(kTargetOffsets + 4 * slot.resource());
    uint32_t targets = slot.targets();
    for (int32_t i = 0; i < count; ++i, points += kPointBytes, targets += 4 * kTargetsPerPoint) {
        for (uint32_t t = 0; t < kTargetsPerPoint; ++t) {
            if (load<uint32_t>(targets + 4 * t) == 0) continue;
            const auto target = [&] { return load<uint32_t>(targets + 4 * t) + offset; };
            const AnimPoint source(points);
            const uint32_t x_bits = source.x_bits();
            Float3(target()).set_x_bits(x_bits);
            Float3(target()).set_x_bits(Float3(target()).x_bits() | 1);
            const uint32_t y_bits = source.y_bits();
            Float3(target()).set_y_bits(y_bits);
            const uint32_t z_bits = source.z_bits();
            Float3(target()).set_z_bits(z_bits);
        }
    }
}

}  // namespace

// Starts slot `slot` on animation kind `kind`: resource 28842 + kind, state 0, the descriptor filled by
// anim_slot_setup, then 0C0CB150.
void anim_slot_start(uint32_t slot, uint32_t kind) {
    constexpr uint32_t kResourceBase = 28842;
    constexpr uint32_t kSetup = 0x0C0CB0A4;    // anim_slot_setup(slot)
    constexpr uint32_t kFinish = 0x0C0CB150;   // continues the start (slot)
    const AnimSlot record(slot);
    record.set_resource(kResourceBase + kind);
    record.set_kind(kind);
    record.set_state(0);
    {
        GuestFrame frame(8);   // saved register and pr
        call_game(kSetup, slot);
    }
    tail_call_game(kFinish, slot);
}

// Resets the slot's points to its kind's base pose (table of pointers 0C1930A8, 40-byte entries): each point
// gets the base position scaled by 0.1 twice (+0 and +24) with zeros in between; then the positions are copied
// to the points' targets.
void anim_slot_reset_points(uint32_t slot) {
    constexpr uint32_t kBasePoses = 0x0C1930A8;
    constexpr float kScale = 0x1.999998p-4f;   // the game's 0.1 (0x3DCCCCCC)
    const AnimSlot record(slot);
    uint32_t base = load<uint32_t>(kBasePoses + 4 * record.kind());
    uint32_t point = record.points();
    int32_t remaining = record.point_count();
    do {
        const Float3 pose(base);
        const AnimPoint out(point);
        const float x = pose.x() * kScale;
        const float y = pose.y() * kScale;
        const float z = pose.z() * kScale;
        out.set_z(z);
        out.set_copy_z(z);
        out.set_y(y);
        out.set_copy_y(y);
        out.set_x(x);
        out.set_copy_x(x);
        out.set_cleared_0x14(0.0f);
        out.set_cleared_0x10(0.0f);
        out.set_cleared_0x0c(0.0f);
        base += kPointBytes;
        point += kPointBytes;
    } while (--remaining > 0);
    copy_points_to_targets(record, record.points(), record.point_count());
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0CB000, anim_slot_start, game::gfx::anim_slot_start)
VS2_GAME_FUNCTION(0x0C0CB01E, anim_slot_reset_points, game::gfx::anim_slot_reset_points)
