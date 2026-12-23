// Restarting the event ring at a point between two body points of a player.
//
// The context object (the caller's current object) holds at +0x128 the
// address of a player-like record and at +0x04 the event ring. Two 64-byte
// slot records of that player (slots 18 and 19 of the array at +0x780; their
// position triple is at +0x30) are averaged, the ring gets a new entry there
// (match_ring_begin_at_point) and is cleared for the owner byte at +0x0C of the second
// argument. What the two slots are (presumably two points of the body model)
// is not established; the names stay neutral.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match/functions.h"
#include "math/functions.h"
#include "player/ai/functions.h"
#include "player/motion/functions.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kSourcePlayer = 0x128;          // context: address of the player whose slots are averaged
constexpr uint32_t kRing = 0x04;                   // context: the event ring
constexpr uint32_t kOwnerByte = 0x0C;              // s8 of the second argument, passed to match_event_clear
constexpr uint32_t kDoneFlag = 45;                 // u8 of the first argument, set to 1 at the end
constexpr uint32_t kBlendSpeed = 0x4A0;            // float of the second argument, passed to the blend helper

constexpr uint32_t kSlotArray = 0x780;             // offset in a player: 64-byte slot records
constexpr uint32_t kSlotStride = 0x40;
constexpr uint32_t kSlotA = 19, kSlotB = 18;

constexpr float kHalf = 0.5f;

uint32_t slot_address(uint32_t player, uint32_t slot) { return player + kSlotArray + kSlotStride * slot; }

// The two slot positions, copied into locals of the original's frame the way it
// did (A at +0, B at +12) through vec_copy_xyz_0x30.
void copy_slot_positions(const GuestFrame& frame, uint32_t player) {
    call::vec_copy_xyz_0x30(slot_address(player, kSlotA), frame[0], frame[4], frame[8]);
    call::vec_copy_xyz_0x30(slot_address(player, kSlotB), frame[12], frame[16], frame[20]);
}

float local(const GuestFrame& frame, uint32_t offset) { return load<float>(frame[offset]); }

// Pushes the point into the ring, clears the ring for the owner and marks the
// first argument done.
void push_and_finish(ContextPointer context, uint32_t record, uint32_t object, float x, float y, float z) {
    call::match_ring_begin_at_point(load<uint32_t>(context.address + kRing), x, y, z);
    const int32_t owner = load<int8_t>(object + kOwnerByte);
    call::match_event_clear(load<uint32_t>(context.address + kRing), owner);
    store<uint8_t>(record + kDoneFlag, 1);
}

}  // namespace

// match_restart_ring_weighted: like restart_ring_at_midpoint, after running the blend helper
// on `object` with flags 0x840000. With a positive weight (capped at 1) the
// point moves from the midpoint towards a second point: the pair-0 offset of
// `object` (ai_pair_midpoint3, writing slot B's locals; it leaves them unchanged
// when the pair does not apply), averaged with the midpoint.
void restart_ring_weighted(ContextPointer context, uint32_t record, uint32_t object, float weight) {
    constexpr uint32_t kBlendFlags = 0x00840000;
    constexpr uint32_t kPair = 1;
    GuestFrame frame(48);  // r13, r12, fr15, fr14, pr and 28 bytes of locals
    const uint32_t source = load<uint32_t>(context.address + kSourcePlayer);
    call::player_probe_pose(object, kBlendFlags, load<float>(object + kBlendSpeed));
    copy_slot_positions(frame, source);
    float x = (local(frame, 0) + local(frame, 12)) * kHalf;
    float y = (local(frame, 4) + local(frame, 16)) * kHalf;
    float z = (local(frame, 8) + local(frame, 20)) * kHalf;
    if (weight > 0.0f) {
        if (weight > 1.0f) weight = 1.0f;
        {
            GuestFrame stackArgument(4);  // the fifth argument: where the z goes
            store<uint32_t>(stackArgument[0], frame[20]);
            call::ai_pair_midpoint3(object, kPair, frame[12], frame[16]);
        }
        const float targetX = (x + local(frame, 12)) * kHalf;
        const float targetY = (y + local(frame, 16)) * kHalf;
        const float targetZ = (z + local(frame, 20)) * kHalf;
        x = weight * (targetX - x) + x;
        y = weight * (targetY - y) + y;
        z = weight * (targetZ - z) + z;
    }
    push_and_finish(context, record, object, x, y, z);
}

// match_blend_and_compare_slots: runs the blend helper on `object` with flags 0x2200, then
// tells whether the second float of the source player's slot 21 (+0x34) is
// greater than that of slot 20.
int32_t blend_and_compare_slots(ContextPointer context, uint32_t /*unused*/, uint32_t object) {
    constexpr uint32_t kBlendFlags = 0x2200;
    constexpr uint32_t kSlotHigh = 21, kSlotLow = 20, kSecondFloat = 0x34;
    GuestFrame frame(12);  // pr and 8 bytes of locals
    const uint32_t source = load<uint32_t>(context.address + kSourcePlayer);
    call::player_probe_pose(object, kBlendFlags, load<float>(object + kBlendSpeed));
    const float high = load<float>(slot_address(source, kSlotHigh) + kSecondFloat);
    const float low = load<float>(slot_address(source, kSlotLow) + kSecondFloat);
    return high > low ? 1 : 0;
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C067618, match_restart_ring_weighted, game::match::restart_ring_weighted)
VS2_GAME_FUNCTION(0x0C067C40, match_blend_and_compare_slots, game::match::blend_and_compare_slots)
