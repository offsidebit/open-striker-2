// Particles thrown up by a moving player (they look like dust or spray: they start 0.3 above the ground with a
// small random spread). The pool at 0C25AE28 has 64 particles of 28 bytes; a particle is free when its s16 at +0
// is zero. Interpretation of the inputs is inferred from how they are used.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSlowFrame = 0x0C2E45E2;  // byte: particles are only spawned on these frames
constexpr uint32_t kPool = 0x0C25AE28;
constexpr int32_t kPoolSize = 64;
constexpr uint32_t kParticleSize = 28;

class Particle : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    bool free() const { return load<int16_t>(at(0)) == 0; }            // +0 (s16): life, 0 = free
    void set_life(int16_t value) const { store<int16_t>(at(0), value); }
    void set_kind(int16_t value) const { store<int16_t>(at(2), value); }  // +2 (s16)
    void set_x(float value) const { store<float>(at(4), value); }        // +4, +8, +12: position
    void set_y(float value) const { store<float>(at(8), value); }
    void set_z(float value) const { store<float>(at(12), value); }
    void set_vx(float value) const { store<float>(at(16), value); }      // +16, +20, +24: velocity
    void set_vy(float value) const { store<float>(at(20), value); }
    void set_vz(float value) const { store<float>(at(24), value); }
};

constexpr uint32_t kPlayerSpeed = 2996;  // float in the player record: below 0.4 the larger foot offset is used

constexpr uint32_t kRandomAbs = 0x0C10AA1C;  // rand_float_abs()

float clamp_step(float value) {
    constexpr float kLow = -0x1.999998p-3f;  // game value -0.199999988 (0xBE4CCCCC)
    constexpr float kHigh = 0x1.999998p-3f;  // game value 0.199999988 (0x3E4CCCCC)
    if (kLow > value) value = kLow;
    if (value > kHigh) value = kHigh;
    return value;
}

}  // namespace

// player_spawn_motion_particles @0C09560E: spawns particles for a player moving from (prevX, prevZ) to (x, z) when one of the two
// heights (offset by the foot height) is below the ground. The spread per axis is clamped to 0.2; nothing is spawned
// when the horizontal step is short compared with the scale. The count is 25 * scale * step-squared (at least 1).
void spawn_motion_particles(uint32_t player, float x, float height, float z, float prevX, float prevHeight,
                            float prevZ, float scale) {
    constexpr float kSlowSpeed = 0x1.999998p-2f;     // game value 0.399999976 (0x3ECCCCCC)
    constexpr float kSlowOffset = -0x1.c28f5cp-3f;   // game value -0.219999999 (0xBE6147AE)
    constexpr float kFastOffset = -0x1.581062p-5f;   // game value -0.0419999994 (0xBD2C0831)
    constexpr float kMinStepScale = 0x1.70a3d4p-6f;  // game value 0.0224999972 (0x3CB851EA)
    constexpr float kCountScale = 25.0f;
    constexpr float kSpreadScale = 0x1.47ae14p-1f;   // game value 0.639999986 (0x3F23D70A)
    constexpr float kRandomScale = 0x1.999998p-4f;   // game value 0.099999994 (0x3DCCCCCC)
    constexpr float kRandomBias = -0x1.999998p-5f;   // game value -0.049999997 (0xBD4CCCCC)
    constexpr float kDamping = 0x1.999998p-1f;       // game value 0.799999952 (0x3F4CCCCC)
    constexpr float kStartHeight = 0x1.333332p-2f;   // game value 0.299999982 (0x3E999999)
    constexpr int16_t kNewLife = 1;

    GuestFrame frame(68);  // six saved registers, four float registers, return address, MACL, five local words
    if (load<int8_t>(kSlowFrame) == 0) return;

    const float offset = kSlowSpeed > load<float>(player + kPlayerSpeed) ? kSlowOffset : kFastOffset;
    const float foot = height + offset;
    const float prevFoot = prevHeight + offset;
    float dip;
    if (0.0f > foot) {
        dip = std::fabs(prevFoot - foot);
    } else if (0.0f > prevFoot) {
        dip = std::fabs(foot - prevFoot);
    } else {
        return;
    }

    const float dx = clamp_step(x - prevX);
    dip = clamp_step(dip);
    const float dz = clamp_step(z - prevZ);
    const float dzSquare = dz * dz;
    const float step = dx * dx + dzSquare;
    if (scale * scale * kMinStepScale > step) return;

    int32_t count = static_cast<int32_t>(op_ftrc(scale * step * kCountScale));
    if (count == 0) count = 1;
    const float rise = dip * kSpreadScale;
    for (int32_t spawned = 0; spawned < count; ++spawned) {
        int32_t index = 0;
        while (!Particle(kPool + index * kParticleSize).free()) {
            if (++index >= kPoolSize) break;
        }
        if (index == kPoolSize) return;
        const Particle particle(kPool + index * kParticleSize);
        particle.set_x(x);
        const float randomX = call_game<float>(kRandomAbs);
        particle.set_vx((randomX * kRandomScale + dx + kRandomBias) * kDamping);
        particle.set_z(z);
        const float randomZ = call_game<float>(kRandomAbs);
        particle.set_vz((randomZ * kRandomScale + dz + kRandomBias) * kDamping);
        particle.set_y(kStartHeight);
        particle.set_vy(rise);
        particle.set_life(kNewLife);
        particle.set_kind(0);
    }
}

