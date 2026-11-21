// Whether two players move in roughly the same direction, measured on the animation probe: each player's probe is
// posed at his current animation time and at a slightly earlier one, and the headings of the two displacements are
// compared. `player` (r4) and `other` (r5) are player records (slot +12, animation time +1184, time step +1192);
// the context (r14) is the match context, whose +296 record is the probe.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kProbePose = 0x0C0DA884;   // player_probe_pose(player, pose mask, time)

constexpr uint32_t kPlayerSlot = 12;          // s8: key of the pair-field lookup
constexpr uint32_t kPlayerAnimTime = 1184;    // float
constexpr uint32_t kPlayerAnimStep = 1192;    // float: the earlier pose is taken this much before

constexpr uint32_t kCtxPairTable = 40;        // word: table for obj_pair_get_field
constexpr uint32_t kCtxProbe = 296;           // word: the probe record (64-byte slots from +1920)
constexpr uint32_t kSlotX = 48, kSlotZ = 56;  // floats of a probe slot: the posed point
constexpr uint32_t kPoseFieldMask = 0x1E000;

// Pose masks and the probe slot that receives the posed point.
constexpr uint32_t kMaskWithField = 512, kSlotWithField = 21;
constexpr uint32_t kMaskWithoutField = 8192, kSlotWithoutField = 20;
constexpr int32_t kQuarterTurn = 16383;

// r8..r13, pr and 80 bytes of locals. The direction helper the original inlines falls back on a frame word it never
// writes (the word after each 3-vector).
constexpr uint32_t kFrameBytes = 108;
constexpr uint32_t kStaleAfterOtherVector = 20, kStaleAfterPlayerVector = 36;

struct Point {
    float x, z;
};

// Poses `who`'s probe at his animation time and one step earlier and returns the displacement between the two
// posed points (read from the probe slot the pose mask selects).
Point probed_displacement(uint32_t who, uint32_t probe, ContextPointer context) {
    const uint32_t pairTable = load<uint32_t>(context.address + kCtxPairTable);
    const uint32_t key = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(who + kPlayerSlot)));
    const bool hasField = call_game<uint32_t>(refs::kPairGetField, pairTable, key, kPoseFieldMask) != 0;
    const uint32_t mask = hasField ? kMaskWithField : kMaskWithoutField;
    const uint32_t slotOffset = (hasField ? kSlotWithField : kSlotWithoutField) * refs::kSlotStride;
    const auto posed_point = [&] {
        const uint32_t slot = probe + refs::kSlotArray + slotOffset;
        return Point{load<float>(slot + kSlotX), load<float>(slot + kSlotZ)};
    };

    call_game<void>(kProbePose, who, mask, load<float>(who + kPlayerAnimTime));
    const Point now = posed_point();
    call_game<void>(kProbePose, who, mask, load<float>(who + kPlayerAnimTime) - load<float>(who + kPlayerAnimStep));
    const Point before = posed_point();
    return Point{now.x - before.x, now.z - before.z};
}

}  // namespace

// ai_pair_probed_headings_close @0C06511A: 1 when the probed movement of `other` and that of `player` point within a
// quarter turn of each other, else 0. (The original also copies the ball's position into an unused frame block.)
int32_t pair_probed_headings_close(uint32_t player, uint32_t other, ContextPointer context) {
    GuestFrame frame(kFrameBytes);
    const uint32_t probe = load<uint32_t>(context.address + kCtxProbe);
    const Point own = probed_displacement(player, probe, context);
    const Point theirs = probed_displacement(other, probe, context);

    // The inlined direction helper of the original works on the 3-vectors (x, z, -1); it asks the context's angle
    // routine (word +0) only when the third component is negative, which it always is.
    const float third = -1.0f;
    const auto heading = [&](const Point& v, uint32_t staleWord) -> uint32_t {
        if (0.0f > third) {
            const uint32_t angleRoutine = load<uint32_t>(context.address);
            return static_cast<uint16_t>(call_game<int32_t>(angleRoutine, v.x + -0.0f, v.z + -0.0f));
        }
        return load<uint32_t>(frame[staleWord]);
    };
    // The other's heading is kept on the stack while the player's is computed.
    const auto difference = [&] {
        const uint32_t theirHeading = heading(theirs, kStaleAfterOtherVector);
        const PushedWords spilled{theirHeading};
        return static_cast<int16_t>(theirHeading - heading(own, kStaleAfterPlayerVector));
    };
    // The inlined absolute value evaluates the difference twice.
    const int32_t magnitude = difference() >= 0 ? difference() : -difference();
    return static_cast<uint16_t>(magnitude) > kQuarterTurn ? 0 : 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06511A, ai_pair_probed_headings_close, game::player::pair_probed_headings_close)
