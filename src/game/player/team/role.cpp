// Pose tracking of an AI-controlled player: keeps the previous and current pose bytes of its record, looks the pose up
// on the map grid or clears it.
#include <initializer_list>

#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kClampAimOffset = 0x0C0674FC;     // ai_clamp_aim_offset(aim record) -> u8
constexpr uint32_t kMapCellLookupPair = 0x0C0E1684;  // map_cell_lookup_pair(angle, out byte, out word)
constexpr uint32_t kPoseFlagTable = 0x0C192EE4;      // 44-byte rows of flag words

bool kind_in(uint32_t kind, std::initializer_list<uint32_t> kinds) {
    for (const uint32_t k : kinds) {
        if (kind == k) return true;
    }
    return false;
}

}  // namespace

// Pose update of an AI record (`ai`; `modeArgument` is a signed byte). Fields of the record: +0x00 player record,
// +0x0C s8 team slot, +0x16 u8 gate, +0x17 u8 pose class, +0x34 anchor word, +0x40 s8 current pose, +0x42 s8 previous
// pose, +0x44/+0x45 s8 latched copies, +0x48 word counter of unchanged frames, +0x60 s16 relative angle, +0x65 s8
// flag, +0x22C s8 flag, +0x274 aim record.
// Order: latch the pose bytes, look the pose up on the map grid (or clear it, depending on the pose class and the
// match flags), clear it again when the aim clamp disagrees, then update the unchanged-frames counter.
void ai_update_pose(uint32_t ai, uint32_t modeArgument, ContextPointer context) {
    constexpr uint32_t kAiPlayer = 0x00, kAiTeamSlot = 0x0C, kAiGate = 0x16, kAiClass = 0x17;
    constexpr uint32_t kAiAnchor = 0x34, kAiPose = 0x40, kAiPrevPose = 0x42, kAiLatchA = 0x44, kAiLatchB = 0x45;
    constexpr uint32_t kAiStable = 0x48, kAiAngle = 0x60, kAiFlag65 = 0x65, kAiBlocked = 0x22C;
    constexpr uint32_t kAiAimRecord = 628;
    constexpr uint32_t kPlayerFlags = 24, kPlayerWord44 = 44, kPlayerSlot = 68;
    constexpr uint32_t kObjectKind = 16;
    constexpr uint32_t kCtxPlayerFlags = 0x40, kCtxTeamTable = 92;
    constexpr uint32_t kTableStride = 44;
    constexpr uint32_t kRowsAny[] = {0, 4, 12};  // rows tested first, in this order: any hit keeps the lookup
    constexpr uint32_t kRowLast = 8;             // the row tested last: no hit here clears the pose
    constexpr uint32_t kAnchorBias = 0xFFFF8000u;  // -32768
    constexpr uint32_t kFlagBit = 10;
    constexpr uint32_t kFrameBytes = 24;  // three saved registers, return address, product register and one local

    const SavedMacl savedMacl;
    const int32_t mode = static_cast<int8_t>(modeArgument);
    const GuestFrame frame(kFrameBytes);
    store<uint8_t>(frame[0], static_cast<uint8_t>(mode));
    const MatchContext ctx(context);

    const uint32_t player = load<uint32_t>(ai + kAiPlayer);
    const int32_t slot = load<int16_t>(player + kPlayerSlot);
    const uint32_t object = load<uint32_t>(ctx.object_array() + 4 * static_cast<uint32_t>(slot));
    const uint32_t objectKind = load<uint8_t>(object + kObjectKind);

    // The angle handed to the lookup (a 16-bit value): the anchor shifted by half a turn for the object kinds 9..18,
    // else the relative angle minus the player's own word.
    uint32_t angle;
    if (kind_in(objectKind, {17, 18, 9, 10, 11, 12, 13, 14, 15, 16})) {
        angle = load<uint32_t>(ai + kAiAnchor) + kAnchorBias;
    } else {
        angle = static_cast<uint32_t>(load<int16_t>(ai + kAiAngle)) - load<uint32_t>(player + kPlayerWord44);
    }
    angle = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(angle)));

    if (load<int8_t>(ai + kAiPrevPose) != load<int8_t>(ai + kAiPose)) {
        store<uint8_t>(ai + kAiLatchA, load<uint8_t>(ai + kAiPrevPose));
    }
    if (((load<uint32_t>(player + kPlayerFlags) >> kFlagBit) & 1) == 1) {
        store<uint8_t>(ai + kAiLatchB, 0);
    } else {
        store<uint8_t>(ai + kAiLatchB, load<uint8_t>(ai + kAiLatchA));
    }
    store<uint8_t>(ai + kAiPrevPose, load<uint8_t>(ai + kAiPose));

    // true: look the pose up on the map grid; false: clear it.
    const uint32_t poseClass = load<uint8_t>(ai + kAiClass);
    const bool lookup = [&]() {
        const bool blocked = load<int8_t>(ai + kAiBlocked) != 0;
        if (poseClass == 1) {
            const uint32_t teamSlot = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(ai + kAiTeamSlot)));
            const uint32_t teamEntry = load<uint32_t>(context.address + kCtxTeamTable + 4 * teamSlot);
            if (!blocked && load<uint8_t>(ai + kAiGate) == 1) return true;
            const uint32_t flags = load<uint32_t>(context.address + kCtxPlayerFlags);
            for (const uint32_t row : kRowsAny) {
                const uint32_t entry = load<uint32_t>(teamEntry);
                if ((load<uint32_t>(kPoseFlagTable + row + entry * kTableStride) & flags) != 0) return true;
            }
            const uint32_t entry = load<uint32_t>(teamEntry);
            return (load<uint32_t>(kPoseFlagTable + kRowLast + entry * kTableStride) & flags) != 0;
        }
        if (poseClass == 2 || poseClass == 3) {
            if (load<int8_t>(ai + kAiFlag65) == 1) return true;
            if (blocked) return false;
            return load<uint8_t>(ai + kAiGate) == 1;
        }
        return !blocked;
    }();

    if (lookup) {
        call_game<void>(kMapCellLookupPair, angle, ai + kAiPose, ai + 84);
    } else {
        store<uint8_t>(ai + kAiPose, 0);
        store<uint32_t>(ai + 84, 0);
    }

    // For the object kinds 17, 9, 11, 13, 15 the aim clamp may veto the pose again.
    if (kind_in(load<uint8_t>(object + kObjectKind), {17, 9, 11, 13, 15})) {
        const int32_t pose = load<int8_t>(ai + kAiPose);
        const uint32_t clamp = call_game<uint32_t>(kClampAimOffset, ai + kAiAimRecord) & 0xFF;
        const bool veto = (clamp == 2 && (pose == 8 || pose == 7 || pose == 6)) ||
                          (clamp == 3 && (pose == 2 || pose == 3 || pose == 4)) || clamp == 0;
        if (veto) {
            store<uint8_t>(ai + kAiPose, 0);
            store<uint32_t>(ai + 84, 0);
        }
    }

    const int32_t latchedMode = load<int8_t>(frame[0]);
    if (latchedMode == 0) {
        if (load<int8_t>(ai + kAiPose) != load<int8_t>(ai + kAiPrevPose)) {
            store<uint32_t>(ai + kAiStable, 0);
        } else {
            store<uint32_t>(ai + kAiStable, load<uint32_t>(ai + kAiStable) + 1);
        }
    } else if (latchedMode == 1) {
        if (load<int8_t>(ai + kAiPose) != load<int8_t>(ai + kAiPrevPose)) store<uint32_t>(ai + kAiStable, 0);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E6B64, ai_update_pose, game::player::ai_update_pose)
