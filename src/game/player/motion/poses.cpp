// Player poses.
//
// Mirroring of a player's pose snapshot (called by player_snapshot_pose when the pose has to be flipped to the other
// side). The pose holds float components at fixed offsets; mirroring negates some, reflects two angle-like values
// about 16383, and exchanges left/right pairs of three-float vectors, negating the components that change sign.
//
// Every touched float is read and written exactly once (the swaps read both members before writing either), so the
// order of the steps does not change the result; the steps below still follow the original's order.
#include <algorithm>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kUpperBlock = 0x80;   // first group of pose floats (+128 .. +208)
constexpr uint32_t kLowerBlock = 0xD4;   // second group of pose floats (+212 .. +376)
constexpr uint32_t kTailA = 0x180;       // single floats after the groups (+384, +396)
constexpr uint32_t kTailB = 0x18C;
constexpr float kReflectAxis = 16383.0f;  // values are reflected as axis - (value - axis)

void negate(uint32_t address) { store<float>(address, -load<float>(address)); }

void reflect(uint32_t address) {
    const float delta = load<float>(address) - kReflectAxis;
    store<float>(address, kReflectAxis - delta);
}

// Exchanges two floats, optionally negating both.
void exchange(uint32_t a, uint32_t b, bool negated) {
    const float va = load<float>(a), vb = load<float>(b);
    store<float>(b, negated ? -va : va);
    store<float>(a, negated ? -vb : vb);
}

// Exchanges two three-float vectors component by component; `negatedMask` bit k negates component k.
void exchange_vectors(uint32_t a, uint32_t b, uint32_t negatedMask) {
    for (uint32_t k = 0; k < 3; ++k) exchange(a + 4 * k, b + 4 * k, (negatedMask >> k) & 1);
}

constexpr uint32_t kFirst = 1, kSecondThird = 6, kFirstSecond = 3;

}  // namespace

void mirror_pose_x(uint32_t pose) {
    const uint32_t upper = pose + kUpperBlock;
    negate(upper + 0);
    negate(upper + 12);
    negate(upper + 24);
    exchange_vectors(upper + 36, upper + 48, kFirst);
    exchange_vectors(upper + 60, upper + 72, kFirst);

    const uint32_t lower = pose + kLowerBlock;
    negate(lower + 0);
    negate(lower + 4);
    negate(lower + 12);
    reflect(lower + 16);
    negate(lower + 20);
    reflect(lower + 28);
    exchange_vectors(lower + 36, lower + 72, kSecondThird);
    exchange_vectors(lower + 48, lower + 84, kSecondThird);
    exchange_vectors(lower + 60, lower + 96, kSecondThird);
    negate(lower + 108);
    reflect(lower + 112);
    negate(lower + 116);
    exchange_vectors(lower + 120, lower + 144, kSecondThird);
    exchange_vectors(lower + 132, lower + 156, kFirstSecond);
    negate(pose + kTailA);
    negate(pose + kTailB);
}

