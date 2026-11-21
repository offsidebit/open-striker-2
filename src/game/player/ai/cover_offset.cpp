// An AI actor's step that takes up a position next to another player: the point a fixed distance from that player
// along the direction stored in the caller's record (+52), its x kept within +-50, is blended with the point
// sub_0c0a2ed6 returns, and the actor steers to the blend facing from the returned point to the offset point. The
// actor record holds its player (+0) and a second record (+4); +76 marks the step as started, +128/+136 keep the
// offset point. Called from the actor step at 0C09E51C with that caller's record; the context (r14) is the match
// context. The game meaning of the blend weights is not established.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kActiveSlotIndex = 0x0C09DF30;   // ai_active_slot_index(side) -> slot, -2 for none
constexpr uint32_t kRangePoint = 0x0C0A2ED6;        // ai_guard_arc_point(actor, &x, &z)
constexpr uint32_t kSteerToPoint = 0x0C0A408E;      // ai_steer_to_point(actor, mode, heading, x, z)
constexpr uint32_t kSteerStep = 0x0C0A0EE4;         // sub_0c0a0ee4(actor) -> its result is passed on

constexpr uint32_t kSideModes = 0x0C25B750;         // one word per side; 2 selects the near weights

constexpr uint32_t kContextAngle = 0;               // word: the angle function, (dx, dz) -> binary angle
constexpr uint32_t kContextPlayers = 196;           // player record per player index

constexpr uint32_t kActorPlayer = 0, kActorRecord = 4;
constexpr uint32_t kActorMode = 8;                  // u8: 2 may select the near weights
constexpr uint32_t kActorLatch = 14;                // s8
constexpr uint32_t kActorStarted = 76;              // word: non-zero once the step has run
constexpr uint32_t kActorPointX = 128, kActorPointZ = 136;   // floats: the offset point
constexpr uint32_t kRecordFlag675 = 675;            // byte of the actor's +4 record, set when the latch is clear

constexpr uint32_t kSourcePlayerIndex = 4;          // caller's record: word, the player to stand by
constexpr uint32_t kSourceDirection = 52;           // caller's record: word, a binary angle

constexpr uint32_t kPlayerSide = 14;                // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;

constexpr float kOffsetWithSlot = 0x1.60DC96p+2f;   // 5.5134635 (0x40B06E4B)
constexpr float kOffsetNoSlot = 0x1.9020C2p+2f;     // 6.25199938 (0x40C81061)
constexpr float kLimitX = 50.0f;
constexpr float kNearOwnWeight = 0.45f, kNearOffsetWeight = 0x1.199998p-1f;   // 0x3EE66666, 0.549999952 (0x3F0CCCCC)
constexpr float kFarOwnWeight = 0.65f, kFarOffsetWeight = 0.35f;              // 0x3F266666, 0x3EB33333
constexpr float kInnerBand = 41.5f;
constexpr float kHalf = 0.5f;
constexpr int32_t kNoSlot = -2;
constexpr uint32_t kSteerMode = 4;
constexpr int32_t kResultLatchClear = 675;          // the original leaves this offset in r0 when the latch is clear

}  // namespace

