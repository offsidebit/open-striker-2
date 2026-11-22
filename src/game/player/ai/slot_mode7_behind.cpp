// An AI slot handler of player_dispatch_action: switch the slot to mode 7 with a target just behind the slot's
// point, run the intercept step and, when the tracked object has changed, restart the slot in action slot 7.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kOffsetPointByAngle = 0x0C0A46E0;  // math_offset_point_by_angle(slot, &x, &z; x, z, distance)
constexpr uint32_t kSetTargetPos = 0x0C0C869C;        // player_set_target_pos(ai, mode, heading; x, z)
constexpr uint32_t kInterceptStep = 0x0C0A10E2;       // ai_intercept_step(slot)
constexpr uint32_t kSetActionSlot = 0x0C09CB96;       // player_set_action_slot(slot, action slot)

// Slot record.
constexpr uint32_t kSlotPlayer = 0, kSlotAi = 4;
constexpr uint32_t kSlotPhase = 9, kSlotStep = 10, kSlotMode = 11;  // u8
constexpr uint32_t kSlotState = 14;                   // u8
constexpr uint32_t kSlotCounterA = 17, kSlotCounterB = 18, kSlotStage = 19;  // u8
constexpr uint32_t kSlotLocked = 80;                  // s8: non-zero keeps the action slot
constexpr uint32_t kSlotTracked = 140;                // word: tracked object when the slot last changed
constexpr uint32_t kSlotFlag = 157;                   // u8
constexpr uint32_t kSlotPointX = 160, kSlotPointZ = 168;  // floats
constexpr uint8_t kModeBehind = 7;

// AI and player records.
constexpr uint32_t kAiHeading = 132;                  // word
constexpr uint32_t kAiTargetDistance = 544;           // float
constexpr uint32_t kAiHold = 741;                     // s8
constexpr uint32_t kAiLastMode = 964;                 // u8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kWorldTrackedObject = 14496;

constexpr float kBehind = -0x1.333332p-1f;            // game value -0.599999964 (0xBF199999)
constexpr float kMinSquaredLength = 0x1.ad7f28p-24f;  // game value 9.99999941e-08 (0x33D6BF94)
constexpr int32_t kTargetMode = 4;
constexpr int32_t kActionSlotBehind = 7;

}  // namespace

// ai_slot_set_mode7_target_behind @0C09F2AA
void slot_set_mode7_target_behind(uint32_t slot, ContextPointer context) {
    GuestFrame frame(28);   // four registers, pr and the target point at frame[0] / frame[4]
    const uint32_t mode = load<uint8_t>(slot + kSlotMode);
    const uint32_t player = load<uint32_t>(slot + kSlotPlayer);
    const uint32_t ai = load<uint32_t>(slot + kSlotAi);
    if (mode != 0 && mode != kModeBehind) {
        store<uint8_t>(slot + kSlotMode, kModeBehind);
        store<uint8_t>(slot + kSlotStep, 1);
        store<uint8_t>(slot + kSlotPhase, 1);
        store<uint8_t>(slot + kSlotFlag, 1);
        call_game(kOffsetPointByAngle, slot, frame[0], frame[4], load<float>(slot + kSlotPointX),
                  load<float>(slot + kSlotPointZ), kBehind);
        call_game(kSetTargetPos, ai, kTargetMode, load<uint32_t>(ai + kAiHeading), load<float>(frame[0]),
                  load<float>(frame[4]));
        const float dx = load<float>(player + kPlayerX) - load<float>(frame[0]);
        const float dz = load<float>(player + kPlayerZ) - load<float>(frame[4]);
        const float squared = dx * dx + dz * dz;
        store<float>(ai + kAiTargetDistance, kMinSquaredLength > squared ? 0.0f : std::sqrt(squared));
        store<uint8_t>(slot + kSlotState, 2);
    }

    call_game(kInterceptStep, slot);
    if (load<uint8_t>(slot + kSlotStage) == 1 && load<uint8_t>(slot + kSlotCounterB) >= 1 &&
        load<uint8_t>(slot + kSlotCounterA) >= 4) {
        store<uint8_t>(slot + kSlotStage, 2);
    }
    const uint32_t tracked = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldTrackedObject);
    if (load<uint32_t>(slot + kSlotTracked) != tracked && load<int8_t>(ai + kAiHold) == 0) {
        uint8_t phase = 0;
        if (load<int8_t>(slot + kSlotLocked) == 0) {
            call_game(kSetActionSlot, slot, kActionSlotBehind);
            phase = 1;
        }
        store<uint8_t>(slot + kSlotPhase, phase);
    }
    store<uint8_t>(ai + kAiLastMode, kModeBehind);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C09F2AA, ai_slot_set_mode7_target_behind, game::player::slot_set_mode7_target_behind)
