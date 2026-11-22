// Zone and cell classification of a player against points, and the per-frame helpers that call them.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

// Game routines that this file calls through the game's calling convention.
constexpr uint32_t kDistanceBand = 0x0C1003FC;
constexpr uint32_t kExtentBand = 0x0C100456;
constexpr uint32_t kProbeCell = 0x0C100360;
constexpr uint32_t kAngleToPoint = 0x0C1002D0;
constexpr uint32_t kDistanceToPoint = 0x0C100308;
constexpr uint32_t kSegmentHit = 0x0C109D76;
constexpr uint32_t kAnimStep = 0x0C0DA72E;
constexpr uint32_t kSnapshotPose = 0x0C0A87B8;
constexpr uint32_t kDrawObject = 0x0C0AA052;
constexpr uint32_t kResolveTarget = 0x0C0DE188;
constexpr uint32_t kTargetPriority = 0x0C0686F4;
constexpr uint32_t kTryAction = 0x0C0BD030;

constexpr uint32_t kPlayerModeBeyond = 0x3C, kPlayerModeWithin = 0x3D;  // mode bytes, see distance_band

// The mode byte that goes with a comparison result: +0x3C when the value is beyond the limit, else +0x3D.
int32_t mode_byte(uint32_t player, bool beyond) {
    return load<int8_t>(player + (beyond ? kPlayerModeBeyond : kPlayerModeWithin));
}

}  // namespace

// Angle (16 bits) from a point to one of the player's stored positions (+0x2EC/+0x2E8 for which == 3, else
// +0x2F4/+0x2F0), by the routine the context points to (its first word).
int32_t player_angle_to_point(uint32_t player, uint32_t which, float x, float z, ContextPointer context) {
    GuestFrame frame(16);  // saved r13, fr14, fr15 and pr
    constexpr uint32_t kStoredZ3 = 0x2EC, kStoredZ = 0x2F4;
    const uint32_t routine = load<uint32_t>(context.address);
    const uint32_t zOffset = which == 3 ? kStoredZ3 : kStoredZ;
    const float dz = load<float>(player + zOffset) - z;
    const float dx = load<float>(player + zOffset - 4) - x;
    const int32_t angle = call_game<int32_t>(routine, dx, dz);
    return static_cast<uint16_t>(angle);
}

// Probes the cell grid between the player's table values (+0x40 + 4 * index, scaled by fixed factors) at (x, z) with
// a segment test. Gives 4 when the segment hits, else the player's signed index byte (+0x3A when z is above 0, else
// +0x3B).
int32_t player_probe_cell(uint32_t player, uint32_t slot, float x, float z) {
    GuestFrame frame(32);  // saved r12, r13, fr13..fr15 and pr, two locals
    constexpr uint32_t kTable = 0x40;
    constexpr uint32_t kIndexAbove = 0x3A, kIndexBelow = 0x3B;
    constexpr int32_t kHit = 4;
    const float kScaleA = 34.0f;
    const float kScaleB = float_from_bits(0x40723D70);
    const float kScaleC = float_from_bits(0x42518000);
    const int32_t index = load<int8_t>(player + (z > 0.0f ? kIndexAbove : kIndexBelow));
    const float reach = load<float>(player + kTable + 4 * static_cast<uint32_t>(index));
    const float edge = load<float>(player + kTable + 4 * slot);
    const float scaledA = reach * kScaleA;
    const float scaledEdge = edge * kScaleC;
    const float scaledB = reach * kScaleB;
    const int32_t hit = call_game<int32_t>(kSegmentHit, x, z, x, scaledA, scaledEdge, scaledB, 0.0f, scaledA);
    return hit != 0 ? kHit : index;
}

// Combines the distance band, the extent band and two probes of the point into a zone code 0..3.
int32_t player_combined_zone(uint32_t player, float x, float z) {
    GuestFrame frame(28);  // saved r11..r13, fr14, fr15 and pr, one local
    constexpr int32_t kProbeSelectA = 2, kProbeSelectB = 3;
    constexpr int32_t kProbeHit = 4;
    const int32_t bandA = call_game<int32_t>(kDistanceBand, player, x);
    const int32_t bandB = call_game<int32_t>(kExtentBand, player, x);
    const int32_t average = (bandA + bandB) >> 1;
    const int32_t probeA = call_game<int32_t>(kProbeCell, player, static_cast<uint32_t>(kProbeSelectA), x, z);
    const int32_t probeB = call_game<int32_t>(kProbeCell, player, static_cast<uint32_t>(kProbeSelectB), x, z);
    switch (average) {
        case 0:
            if (bandB != 1) return average;
            if (probeA == kProbeHit) return average;
            return 1;
        case 1:
            if (bandB == 2 && probeB == kProbeHit) return 2;
            if (bandB != 3) return average;
            return probeB == kProbeHit ? 3 : 2;
        case 2: return 2;
        default: return 3;
    }
}