// sub_0c0a21cc @0C0A21CC. Once started (+76 set) only sub_0c0a0ee4 runs. Otherwise: offset point = the other player's
// position plus (sin, cos) of the direction times 6.252 (5.5135 while the side has an active slot), x clamped to
// +-50; blend = own * returned + offset weight * offset point (0.45/0.55 in actor mode 2 on a side of mode 2, else
// 0.65/0.35), averaged once more with the returned point when |x| < 41.5. The result is what the original leaves
// in r0: sub_0c0a0ee4's result, the latch byte, or 675.
int32_t ai_cover_offset_step(uint32_t actor, uint32_t source, ContextPointer context) {
    const uint32_t ctx = context.address;
    // Three saved registers, two saved floats, the return address and 24 bytes of locals: the returned point (+0,
    // +4), the scaled direction (+8, +12), the caller's record (+16) and the actor's +4 record (+20).
    GuestFrame frame(48);
    const uint32_t rangeX = frame[0], rangeZ = frame[4], offsetX = frame[8], offsetZ = frame[12];
    const uint32_t sourceSlot = frame[16], recordSlot = frame[20];
    store<uint32_t>(sourceSlot, source);
    store<uint32_t>(recordSlot, load<uint32_t>(actor + kActorRecord));
    const uint32_t player = load<uint32_t>(actor + kActorPlayer);
    if (load<uint32_t>(actor + kActorStarted) != 0) return call_game<int32_t>(kSteerStep, actor);

    const uint32_t otherIndex = load<uint32_t>(load<uint32_t>(sourceSlot) + kSourcePlayerIndex);
    const uint32_t other = load<uint32_t>(ctx + kContextPlayers + 4 * otherIndex);
    const int32_t side = load<int8_t>(player + kPlayerSide);
    const float distance =
        call_game<int32_t>(kActiveSlotIndex, side) == kNoSlot ? kOffsetNoSlot : kOffsetWithSlot;
    const math::SineCosine unit = math::fsca_sin_cos(load<uint32_t>(load<uint32_t>(sourceSlot) + kSourceDirection));
    store<float>(offsetX, unit.sin);
    store<float>(offsetZ, unit.cos);
    store<float>(offsetX, load<float>(offsetX) * distance);
    store<float>(offsetZ, load<float>(offsetZ) * distance);

    const float x = load<float>(other + kPlayerX) + load<float>(offsetX);
    const float z = load<float>(other + kPlayerZ) + load<float>(offsetZ);
    // The original tests a register it has just set to 1 before the clamp (0C0A224A); the arm taken when it is 0,
    // a different compare chain, can never run and is not reproduced.
    const float clampedX = -kLimitX > x ? -kLimitX : kLimitX < x ? kLimitX : x;
    store<float>(actor + kActorPointX, clampedX);
    store<float>(actor + kActorPointZ, z);

    call_game<void>(kRangePoint, actor, rangeX, rangeZ);
    const float dz = z - load<float>(rangeZ);
    const float dx = clampedX - load<float>(rangeX);
    const int16_t angle = static_cast<int16_t>(call_game<int32_t>(load<uint32_t>(ctx + kContextAngle), dx, dz));
    const uint32_t heading = static_cast<uint16_t>(angle);

    float ownWeight = kFarOwnWeight, offsetWeight = kFarOffsetWeight;
    const auto side_mode = [&]() {
        const int32_t playerSide = load<int8_t>(player + kPlayerSide);
        return load<int32_t>(kSideModes + 4 * static_cast<uint32_t>(playerSide));
    };
    if (load<uint8_t>(actor + kActorMode) == 2 && side_mode() == 2) {
        ownWeight = kNearOwnWeight;
        offsetWeight = kNearOffsetWeight;
    }
    const float ownX = load<float>(rangeX) * ownWeight;
    float targetX = offsetWeight * clampedX + ownX;
    const float ownZ = load<float>(rangeZ) * ownWeight;
    float targetZ = offsetWeight * z + ownZ;
    if (kInnerBand > std::fabs(targetX)) {
        const float halfX = load<float>(rangeX) * kHalf;
        targetX = kHalf * targetX + halfX;
        const float halfZ = load<float>(rangeZ) * kHalf;
        targetZ = kHalf * targetZ + halfZ;
    }
    call_game<void>(kSteerToPoint, actor, kSteerMode, heading, targetX, targetZ);
    store<uint32_t>(actor + kActorStarted, 1);
    call_game<void>(kSteerStep, actor);

    const int32_t latch = load<int8_t>(actor + kActorLatch);
    if (latch != 0) return latch;
    store<uint8_t>(load<uint32_t>(recordSlot) + kRecordFlag675, 1);
    return kResultLatchClear;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A21CC, ai_cover_offset_step, game::player::ai_cover_offset_step)