namespace {

constexpr uint32_t kHeadingWord = 0x0C2E45E4;   // u16: base heading handed to the pose set-up
constexpr uint32_t kPoseObjects = 0x0C2E4428;   // 56 object words
constexpr uint32_t kLevelRows = 0x0C2E65BC;     // rows of 80 bytes per level, 40 per side; byte +10 is a base
constexpr uint32_t kMeterRecord = 0x0C2E6750;   // signed bytes: +9 offset, +10 scale of the meter term
constexpr uint32_t kPhase13Level = 0x0C29E15A;  // signed byte: the level used in phase 13
constexpr uint32_t kComputeMeter = 0x0C0CD5DE;  // hud_compute_meter_level(level index, side)
constexpr uint32_t kSetupPose = 0x0C092B64;     // effect_setup_slot_from_table(object, index)
constexpr int32_t kPoseObjectCount = 56;

constexpr uint32_t kContextSides = 12;          // context word: record with side byte +10, level byte +11 and
                                                // 36-byte side entries from +36 (u16 at +4)
constexpr uint32_t kContextPhase = 52;          // context word: record with s16 codes at +8 and +16
constexpr int32_t kNoSide = -2;
constexpr int32_t kMaxLevel = 5, kMaxLevelIndex = 4;
constexpr float kMeterDivisor = 5.0f;
constexpr int32_t kHeadingLimit = 14336;
constexpr uint32_t kQuarterTurn = 16384;

// Lean of the poses in heading units, from the side's level, the meter and the side entry; 0 without a side.
int32_t pose_lean(ContextPointer context) {
    const int32_t side = load<int8_t>(load<uint32_t>(context.address + kContextSides) + 10);
    if (side == kNoSide) return 0;

    const uint32_t phaseRecord = load<uint32_t>(context.address + kContextPhase);
    uint32_t level = load<int16_t>(phaseRecord + 16) == 13
                         ? static_cast<uint32_t>(load<int8_t>(kPhase13Level)) + 255
                         : static_cast<uint32_t>(load<int8_t>(load<uint32_t>(context.address + kContextSides) + 11));
    if (static_cast<int32_t>(level & 0xFF) > kMaxLevel) level = kMaxLevel;
    const uint32_t levelByte = level & 0xFF;
    const int32_t index = std::min(std::max(static_cast<int32_t>(levelByte) - 1, 0), kMaxLevelIndex);
    const int32_t base = load<uint8_t>(kLevelRows + 80 * index + 40 * side + 10);

    int32_t lean = base;
    if (levelByte != 0) {
        call_game<void>(kComputeMeter, static_cast<uint32_t>(index), side);
        const float scaled = static_cast<float>(load<int8_t>(kMeterRecord + 10)) * static_cast<float>(index + 1);
        const uint32_t sideEntry = load<uint32_t>(context.address + kContextSides) + 36 + 36 * side;
        lean = load<int8_t>(kMeterRecord + 9) + static_cast<int32_t>(op_ftrc(scaled / kMeterDivisor)) +
               (base - 2 * static_cast<int32_t>(load<uint16_t>(sideEntry + 4)) - 2 * static_cast<int32_t>(levelByte));
    }
    const int32_t shifted = static_cast<int32_t>(static_cast<uint32_t>(lean) << 9);
    int32_t heading = shifted < -kHeadingLimit ? -kHeadingLimit : shifted > kHeadingLimit ? kHeadingLimit : shifted;
    if (side == 0) heading = -heading;
    return heading;
}

}  // namespace

// Sets the base heading of the poses (a quarter turn, plus the lean in phases 0 and 4) and sets up all 56 poses.
void refresh_poses(ContextPointer context) {
    GuestFrame frame(28);  // five saved registers, return address and one local word
    const int32_t lean = pose_lean(context);
    const int32_t phase = load<int16_t>(load<uint32_t>(context.address + kContextPhase) + 8);
    store<uint16_t>(kHeadingWord, static_cast<uint16_t>(phase == 0 || phase == 4 ? lean + kQuarterTurn : kQuarterTurn));
    for (int32_t i = 0; i < kPoseObjectCount; ++i) call_game<void>(kSetupPose, load<uint32_t>(kPoseObjects + 4 * i), i);
}