// Classifies a point (x, z) against the player's two extents (+0x48, +0x4C) at several fixed scales. The result is a
// single flag: 1, 2, 4, 8, 16, 32, 64 or 128.
int32_t player_classify_point(uint32_t player, float x, float z) {
    constexpr uint32_t kInner = 0x48, kOuter = 0x4C;
    const float kWide = float_from_bits(0x41A0CCCC);
    const float kScaleWide = float_from_bits(0x42057AE1);
    const float kScaleOuterA = float_from_bits(0x423C3D70);
    const float kScaleOuterB = float_from_bits(0x421047AE);
    const float kNarrow = float_from_bits(0x41119999);
    const float magnitude = 0.0f > z ? -z : z;
    const auto narrow = [&]() { return kNarrow > magnitude; };
    if (magnitude > kWide) {
        if (mode_byte(player, x > load<float>(player + kInner) * kScaleWide) == 2) return 16;
        if (mode_byte(player, x > load<float>(player + kOuter) * kScaleWide) == 3) return 128;
        return 2;
    }
    if (mode_byte(player, x > load<float>(player + kInner) * kScaleOuterB) == 2) {
        if (mode_byte(player, x > load<float>(player + kInner) * kScaleOuterA) == 2) {
            if (narrow()) return 4;
        }
        return 8;
    }
    if (mode_byte(player, x > load<float>(player + kOuter) * kScaleOuterB) == 3) {
        if (mode_byte(player, x > load<float>(player + kOuter) * kScaleOuterA) == 3) {
            if (narrow()) return 32;
        }
        return 64;
    }
    return 1;
}

// Samples the tracked object's position against the player's team: angles to its stored positions 3 and 2 (+0xF0,
// +0xF4) and distances to them (+0xF8, +0xFC).
void player_sample_field_zones(uint32_t player, ContextPointer context) {
    GuestFrame frame(16);  // saved r11..r13 and pr
    constexpr uint32_t kAngle3 = 0xF0, kAngle2 = 0xF4, kDistance3 = 0xF8, kDistance2 = 0xFC;
    const MatchContext ctx(context);
    const uint32_t object = load<uint32_t>(player);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeamIndex));
    const auto x = [&]() { return load<float>(object + 0x470); };
    const auto z = [&]() { return load<float>(object + 0x478); };
    store<uint32_t>(player + kAngle3, call_game<uint32_t>(kAngleToPoint, team, 3u, x(), z()));
    store<float>(player + kDistance3, call_game<float>(kDistanceToPoint, team, 3u, x(), z()));
    store<uint32_t>(player + kAngle2, call_game<uint32_t>(kAngleToPoint, team, 2u, x(), z()));
    store<float>(player + kDistance2, call_game<float>(kDistanceToPoint, team, 2u, x(), z()));
}

// Asks for a target priority of the player's object; when it is 1, lets the object's record try an action and stores
// the result byte at +0xE4 of the record the object points to (+0xD00).
void player_refresh_slot_a(uint32_t player) {
    GuestFrame frame(16);  // saved r8, r12, r13 and pr
    constexpr uint32_t kPriorityArg = 0x274, kActionArg = 0x3C4;
    constexpr uint32_t kRecordPointer = 0xD00, kResultByte = 0xE4;
    const uint32_t object = load<uint32_t>(player);
    const int32_t priority = call_game<int32_t>(kTargetPriority, player + kPriorityArg, object);
    if (priority != 1) return;
    const uint32_t resultAddress = load<uint32_t>(object + kRecordPointer) + kResultByte;
    const int32_t action = call_game<int32_t>(kTryAction, player + kActionArg, object);
    store<uint8_t>(resultAddress, static_cast<uint8_t>(action));
}

