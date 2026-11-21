// Per-frame motion of animated models (players and the other skinned figures): the root velocity derived from the
// animation's root track, and the mesh header a model's animation frame points at.
#include <cmath>

#include "abi.h"
#include "gfx/records.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::gfx {
namespace {

// The motion fields of a model object. Positions are (x, y, z) floats; the ground plane is x/z.
class ModelMotion : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t flags() const { return load<uint32_t>(at(24)); }       // motion flags (see below)
    uint32_t heading() const { return load<uint32_t>(at(44)); }     // binary angle (low 16 bits)
    float root_x() const { return load<float>(at(128)); }           // animation root position this frame
    float root_z() const { return load<float>(at(136)); }

    // World position, and the copy made before this frame's step.
    static constexpr uint32_t kPosition = 1136, kPreviousPosition = 1148;
    // Velocity on the ground plane (x at +1160, z at +1164) and its length.
    static constexpr uint32_t kVelocityX = 1160, kVelocityZ = 1164, kSpeed = 1168;
    // Root-track scale on x and z (the animation's stride scaling).
    static constexpr uint32_t kScaleX = 1172, kScaleZ = 1176;
    // Root position: this frame (x +1196, z +1200), previous frame (+1204, +1208), and a looping offset
    // (+1212, +1216) added when the animation wrapped.
    static constexpr uint32_t kRootX = 1196, kRootZ = 1200, kPreviousRootX = 1204, kPreviousRootZ = 1208;
    static constexpr uint32_t kLoopOffsetX = 1212, kLoopOffsetZ = 1216;
    // sin and cos of the heading, cached for the drawing code.
    static constexpr uint32_t kHeadingSin = 1220, kHeadingCos = 1224;
    // Height above the reference level (+3484) = position y - reference (+3488).
    static constexpr uint32_t kHeight = 3484, kHeightReference = 3488;

    float get(uint32_t offset) const { return load<float>(at(offset)); }
    void set(uint32_t offset, float value) const { store<float>(at(offset), value); }
};

constexpr uint32_t kMotionFrozen = 0x0001;      // no velocity from the root track
constexpr uint32_t kMotionLooped = 0x0100;      // the animation wrapped this frame
constexpr uint32_t kMotionUseLoop = 0x0800;     // take the wrap into account (else plain difference)
constexpr uint32_t kMotionLocalRoot = 0x1000;   // root track is already a per-frame step in model space

bool has_flag(const ModelMotion& motion, uint32_t flag) { return (motion.flags() & flag) == flag; }

void clear_velocity(const ModelMotion& motion) {
    motion.set(ModelMotion::kSpeed, 0.0f);
    motion.set(ModelMotion::kVelocityZ, 0.0f);
    motion.set(ModelMotion::kVelocityX, 0.0f);
}

}  // namespace

