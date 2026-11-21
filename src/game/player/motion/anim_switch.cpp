// Switching a player's animation without a jump in position. When the requested end frame lies within one step ahead
// of the current frame, the root positions of the old animation at the end frame and of the new animation at its
// start and blended frames are evaluated into the match context's probe record (its root at +128/+136), and the
// differences are stored on the player (+0x4AC/+0x4B0 for the new animation's drift, +0x4B4/+0x4B8 for the old
// animation's offset turned by the heading). Otherwise the animation simply restarts.
#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kAnimSet = 0x0C0DA4E0;        // player_anim_set_0c0da4e0(record, anim, flags, frame, rate)
constexpr uint32_t kSetFrame = 0x0C0DA85E;       // player_anim_set_frame(record, frame)
constexpr uint32_t kClampedFixed = 0x0C0A878C;   // player_clamped_fixed_value(record) -> value
constexpr uint32_t kEvaluatePose = 0x0C0A8876;   // anim_evaluate_pose(record, value, rootOut, 2)
constexpr uint32_t kEvaluateMode = 2;

constexpr uint32_t kCtxProbe = 296;              // context word: the probe animation record

// Animation record fields.
constexpr uint32_t kFlags = 24;                  // word; bit 2 mirrors x
constexpr uint32_t kMirrorFlag = 2;
constexpr uint32_t kHeading = 48;                // word: binary angle
constexpr uint32_t kRootX = 128, kRootZ = 136;   // floats: root position (in the probe: the evaluated one)
constexpr uint32_t kLength = 1180;               // float: frame count
constexpr uint32_t kFrame = 1184;                // float: current frame
constexpr uint32_t kRate = 1192;                 // float: frames per step
constexpr uint32_t kDriftX = 1196, kDriftZ = 1200;
constexpr uint32_t kOffsetX = 1204, kOffsetZ = 1208;

}  // namespace

// Starts `anim` (with `flags`) at `frame` and `rate`, keeping the position continuous towards `target`, the frame of
// the current animation the switch happens at (clamped to 1..length).
void player_anim_switch(uint32_t record, uint32_t anim, uint32_t flags, float frame, float rate, float target,
                        ContextPointer context) {
    constexpr uint32_t kFrameBytes = 56;  // four registers, fr12..fr15, pr and five local words
    constexpr uint32_t kLocalSin = 0, kLocalCos = 4, kLocalAnim = 8, kLocalFlags = 12, kLocalBlend = 16;
    const GuestFrame guestFrame(kFrameBytes);
    store<uint32_t>(guestFrame[kLocalAnim], anim);
    store<uint32_t>(guestFrame[kLocalFlags], flags);
    const uint32_t probe = load<uint32_t>(context.address + kCtxProbe);
    const float current = load<float>(record + kFrame);
    const float step = load<float>(record + kRate);
    float end = target;
    if (1.0f > end) end = 1.0f;
    if (end > load<float>(record + kLength)) end = load<float>(record + kLength);

    const auto restart = [&]() {
        call_game<void>(kAnimSet, record, load<uint32_t>(guestFrame[kLocalAnim]),
                        load<uint32_t>(guestFrame[kLocalFlags]), frame, rate);
    };
    if (current > end || end > current + step || step == 0.0f) return restart();

    const float steps = (end - current) / step;
    store<float>(guestFrame[kLocalBlend], rate * (1.0f - steps) + frame);
    const uint32_t rootOut = probe + kRootX;
    const auto evaluate_root = [&]() {
        uint32_t value;
        {
            // The original keeps the output pointer pushed across this call.
            const PushedWords saved{rootOut};
            value = call_game<uint32_t>(kClampedFixed, record);
        }
        call_game<void>(kEvaluatePose, record, value, rootOut, kEvaluateMode);
    };
    const auto mirrored = [record]() { return (load<uint32_t>(record + kFlags) & kMirrorFlag) == kMirrorFlag; };

    // Where the old animation's root would be at the end frame, relative to the record's root.
    call_game<void>(kSetFrame, record, end);
    evaluate_root();
    float oldRootX = load<float>(probe + kRootX);
    if (mirrored()) oldRootX = -oldRootX;
    const float dx = oldRootX - load<float>(record + kRootX);
    const float dz = load<float>(probe + kRootZ) - load<float>(record + kRootZ);

    // The new animation's root at its start frame and at the blended frame.
    restart();
    evaluate_root();
    const float startZ = load<float>(probe + kRootZ);
    const float startX = load<float>(probe + kRootX);
    call_game<void>(kSetFrame, record, load<float>(guestFrame[kLocalBlend]));
    evaluate_root();
    float driftX = load<float>(probe + kRootX) - startX;
    const float driftZ = load<float>(probe + kRootZ) - startZ;
    if (mirrored()) driftX = -driftX;

    const math::SineCosine turn = math::fsca_sin_cos(load<uint32_t>(record + kHeading));
    store<float>(guestFrame[kLocalSin], turn.sin);
    store<float>(guestFrame[kLocalCos], turn.cos);
    store<float>(record + kOffsetX, turn.cos * dx + dz * turn.sin);
    store<float>(record + kOffsetZ, dz * turn.cos - dx * turn.sin);
    store<float>(record + kDriftX, driftX);
    store<float>(record + kDriftZ, driftZ);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DA5A6, player_anim_switch, game::player::player_anim_switch)
