// Starting an animation on a player's animation record.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSetAnimFrame = 0x0C0DA85E;      // player_anim_set_frame(record) with the frame in fr4
constexpr uint32_t kLoadMeshHeader = 0x0C0A8720;    // model_load_mesh_header(record)
constexpr uint32_t kResetSlotTimer = 0x0C0AA7BC;    // player_reset_slot_timer(record)
constexpr uint32_t kResetAnimState = 0x0C0AA7EA;    // player_update_slot_flag_5e(record)

// Fields of the animation record.
constexpr uint32_t kAnimId = 0x44;            // u16
constexpr uint32_t kAnimLength = 0x46;        // u16: frame count of the current animation
constexpr uint32_t kAnimFlags = 0x18;         // word: animation flags
constexpr uint32_t kAnimRate = 0x4A8;         // float
constexpr uint32_t kAnimLengthA = 0x49C, kAnimLengthB = 0x4A4;  // floats: the frame count
constexpr uint32_t kAnimOffsetX = 0x4BC, kAnimOffsetZ = 0x4C0;  // floats: the animation's root offset
constexpr uint32_t kAnimBaseX = 0x488, kAnimBaseZ = 0x48C;      // floats: copied to kAnimStartX / kAnimStartZ
constexpr uint32_t kAnimStartX = 0x4B4, kAnimStartZ = 0x4B8;
constexpr uint32_t kAnimClearedA = 0x4AC, kAnimClearedB = 0x4B0;    // floats: cleared when an animation starts

constexpr uint32_t kCtxAnimTable = 0x38;      // match context word: table of animation descriptors, by id
constexpr uint32_t kDescOffsetX = 0x28, kDescOffsetZ = 0x2C;   // floats in a descriptor

}  // namespace

// Starts animation `anim` on `record` (0C0DA4E0) at `frame` with `rate`. Ids above 0x3A0 fall back to animation 0 at
// frame 1, rate 1 with the flags 0x50. The new flags keep the bits 0x60A0 of the old ones and add 0x1000; flag 0x10
// clears the words +0x74/+0x78, flag 0x40 the words +0x34/+0x38. The frame count, the root offset (mirrored in x by
// flag 2) and the start point are then refreshed. The original leaves the last field offset (0x4AC) in the result
// register; it is returned so that callers passing the result on see the same value.
int32_t player_anim_set_0c0da4e0(uint32_t record, int32_t anim, uint32_t flags, float frame, float rate,
                                 ContextPointer context) {
    constexpr int32_t kMaxAnim = 0x3A0;
    constexpr uint32_t kFallbackFlags = 0x50;
    constexpr uint32_t kKeptFlags = 0x60A0, kStartedFlag = 0x1000;
    constexpr uint32_t kFlagClear74 = 0x10, kFlagClear34 = 0x40, kFlagMirror = 2;
    constexpr uint32_t kWord74 = 0x74, kWord78 = 0x78, kWord34 = 0x34, kWord38 = 0x38;
    constexpr uint32_t kSavedBytes = 20;  // four saved registers and the return address

    if (anim > kMaxAnim) {
        rate = 1.0f;
        anim = 0;
        frame = 1.0f;
        flags = kFallbackFlags;
    }
    store<uint16_t>(record + kAnimId, static_cast<uint16_t>(anim));
    store<uint32_t>(record + kAnimFlags, flags | (load<uint32_t>(record + kAnimFlags) & kKeptFlags) | kStartedFlag);
    store<float>(record + kAnimRate, rate);
    {
        const GuestFrame guestFrame(kSavedBytes);
        call_game<void>(kSetAnimFrame, record, frame);
        if ((load<uint32_t>(record + kAnimFlags) & kFlagClear74) == kFlagClear74) {
            store<uint32_t>(record + kWord78, 0);
            store<uint32_t>(record + kWord74, 0);
        }
        if ((load<uint32_t>(record + kAnimFlags) & kFlagClear34) == kFlagClear34) {
            store<uint32_t>(record + kWord38, 0);
            store<uint32_t>(record + kWord34, 0);
        }
        call_game<void>(kLoadMeshHeader, record);
        call_game<void>(kResetSlotTimer, record);
        call_game<void>(kResetAnimState, record);
    }

    const float length = static_cast<float>(static_cast<int32_t>(load<uint16_t>(record + kAnimLength)));
    store<float>(record + kAnimLengthA, length);
    store<float>(record + kAnimLengthB, length);
    const uint32_t descriptor =
        load<uint32_t>(load<uint32_t>(context.address + kCtxAnimTable) + 4 * static_cast<uint32_t>(anim));
    float offsetX = load<float>(descriptor + kDescOffsetX);
    const float offsetZ = load<float>(descriptor + kDescOffsetZ);
    if ((flags & kFlagMirror) == kFlagMirror) offsetX = -offsetX;
    store<float>(record + kAnimOffsetX, offsetX);
    store<float>(record + kAnimOffsetZ, offsetZ);
    store<float>(record + kAnimStartX, load<float>(record + kAnimBaseX));
    store<float>(record + kAnimStartZ, load<float>(record + kAnimBaseZ));
    store<float>(record + kAnimClearedB, 0.0f);
    store<float>(record + kAnimClearedA, 0.0f);
    return static_cast<int32_t>(kAnimClearedA);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DA4E0, player_anim_set_0c0da4e0, game::player::player_anim_set_0c0da4e0)