// Advances a model's position by its animation's root motion: caches sin/cos of the heading, saves the previous
// position, takes the root track's step (rotated into world space by the heading and scaled), adds it to the
// position and stores the speed (0 below 1e-7 squared). A frozen model's velocity is cleared instead.
void update_transform_cache(uint32_t object) {
    constexpr float kMinSpeedSquared = 0x1.AD7F28p-24f;   // the game's 1e-7 (0x33D6BF94, one ulp below)
    using M = ModelMotion;
    const M motion(object);

    const math::SineCosine heading = math::fsca_sin_cos(motion.heading());
    motion.set(M::kHeadingSin, heading.sin);
    motion.set(M::kHeadingCos, heading.cos);
    for (uint32_t axis = 0; axis < 3; ++axis) {
        motion.set(M::kPreviousPosition + 4 * axis, motion.get(M::kPosition + 4 * axis));
    }
    motion.set(M::kHeight, motion.get(M::kPosition + 4) - motion.get(M::kHeightReference));

    const float rootX = motion.root_x(), rootZ = motion.root_z();
    float velocityX, velocityZ;
    if (has_flag(motion, kMotionLocalRoot)) {
        // The stored root step is in model space: rotate it by the heading, then add the previous step.
        const math::SineCosine turn = math::fsca_sin_cos(motion.heading());
        const float stepX = motion.get(M::kRootX), stepZ = motion.get(M::kRootZ);
        float x = stepZ * turn.sin;
        x = turn.cos * stepX + x;
        const float sinStepX = stepX * turn.sin;
        motion.set(M::kVelocityX, x);
        motion.set(M::kVelocityZ, turn.cos * stepZ + -sinStepX);
        motion.set(M::kVelocityX, motion.get(M::kVelocityX) + motion.get(M::kPreviousRootX));
        motion.set(M::kVelocityZ, motion.get(M::kVelocityZ) + motion.get(M::kPreviousRootZ));
        motion.set(M::kRootX, rootX);
        motion.set(M::kPreviousRootX, rootX);
        motion.set(M::kRootZ, rootZ);
        motion.set(M::kPreviousRootZ, rootZ);
        if ((motion.flags() & kMotionFrozen) == kMotionFrozen) {
            clear_velocity(motion);
            return;
        }
        velocityX = motion.get(M::kVelocityX);
        velocityZ = motion.get(M::kVelocityZ);
    } else {
        motion.set(M::kPreviousRootX, motion.get(M::kRootX));
        motion.set(M::kPreviousRootZ, motion.get(M::kRootZ));
        motion.set(M::kRootX, rootX);
        motion.set(M::kRootZ, rootZ);
        if ((motion.flags() & kMotionFrozen) == kMotionFrozen) {
            clear_velocity(motion);
            return;
        }
        float currentX, previousX, currentZ;
        if (!has_flag(motion, kMotionUseLoop)) {
            currentX = motion.get(M::kRootX);
            previousX = motion.get(M::kPreviousRootX);
            currentZ = motion.get(M::kRootZ);
        } else {
            if (!has_flag(motion, kMotionLooped)) {
                clear_velocity(motion);
                return;
            }
            const float rootXNow = motion.get(M::kRootX);
            currentX = motion.get(M::kLoopOffsetX) + rootXNow;
            previousX = motion.get(M::kPreviousRootX);
            const float rootZNow = motion.get(M::kRootZ);
            currentZ = motion.get(M::kLoopOffsetZ) + rootZNow;
        }
        const float previousZ = motion.get(M::kPreviousRootZ);
        const float scaledX = (currentX - previousX) * motion.get(M::kScaleX);
        const float scaledZ = (currentZ - previousZ) * motion.get(M::kScaleZ);
        // Rotate the scaled step by the heading cached above.
        velocityX = scaledX * heading.cos + heading.sin * scaledZ;
        motion.set(M::kVelocityX, velocityX);
        velocityZ = heading.cos * scaledZ - heading.sin * scaledX;
        motion.set(M::kVelocityZ, velocityZ);
    }

    motion.set(M::kPosition, motion.get(M::kPosition) + velocityX);
    const float zSquared = velocityZ * velocityZ;
    motion.set(M::kPosition + 8, motion.get(M::kPosition + 8) + velocityZ);
    const float speedSquared = velocityX * velocityX + zSquared;
    motion.set(M::kSpeed, kMinSpeedSquared > speedSquared ? 0.0f : std::sqrt(speedSquared));
}

// Points a model at the mesh of its current frame: the frame index (+68) selects a 12-byte entry of the mesh bank
// (three offsets from the bank start: header, second and third data block). The model's mesh descriptor (+100)
// receives the vertex data address (header + 20) and the two block addresses, the header's first halfword goes to
// +70, and the 18 bytes after it are unpacked - four 2-bit fields per byte - into words at descriptor + 12.
void model_load_mesh_header(uint32_t model) {
    constexpr uint32_t kMeshBank = 0x0C2D8258;   // pointer to the mesh bank
    constexpr uint32_t kVertexDataOffset = 20;
    constexpr uint32_t kPackedBytes = 18;
    constexpr uint32_t kFieldMask = 3;

    const Model record(model);
    const int32_t frame = record.mesh_frame();
    const uint32_t bank = load<uint32_t>(kMeshBank);
    const MeshDescriptor descriptor(record.mesh_descriptor());
    const MeshBankEntry entry(static_cast<uint32_t>(frame) * MeshBankEntry::kBytes + bank);
    const uint32_t header = entry.header_offset() + bank;
    descriptor.set_vertex_data(header + kVertexDataOffset);
    descriptor.set_second(entry.second_offset() + bank);
    descriptor.set_third(bank + entry.third_offset());
    record.set_mesh_header_word(load<int16_t>(header));

    for (uint32_t i = 0; i < kPackedBytes; ++i) {
        const uint32_t packed = load<uint8_t>(header + 2 + i);
        // Lowest field to the top byte: (f0 << 24) | (f1 << 16) | (f2 << 8) | f3.
        uint32_t word = packed & kFieldMask;
        word = word << 8 | ((packed >> 2) & kFieldMask);
        word = word << 8 | ((packed >> 4) & kFieldMask);
        word = word << 8 | ((packed >> 6) & kFieldMask);
        descriptor.set_unpacked(i, word);
    }
}

