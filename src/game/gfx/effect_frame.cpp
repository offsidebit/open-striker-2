// The per-frame step and draw of the stadium effects.
//
// The step walks the effect table at 0C2E6404 (pointers, last entry first) and moves each effect either with the
// ball and the world's second tracked object, or - while a match-record option bit 0x20 is set - towards a point 12
// units from the camera along its view direction. The draw pass draws the animated slots of the stadium sections
// in view and, in scene 1, a band of the static effect table at 0C12F1D4.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

// Step.
constexpr uint32_t kEffectTable = 0x0C2E6404;  // pointers to effect records
constexpr uint32_t kFollowCount = 48, kTrackedCount = 12, kPointCount = 24;
constexpr uint32_t kFollowBallObject = 0x0C090F90;  // (effect, ball x, y, z, object x, z)
constexpr uint32_t kTrackPoint = 0x0C091464;        // (effect, x, z): while kAlternateMode is set
constexpr uint32_t kFollowPoint = 0x0C0912EC;       // (effect, x, z)
constexpr uint32_t kEffectMode = 0x0C2E6506;        // u8: low two bits zero switch the step off
constexpr uint32_t kAlternateMode = 0x0C2855CC;     // word
constexpr uint32_t kPointOption = 0x20;             // in the match record's option words +64 / +100

constexpr uint32_t kContextWorld = 4, kContextMatch = 12, kContextCamera = 28, kContextState = 52;
constexpr uint32_t kWorldBall = 14488, kWorldObject = 14492;   // words: the ball and a second tracked object
constexpr uint32_t kObjectX = 8, kObjectY = 12, kObjectZ = 16; // floats
constexpr uint32_t kMatchOptionsA = 64, kMatchOptionsB = 100;
constexpr uint32_t kStateScene = 4, kStateSubScene = 16;       // s16 each
constexpr int16_t kSceneNoEffects = 6, kSubSceneNoEffects = 25;
constexpr int16_t kSubSceneNoTracking = 16, kSubSceneNoTracking2 = 17;

// Camera record: eye at +0 / +8, target at +24 / +32 (x / z).
constexpr uint32_t kEyeX = 0, kEyeZ = 8, kTargetX = 24, kTargetZ = 32;
constexpr float kPointDistance = 12.0f;
constexpr float kMinDirectionSquared = 0x1.47ae14p-7f;  // game value 0.00999999978 (0x3C23D70A)
constexpr float kMinSquaredLength = 0x1.ad7f28p-24f;    // game value 9.99999941e-08 (0x33D6BF94)

// Draw.
constexpr uint32_t kYawPitch = 0x0C07A384;       // math_pos_delta_yaw_pitch(positions, &yaw, &pitch, &third)
constexpr uint32_t kDrawAnimatedSlot = 0x0C092E9C;  // effect_slot_draw_animated(slot, index)
constexpr uint32_t kDrawStaticEffect = 0x0C092914;  // (index, section, x, y, z)
constexpr uint32_t kFrameStep = 0x0C29E120;      // s32: frame step in 1/256 frames
constexpr uint32_t kFrameRemainder = 0x0C29E12C; // s32
constexpr uint32_t kSlowFrame = 0x0C2E45E2;      // u8: 1 when this frame completes a whole frame
constexpr uint32_t kFrameByte = 0x0C2E45E1;      // u8: advanced by the frame step
constexpr uint32_t kSlotCount = 0x0C2E45E8;      // s32
constexpr uint32_t kSlotRecords = 0x0C2E45EC;    // word: 16-byte records; u8 +12 is the slot's section
constexpr uint32_t kSlotPointers = 0x0C2E4428;   // word per slot
constexpr uint32_t kSectionInView = 0x0C2E4508;  // u32 per section: 1 in view
constexpr uint32_t kSlotSection = 12;
constexpr uint32_t kStaticEffects = 0x0C12F1D4;  // 16-byte records: x, y, z floats, s8 section at +12
constexpr int32_t kLastStaticEffect = 209;
constexpr uint32_t kDisplayClock = 0x0C29E19E;   // u16
constexpr uint32_t kStaticEffectsFrom = 930;
constexpr int16_t kSceneStaticEffects = 1;
constexpr int32_t kWholeFrame = 256;
constexpr uint32_t kRecordSize = 16;

int16_t state_halfword(ContextPointer context, uint32_t offset) {
    return load<int16_t>(load<uint32_t>(context.address + kContextState) + offset);
}

// Calls `step(effect, x, z)` for the last `count` table entries, last first.
void step_towards(uint32_t step, uint32_t count, float x, float z) {
    for (uint32_t entry = kEffectTable + 4 * (count - 1); entry >= kEffectTable; entry -= 4) {
        call_game(step, load<uint32_t>(entry), x, z);
    }
}

}  // namespace