// Foot tracking: two 3-float points (left at +0, right at +12) per player for 22 players at 0C25B528 (stride 24);
// -400 marks a foot that is not tracked.
namespace {

constexpr uint32_t kFeet = 0x0C25B528;
constexpr uint32_t kFeetStride = 24;
constexpr int32_t kTrackedPlayers = 22;
constexpr uint32_t kLeftFoot = 0, kRightFoot = 12;
constexpr uint32_t kFrameStep = 0x0C29E120;  // word: frames elapsed this tick

constexpr uint32_t kContextPlayers = 196;    // one word per player in the context
constexpr uint32_t kPlayerPosture = 19;      // s8: above 2 the feet are not tracked
constexpr uint32_t kPlayerFlags = 28;        // word: 0x2000 = has a body, 0x1000 = feet do not spray
constexpr uint32_t kHasBody = 0x2000;
constexpr uint32_t kNoSpray = 0x1000;
constexpr uint32_t kPlayerDescriptor = 68;   // s16: zero for players without a descriptor
constexpr uint32_t kLeftFootBone = 1920 + 896 + 48;   // floats x, y, z of the left foot's bone
constexpr uint32_t kRightFootBone = 1920 + 704 + 48;  // floats x, y, z of the right foot's bone

constexpr uint32_t kSpawnParticles = 0x0C09560E;  // player_spawn_motion_particles(player, x, y, z, prevX, prevY, prevZ, scale)

void set_point(uint32_t point, float x, float y, float z) {
    store<float>(point + 0, x);
    store<float>(point + 4, y);
    store<float>(point + 8, z);
}

}  // namespace

// player_step_feet_and_particles @0C0959B8: when time advanced this tick (the original branches into the body at 0C0957B4): moves
// every tracked foot to its bone, spraying particles for feet that were tracked and may spray, then advances the
// particle pool: velocities are damped by 0.9 (the vertical one after gravity), and particles below -0.15 die.
void step_feet_and_particles(ContextPointer context) {
    constexpr float kStepScale = 0x1.0p-8f;          // 1/256 (0x3B800000)
    constexpr float kUntrackedLimit = -200.0f;
    constexpr float kUntracked = -400.0f;
    constexpr float kGravityScale = 0x1.64840ep-9f;  // game value 0.00272 (0x3B324207)
    constexpr float kDamping = 0x1.cccccc0p-1f;      // game value 0.899999976 (0x3F666666)
    constexpr float kFloor = -0x1.333332p-3f;        // game value -0.149999991 (0xBE199999)
    constexpr int8_t kMaxTrackedPosture = 2;

    if (load<uint32_t>(kFrameStep) == 0) return;
    GuestFrame frame(48);  // six saved registers, three float registers, return address, MACL, one local word
    const float scale = static_cast<float>(load<int32_t>(kFrameStep)) * kStepScale;

    for (int32_t i = 0; i < kTrackedPlayers; ++i) {
        const uint32_t feet = kFeet + kFeetStride * i;
        const uint32_t player = load<uint32_t>(context.address + kContextPlayers + 4 * i);
        if (load<int8_t>(player + kPlayerPosture) > kMaxTrackedPosture ||
            (load<uint32_t>(player + kPlayerFlags) & kHasBody) == 0) {
            for (uint32_t offset = 0; offset < kFeetStride; offset += 4) store<float>(feet + offset, kUntracked);
            continue;
        }
        const uint32_t left = feet + kLeftFoot;
        const float prevLeftX = load<float>(left), prevLeftY = load<float>(left + 4), prevLeftZ = load<float>(left + 8);
        const uint32_t leftBone = player + kLeftFootBone;
        const float leftX = load<float>(leftBone), leftY = load<float>(leftBone + 4), leftZ = load<float>(leftBone + 8);
        set_point(left, leftX, leftY, leftZ);
        const bool sprays = load<int16_t>(player + kPlayerDescriptor) != 0 &&
                            (load<uint32_t>(player + kPlayerFlags) & kNoSpray) == 0;
        if (prevLeftX > kUntrackedLimit && sprays) {
            call_game<void>(kSpawnParticles, player, leftX, leftY, leftZ, prevLeftX, prevLeftY, prevLeftZ, scale);
        }

        const uint32_t right = feet + kRightFoot;
        const float prevRightX = load<float>(right), prevRightY = load<float>(right + 4);
        const float prevRightZ = load<float>(right + 8);
        const uint32_t rightBone = player + kRightFootBone;
        const float rightX = load<float>(rightBone), rightY = load<float>(rightBone + 4);
        const float rightZ = load<float>(rightBone + 8);
        set_point(right, rightX, rightY, rightZ);
        if (prevRightX > kUntrackedLimit && sprays) {
            call_game<void>(kSpawnParticles, player, rightX, rightY, rightZ, prevRightX, prevRightY, prevRightZ,
                            scale);
        }
    }

    const float fall = -(scale * kGravityScale);
    for (int32_t index = 0; index < kPoolSize; ++index) {
        const uint32_t particle = kPool + index * kParticleSize;
        if (Particle(particle).free()) continue;
        const float vx = load<float>(particle + 16) * kDamping;
        const float vy = (load<float>(particle + 20) + fall) * kDamping;
        const float vz = load<float>(particle + 24) * kDamping;
        const float x = load<float>(particle + 4) + vx;
        const float y = load<float>(particle + 8) + vy;
        const float z = load<float>(particle + 12) + vz;
        if (kFloor > y) {
            Particle(particle).set_life(0);
            continue;
        }
        const Particle p(particle);
        p.set_x(x);
        p.set_y(y);
        p.set_z(z);
        p.set_vx(vx);
        p.set_vy(vy);
        p.set_vz(vz);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0959B8, player_step_feet_and_particles, game::player::step_feet_and_particles)
VS2_GAME_FUNCTION(0x0C09560E, player_spawn_motion_particles, game::player::spawn_motion_particles)