namespace {

// The compiler's unsigned-to-float conversion: convert as signed, then add 2^32 when the top bit was set.
float unsigned_to_float(uint32_t value) {
    constexpr float kTwoTo32 = 4294967296.0f;
    float result = static_cast<float>(static_cast<int32_t>(value));
    if (static_cast<int32_t>(value) < 0) result += kTwoTo32;
    return result;
}

}  // namespace

// Adds an animation envelope to selected channels of a model. The animation time (+72 frame, +74 sub-frame, as
// 8.8 fixed point) is placed in the envelope start (+88) / peak (+90) / end (+92), all in frames; outside
// [start, end] nothing happens. The weight rises linearly from 0 at the start to 1 at the peak and falls back to 0
// at the end (0 for a zero-length side). Amount (+96) times the weight is added to the first float of each of the
// seven 12-byte channels at +132 whose bit (from bit 31 down) is set in the channel mask (+84); a mirrored model
// (flag bit 1 of +24) swaps the mask's left/right channel bits (25 <-> 26, 27 <-> 28) first.
void model_add_envelope(uint32_t model) {
    constexpr uint32_t kMirrored = 0x2;
    constexpr uint32_t kLowerPairs = 0x0A000000, kUpperPairs = 0x14000000, kUnswapped = 0xE0000000;
    constexpr uint32_t kChannelCount = 7, kFirstChannelBit = 0x80000000;

    const Model record(model);
    const uint32_t time = static_cast<uint32_t>(record.time_frame()) << 8 |
                          static_cast<uint32_t>(record.time_subframe()) >> 8;
    const uint32_t end = static_cast<uint32_t>(static_cast<int32_t>(record.envelope_end())) << 8;
    if (!(end >= time)) return;
    const uint32_t start = static_cast<uint32_t>(static_cast<int32_t>(record.envelope_start())) << 8;
    if (!(time >= start)) return;
    const uint32_t peak = static_cast<uint32_t>(static_cast<int32_t>(record.envelope_peak())) << 8;

    float weight;
    if (!(time >= peak)) {
        const uint32_t rise = peak - start;
        weight = rise == 0 ? 0.0f : unsigned_to_float(time - start) / unsigned_to_float(rise);
    } else {
        const uint32_t fall = end - peak;
        weight = fall == 0 ? 0.0f : unsigned_to_float(end - time) / unsigned_to_float(fall);
    }

    uint32_t mask = record.channel_mask();
    if (record.flags() & kMirrored) {
        mask = (((mask & kLowerPairs) << 1) | ((mask & kUpperPairs) >> 1)) | (mask & kUnswapped);
    }
    const float amount = record.envelope_amount() * weight;
    uint32_t bit = kFirstChannelBit;
    for (uint32_t i = 0; i < kChannelCount; ++i, bit >>= 1) {
        const uint32_t channel = record.envelope_channel(i);
        if ((mask & bit) == bit) store<float>(channel, load<float>(channel) + amount);
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0A8720, model_load_mesh_header, game::gfx::model_load_mesh_header)
VS2_GAME_FUNCTION(0x0C0AA80A, model_update_transform_cache, game::gfx::update_transform_cache)
VS2_GAME_FUNCTION(0x0C0AA6B8, model_add_envelope, game::gfx::model_add_envelope)