namespace {

constexpr uint32_t kClampedFixedValue = 0x0C0A878C;   // player_clamped_fixed_value(player) -> animation time
constexpr uint32_t kEvaluatePose = 0x0C0A8876;        // anim_evaluate_pose(player, time, pose, mode)
constexpr uint32_t kMirrorPoseX = 0x0C0A8C1E;         // player_mirror_pose_x(player)
constexpr uint32_t kInterpolatePose =
    0x0C0AA5B8;     // player_snapshot_rotate_to_heading(player): blends towards the snapshot
constexpr uint32_t kPoseDiff = 0x0C0AA4F4;            // player_pose_diff(player)
constexpr uint32_t kFoldAngleTriplets = 0x0C0AA456;   // math_fold_angle_triplets(triplets)
constexpr uint32_t kBlendFraction = 0x0C0AA548;       // player_pose_add_fading_offset(player)
constexpr uint32_t kAddEnvelope = 0x0C0AA6B8;         // model_add_envelope(player)

constexpr uint32_t kPoseFlags = 24;          // word
constexpr uint32_t kFlagMirrored = 0x2;      // the pose is flipped to the other side
constexpr uint32_t kFlagBlending = 0x1000;   // a blend from the previous pose is running
constexpr uint32_t kBlendFrozen = 80;        // s8: non-zero skips the blend steps
constexpr uint32_t kEnvelopeMode = 94;       // s8: 1 adds the envelope
constexpr uint32_t kAngleTriplets = 944;     // the triplets math_fold_angle_triplets normalises

constexpr uint32_t kSnapshotUpper = 404;     // copy of the 21 upper-block floats
constexpr uint32_t kSnapshotLower = 488;     // copy of the 48 lower-block floats
constexpr uint32_t kLowerShorts = 764;       // the 48 lower-block floats truncated to s16
constexpr uint32_t kUpperCount = 21, kLowerCount = 48;

bool blending(uint32_t player) {
    return load<int8_t>(player + kBlendFrozen) == 0 && (load<uint32_t>(player + kPoseFlags) & kFlagBlending) != 0;
}

// The original copies with fmov.s; a word copy moves the same bits.
void copy_words(uint32_t from, uint32_t to, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) store<uint32_t>(to + 4 * i, load<uint32_t>(from + 4 * i));
}

}  // namespace

// player_snapshot_pose @0C0A87B8: while a blend runs (+80 clear, flag 0x1000) the previous pose blocks are saved
// first; then the pose is evaluated at the player's animation time, mirrored when flag 2 is set, blended (the
// blend flags are re-read after the calls), the envelope added in mode 1, and finally the lower block is truncated
// into the s16 table at +764 (the original reaches that last loop by a branch into the code at 0C0A8BFC).
void snapshot_pose(uint32_t player, uint32_t mode) {
    // r13, the return address and one local word, the mode byte.
    GuestFrame frame(12);
    store<uint8_t>(frame[0], static_cast<uint8_t>(mode));
    const uint32_t time = call_game<uint32_t>(kClampedFixedValue, player);
    if (blending(player)) {
        copy_words(player + kUpperBlock, player + kSnapshotUpper, kUpperCount);
        copy_words(player + kLowerBlock, player + kSnapshotLower, kLowerCount);
    }
    const int32_t signedMode = load<int8_t>(frame[0]);
    call_game<void>(kEvaluatePose, player, time, player + kUpperBlock, static_cast<uint32_t>(signedMode));
    if ((load<uint32_t>(player + kPoseFlags) & kFlagMirrored) != 0) call_game<void>(kMirrorPoseX, player);
    if (load<int8_t>(player + kBlendFrozen) == 0) {
        if ((load<uint32_t>(player + kPoseFlags) & kFlagBlending) != 0) {
            call_game<void>(kInterpolatePose, player);
            call_game<void>(kPoseDiff, player);
            call_game<void>(kFoldAngleTriplets, player + kAngleTriplets);
        }
        call_game<void>(kBlendFraction, player);
    }
    if (load<int8_t>(player + kEnvelopeMode) == 1) call_game<void>(kAddEnvelope, player);

    for (uint32_t i = 0; i < kLowerCount; ++i) {
        const uint32_t truncated = op_ftrc(load<float>(player + kLowerBlock + 4 * i));
        store<uint16_t>(player + kLowerShorts + 2 * i, static_cast<uint16_t>(truncated));
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A8C1E, player_mirror_pose_x, game::player::mirror_pose_x)
VS2_GAME_FUNCTION(0x0C092784, player_refresh_poses, game::player::refresh_poses)
VS2_GAME_FUNCTION(0x0C0A87B8, player_snapshot_pose, game::player::snapshot_pose)
