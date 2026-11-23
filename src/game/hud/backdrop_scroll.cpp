// Scrolling of the backdrop panels (sprite layer 4, set up by hud_place_scaled_panels) with the camera: the panels move
// sideways with the camera's heading and up and down with its pitch.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::hud {

// The camera record (context +0x1C) holds its position at +0/+4/+8 and the point it looks at at +24/+28/+32; the
// context's angle routine (word +0, math_atan2_fixed) turns offsets into binary angles. The layer's x is the reversed
// heading, shifted by half a turn and scaled by the panel scale (0C2855D0), wrapped to 0..767; its y is 0.08 per unit
// of reversed pitch (offset by -2304) added to the halfword +8 of the context's +0x20 record, clamped to 0..627 by its
// low 16 bits. gfx_set_slot_position (0C0EC1DC) places the layer.
void backdrop_follow_camera(ContextPointer context) {
    constexpr uint32_t kFrameBytes = 32;  // a register, fr15, fr14, fr13, the return address, MACL and two local words
    constexpr uint32_t kLocalHeading = 0, kLocalCamera = 4;
    constexpr uint32_t kCtxAngleRoutine = 0, kCtxCamera = 0x1C, kCtxBackdrop = 0x20;
    constexpr uint32_t kEyeX = 0, kEyeY = 4, kEyeZ = 8, kAtX = 24, kAtY = 28, kAtZ = 32;
    constexpr uint32_t kBackdropBaseY = 8;  // u16
    constexpr uint32_t kPanelScale = 0x0C2855D0;  // word
    constexpr uint32_t kHalfTurn = 32768;
    constexpr uint32_t kScaleShift = 11, kFractionBits = 16;
    constexpr uint32_t kRoundTowardZero = 65535;  // added before the shift when the product is negative
    constexpr int32_t kWrapWidth = 768;
    constexpr uint32_t kPitchOffset = 0xFFFFF700;  // -2304
    constexpr int16_t kMaxY = 627;
    constexpr uint32_t kBackdropLayer = 4;
    constexpr uint32_t kSetSlotPosition = 0x0C0EC1DC;  // gfx_set_slot_position(slot, x, y)
    constexpr float kEpsilon = 0x1.ad7f28p-24f;  // 1e-7: below it the square root is skipped
    constexpr float kPitchScale = 0x1.47ae14p-4f;  // 0.08
    uint32_t x;
    int32_t y;
    {
        const GuestFrame frame(kFrameBytes);
        auto angle_routine = [&] { return load<uint32_t>(context.address + kCtxAngleRoutine); };
        uint32_t camera = load<uint32_t>(context.address + kCtxCamera);
        const float headingDz = load<float>(camera + kAtZ) - load<float>(camera + kEyeZ);
        const float headingDx = load<float>(camera + kAtX) - load<float>(camera + kEyeX);
        const int32_t heading = static_cast<int16_t>(call_game<int32_t>(angle_routine(), headingDx, headingDz));
        store<int32_t>(frame[kLocalHeading], heading);

        const uint32_t pitchRoutine = angle_routine();  // read again after the first call
        camera = load<uint32_t>(context.address + kCtxCamera);
        const float dx = load<float>(camera + kAtX) - load<float>(camera + kEyeX);
        const float dz = load<float>(camera + kAtZ) - load<float>(camera + kEyeZ);
        const float sumSquares = dx * dx + dz * dz;
        const float distance = kEpsilon > sumSquares ? 0.0f : std::sqrt(sumSquares);
        camera = load<uint32_t>(context.address + kCtxCamera);
        store<uint32_t>(frame[kLocalCamera], camera);
        const float dy = load<float>(camera + kAtY) - load<float>(camera + kEyeY);
        const int32_t pitch = static_cast<int16_t>(call_game<int32_t>(pitchRoutine, dy, distance));

        // Reversed heading plus half a turn, times the scale, as a 16.16 value rounded toward zero.
        const uint32_t reversed = static_cast<uint32_t>(
            static_cast<int32_t>(static_cast<int16_t>(0u - load<uint32_t>(frame[kLocalHeading]))));
        uint32_t scaled = ((reversed + kHalfTurn) * load<uint32_t>(kPanelScale)) << kScaleShift;
        if (static_cast<int32_t>(scaled) < 0) scaled += kRoundTowardZero;
        const int16_t wholeX = static_cast<int16_t>(scaled >> kFractionBits);

        const int16_t pitchFromBase = static_cast<int16_t>(0u - static_cast<uint32_t>(pitch) + kPitchOffset);
        const uint32_t baseY = load<uint16_t>(load<uint32_t>(context.address + kCtxBackdrop) + kBackdropBaseY);
        const float yValue = kPitchScale * static_cast<float>(pitchFromBase) + static_cast<float>(baseY);
        y = static_cast<int32_t>(op_ftrc(yValue));
        x = static_cast<uint32_t>(game_mod(static_cast<uint16_t>(wholeX), kWrapWidth));
    }
    if (static_cast<int16_t>(y) < 0) y = 0;
    if (static_cast<int16_t>(y) >= kMaxY) y = kMaxY;
    tail_call_game<void>(kSetSlotPosition, kBackdropLayer, x, static_cast<uint32_t>(y));
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0EA0EC, backdrop_follow_camera, game::hud::backdrop_follow_camera)