// Per-frame animation update: step the animation, snapshot the pose and draw, then clear bit 0x1000 of the flag word
// (+0x18, mirrored in +0x1C), copy the byte +0x13 to +0x14 and resolve the target. Finally +0x28 gets the 16-bit sum of
// the slot number (+0x2FE), the word at +0x2C and 0x8000, and +0x30 a copy of the word at +0x2C.
void player_anim_frame(uint32_t player) {
    constexpr uint32_t kFlags = 0x18, kFlagsCopy = 0x1C;
    constexpr uint32_t kByteSource = 0x13, kByteTarget = 0x14;
    constexpr uint32_t kCounter = 0x2C, kPhase = 0x28, kCounterCopy = 0x30;
    constexpr uint32_t kSlotNumber = 0x2FE;
    constexpr uint32_t kClearMask = 0xFFFFEFFF, kHalfTurn = 0x8000;
    {
        const GuestFrame frame(8);  // saved r13 and pr
        call_game<void>(kAnimStep, player);
        call_game<void>(kSnapshotPose, player, 0u);
        call_game<void>(kDrawObject, player);
    }
    const uint32_t flags = load<uint32_t>(player + kFlags) & kClearMask;
    const uint32_t counter = load<uint32_t>(player + kCounter);
    store<uint32_t>(player + kFlags, flags);
    store<uint32_t>(player + kFlagsCopy, flags);
    store<uint8_t>(player + kByteTarget, load<uint8_t>(player + kByteSource));
    {
        // The original pops that frame and enters the shared tail, which pushes r12, r13 and pr afresh.
        const GuestFrame frame(12);
        call_game<void>(kResolveTarget, player);
    }
    const uint32_t phase = static_cast<uint16_t>(static_cast<uint32_t>(load<int16_t>(player + kSlotNumber)) + counter +
                                                 kHalfTurn);
    store<uint32_t>(player + kPhase, phase);
    store<uint32_t>(player + kCounterCopy, counter);
}

// Distance and heading from the player's stored point (+0x2E8/+0x2EC) to the ball (record +0x3898 of the world
// record). The previous distance and heading move to +0x2FC and +0x304; the new ones go to +0x2F8 (0 when the squared
// distance is below a tiny threshold) and +0x300 (16-bit heading by the routine the context points to).
void player_update_ball_distance(uint32_t player, ContextPointer context) {
    GuestFrame frame(20);  // saved r13 and pr, three locals
    constexpr uint32_t kDistance = 0x2F8, kPreviousDistance = 0x2FC;
    constexpr uint32_t kHeading = 0x300, kPreviousHeading = 0x304;
    constexpr uint32_t kBallRecord = 0x3898;
    constexpr uint32_t kBallX = 0x08, kBallZ = 0x10;
    constexpr uint32_t kPointX = 0x2E8, kPointZ = 0x2EC;
    const float kCoincidentSquared = float_from_bits(0x33D6BF94);
    const MatchContext ctx(context);
    store<uint32_t>(player + kPreviousDistance, load<uint32_t>(player + kDistance));
    store<uint32_t>(player + kPreviousHeading, load<uint32_t>(player + kHeading));
    const uint32_t ball = load<uint32_t>(ctx.world() + kBallRecord);
    const float dx = load<float>(ball + kBallX) - load<float>(player + kPointX);
    const float dz = load<float>(ball + kBallZ) - load<float>(player + kPointZ);
    const float dzSquared = dz * dz;
    const float squared = dx * dx + dzSquared;
    store<float>(player + kDistance, kCoincidentSquared > squared ? 0.0f : std::sqrt(squared));
    const uint32_t routine = load<uint32_t>(context.address);
    const uint32_t ballAgain = load<uint32_t>(ctx.world() + kBallRecord);
    const float towardsZ = load<float>(player + kPointZ) - load<float>(ballAgain + kBallZ);
    const float towardsX = load<float>(player + kPointX) - load<float>(ballAgain + kBallX);
    const int32_t heading = call_game<int32_t>(routine, towardsX, towardsZ);
    store<uint32_t>(player + kHeading, static_cast<uint16_t>(heading));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C1002D0, player_angle_to_point, game::player::player_angle_to_point)
VS2_GAME_FUNCTION(0x0C100360, player_probe_cell, game::player::player_probe_cell)
VS2_GAME_FUNCTION(0x0C1004C0, player_combined_zone, game::player::player_combined_zone)
VS2_GAME_FUNCTION(0x0C100564, player_classify_point, game::player::player_classify_point)
VS2_GAME_FUNCTION(0x0C0E6524, player_sample_field_zones, game::player::player_sample_field_zones)
VS2_GAME_FUNCTION(0x0C0E6856, player_refresh_slot_a, game::player::player_refresh_slot_a)
VS2_GAME_FUNCTION(0x0C0DA840, player_anim_frame, game::player::player_anim_frame)
VS2_GAME_FUNCTION(0x0C0FF2D2, player_update_ball_distance, game::player::player_update_ball_distance)