// effect_table_frame_step @0C091AEC
void effect_table_frame_step(ContextPointer context) {
    GuestFrame frame(36);   // five registers, two floats, pr and the match record kept at frame[0]
    if (state_halfword(context, kStateScene) == kSceneNoEffects) return;
    if (state_halfword(context, kStateSubScene) == kSubSceneNoEffects) return;
    if ((load<uint8_t>(kEffectMode) & 3) == 0) return;

    const uint32_t match = load<uint32_t>(context.address + kContextMatch);
    store<uint32_t>(frame[0], match);
    const uint32_t options = load<uint32_t>(match + kMatchOptionsB) | load<uint32_t>(match + kMatchOptionsA);
    if ((options & kPointOption) != kPointOption) {
        for (uint32_t entry = kEffectTable + 4 * (kFollowCount - 1); entry >= kEffectTable; entry -= 4) {
            const uint32_t world = load<uint32_t>(context.address + kContextWorld);
            const uint32_t object = load<uint32_t>(world + kWorldObject);
            const uint32_t ball = load<uint32_t>(world + kWorldBall);
            call_game(kFollowBallObject, load<uint32_t>(entry), load<float>(ball + kObjectX),
                      load<float>(ball + kObjectY), load<float>(ball + kObjectZ), load<float>(object + kObjectX),
                      load<float>(object + kObjectZ));
        }
        return;
    }

    // A point kPointDistance along the camera's view direction (or kPointDistance times a very short one).
    const uint32_t camera = load<uint32_t>(context.address + kContextCamera);
    const float dx = load<float>(camera + kTargetX) - load<float>(camera + kEyeX);
    const float dz = load<float>(camera + kTargetZ) - load<float>(camera + kEyeZ);
    const float squared = dx * dx + dz * dz;
    float scale = kPointDistance;
    if (!(kMinDirectionSquared > squared)) {
        const float inverseLength = kMinSquaredLength > squared ? 0.0f : 1.0f / std::sqrt(squared);   // fsrra
        scale = inverseLength * kPointDistance;
    }
    const uint32_t eye = load<uint32_t>(context.address + kContextCamera);
    const float pointX = scale * dx + load<float>(eye + kEyeX);
    const float pointZ = scale * dz + load<float>(eye + kEyeZ);

    if (load<uint32_t>(kAlternateMode) != 0) {
        const int16_t subScene = state_halfword(context, kStateSubScene);
        if (subScene == kSubSceneNoTracking || subScene == kSubSceneNoTracking2) return;
        step_towards(kTrackPoint, kTrackedCount, pointX, pointZ);
    } else {
        step_towards(kFollowPoint, kPointCount, pointX, pointZ);
    }
}

// effect_frame_draw_all @0C0929E4
void effect_frame_draw_all(ContextPointer context) {
    GuestFrame frame(32);   // four registers, pr and three result words of the camera angles
    call_game(kYawPitch, load<uint32_t>(context.address + kContextCamera), frame[0], frame[4], frame[8]);

    uint8_t slowFrame = 0;
    if (load<int32_t>(kFrameStep) != 0 && load<int32_t>(kFrameStep) + load<int32_t>(kFrameRemainder) >= kWholeFrame) {
        slowFrame = 1;
    }
    store<uint8_t>(kSlowFrame, slowFrame);
    store<uint8_t>(kFrameByte, static_cast<uint8_t>(load<uint8_t>(kFrameByte) + load<int32_t>(kFrameStep)));

    for (int32_t slot = load<int32_t>(kSlotCount) - 1; slot >= 0; --slot) {
        const uint32_t record = load<uint32_t>(kSlotRecords) + kRecordSize * slot;
        const uint32_t section = load<uint8_t>(record + kSlotSection);
        if (load<int32_t>(kSectionInView + 4 * section) == 1) {
            call_game(kDrawAnimatedSlot, load<uint32_t>(kSlotPointers + 4 * slot), slot);
        }
    }

    if (state_halfword(context, kStateScene) != kSceneStaticEffects) return;
    // The clock is read twice; the band is drawn only when the first read is at least 930 and the second is not.
    if (load<uint16_t>(kDisplayClock) < kStaticEffectsFrom) return;
    if (load<uint16_t>(kDisplayClock) >= kStaticEffectsFrom) return;
    for (int32_t index = kLastStaticEffect; index >= 0; index -= 2) {
        const uint32_t effect = kStaticEffects + kRecordSize * index;
        call_game(kDrawStaticEffect, index, static_cast<int32_t>(load<int8_t>(effect + kSlotSection)),
                  load<float>(effect), load<float>(effect + 4), load<float>(effect + 8));
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C091AEC, effect_table_frame_step, game::gfx::effect_table_frame_step)
VS2_GAME_FUNCTION(0x0C0929E4, effect_frame_draw_all, game::gfx::effect_frame_draw_all)
