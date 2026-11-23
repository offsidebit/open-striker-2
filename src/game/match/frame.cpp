// The match's per-frame entry points on the match controller (the context
// pointer): the view/colour set-up around the phase handler and the frame
// counter (match_state_dispatch), and the stadium objects' update.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kViewSettings = 0x24;    // context word: the view settings record
constexpr uint32_t kStatePhase = 0x04;      // s16 of the match state
constexpr uint32_t kStateFrames = 0x2C;     // word of the match state: frames counted while not paused

// The game's float -> unsigned conversion: values from 2^31 up are brought
// into the signed range by subtracting 2^32 before truncating.
uint32_t float_to_unsigned(float value) {
    constexpr float kTwoPow31 = 2147483648.0f;
    if (!(kTwoPow31 > value)) value -= kTwoPow31 + kTwoPow31;
    return op_ftrc(value);
}

}  // namespace

// match_update_stadium_objects: while the match runs (not paused through 0C2D82B0, the scene
// switch 0C2DCEBC not 1, the state's word at +0x4C set) and a stadium mode
// record is present (+0x20), runs player_step_feet_and_particles when the context's word at
// +0x6C is set, then stadium_object_update on the first n objects of the table at
// 0C2E42A8 - n depends on the stadium mode: 42, 72, 60, 48 for modes 0..3,
// three times the byte of the table at 0C17AA7E for the others. Then copies
// the byte at 0C2E4718 to 0C2E4719 (also when no mode record is present).
void update_stadium_objects(ContextPointer context) {
    constexpr uint32_t kPauseWord = 0x0C2D82B0;      // s16
    constexpr uint32_t kSceneSwitch = 0x0C2DCEBC;    // word: 1 ends the match scene (match_end_to_scene)
    constexpr uint32_t kStateRunning = 0x4C;         // word of the match state
    constexpr uint32_t kModePointer = 0x20;          // context word: points at the stadium mode byte
    constexpr uint32_t kBallFlag = 0x6C;             // context word
    constexpr uint32_t kBallTick = 0x0C0959B8;       // player_step_feet_and_particles(context)
    constexpr uint32_t kObjectUpdate = 0x0C091D94;   // stadium_object_update(context, object)
    constexpr uint32_t kObjects = 0x0C2E42A8;        // table of object pointers
    constexpr uint32_t kGroupCounts = 0x0C17AA7E;    // s8 per mode from 4: number of groups of three
    constexpr uint32_t kFlagSource = 0x0C2E4718, kFlagCopy = 0x0C2E4719;
    constexpr int32_t kGroupSize = 3;

    if (load<int16_t>(kPauseWord) != 0) return;
    if (load<int32_t>(kSceneSwitch) == 1) return;
    if (load<uint32_t>(MatchContext(context).match_state() + kStateRunning) == 0) return;

    if (load<uint32_t>(context.address + kModePointer) != 0) {
        GuestFrame frame(32);   // six saved registers, pr and the loop counter
        if (load<uint32_t>(context.address + kBallFlag) != 0) call_game(kBallTick, context);
        const uint8_t mode = load<uint8_t>(load<uint32_t>(context.address + kModePointer));
        int32_t count;
        switch (mode) {
            case 1: count = 72; break;
            case 3: count = 48; break;
            case 0: count = 42; break;
            case 2: count = 60; break;
            default: count = kGroupSize * load<int8_t>(kGroupCounts + mode - 4); break;
        }
        for (int32_t i = 0; i < count; ++i) {
            call_game(kObjectUpdate, context, load<uint32_t>(kObjects + 4 * static_cast<uint32_t>(i)));
        }
    }
    store<int8_t>(kFlagCopy, load<int8_t>(kFlagSource));
}

// match_state_dispatch @0C0A4C50: one match frame on the controller. The engine word is set to -1, the view
// offsets come from the view settings (u16 at +6 and +8, u8 at +1; cam_set_view_offsets also reads the caller's
// fr4, left alone here as in the original), the colour is reset to white and flushed, match_state_dispatch_hook_noop runs
// outside phase 4 and then the handler of the phase (table 0C135124). While not paused the state's frame counter
// (+0x2C) counts, clamped back to 0 when it overflows; the random seed and the voice cues are stepped, the colour is
// set from the fade tracks 1..3 (0C2E1F84 +28/+36/+44) plus the view's +12/+16/+20, the scale pair from the view's
// +72 and +80 plus fade track 0, and the dirty state is flushed again (a tail call). The original keeps 1.0 in fr15
// across these calls (callee-saved, restored on exit); it is mirrored so the phase handlers see the same value.
void state_dispatch(ContextPointer context) {
    constexpr uint32_t kSetEngineWord = 0x0C1230E0;   // asset_wait_mode_set(value)
    constexpr uint32_t kSetViewOffsets = 0x0C0DE00A;  // cam_set_view_offsets(x, y, flags) (+ fr4)
    constexpr uint32_t kSetColourRgb = 0x0C114A92;    // gfx_set_color_rgb01(r, g, b)
    constexpr uint32_t kFlushDirtyState = 0x0C114502; // gfx_flush_dirty_state()
    constexpr uint32_t kNoop = 0x0C07F8E8;            // match_state_dispatch_hook_noop()
    constexpr uint32_t kPhaseHandlers = 0x0C135124;   // code address per phase
    constexpr uint32_t kSeedStep = 0x0C10A91C;        // rand_reseed_object()
    constexpr uint32_t kVoiceCueTick = 0x0C115F24;    // voice_cue_tick()
    constexpr uint32_t kSetColourU8 = 0x0C114DA6;     // gfx_set_color_u8x3(r, g, b)
    constexpr uint32_t kSetScalePair = 0x0C114E4E;    // gfx_set_scale_pair(a, b)
    constexpr uint32_t kPauseWord = 0x0C2D82B0;       // s16, non-zero while paused
    constexpr uint32_t kFade = 0x0C2E1F84;            // fade state (engine/screen_fade.cpp): track k at +20 + 8k
    constexpr uint32_t kViewOffsetX = 6, kViewOffsetY = 8, kViewFlags = 1;
    constexpr uint32_t kViewRed = 12, kViewGreen = 16, kViewBlue = 20;
    constexpr uint32_t kViewScaleA = 72, kViewScaleB = 80;
    constexpr int16_t kPhaseWithoutNoop = 4;
    constexpr float kWhite = 1.0f;
    const MatchContext match(context);
    {
        GuestFrame frame(20);    // two saved registers, fr15, pr and a local word
        const uint32_t savedFr15 = g_cpu.fr.u[15];
        call_game(kSetEngineWord, static_cast<uint32_t>(-1));
        const uint32_t view = load<uint32_t>(context.address + kViewSettings);
        const uint32_t flags = load<uint8_t>(view + kViewFlags);
        const uint32_t y = load<uint16_t>(view + kViewOffsetY);
        call_game(kSetViewOffsets, static_cast<uint32_t>(load<uint16_t>(view + kViewOffsetX)), y, flags);
        g_cpu.fr.f[15] = kWhite;    // set here in the original, after the view offsets
        call_game(kSetColourRgb, kWhite, kWhite, kWhite);
        call_game(kFlushDirtyState);
        if (load<int16_t>(match.match_state() + kStatePhase) != kPhaseWithoutNoop) call_game(kNoop);
        const int32_t phase = load<int16_t>(match.match_state() + kStatePhase);
        call_game(load<uint32_t>(kPhaseHandlers + 4 * static_cast<uint32_t>(phase)));
        if (load<int16_t>(kPauseWord) == 0) {
            const uint32_t frames = match.match_state() + kStateFrames;
            store<int32_t>(frames, static_cast<int32_t>(load<uint32_t>(frames) + 1));
            if (load<int32_t>(match.match_state() + kStateFrames) < 0) {
                store<int32_t>(match.match_state() + kStateFrames, 0);
            }
        }
        call_game(kSeedStep);
        call_game(kVoiceCueTick);
        const uint32_t settings = load<uint32_t>(context.address + kViewSettings);
        const uint32_t blue = float_to_unsigned(load<float>(kFade + 44)) + load<uint32_t>(settings + kViewBlue);
        const uint32_t green = float_to_unsigned(load<float>(kFade + 36)) + load<uint32_t>(settings + kViewGreen);
        const uint32_t red = float_to_unsigned(load<float>(kFade + 28)) + load<uint32_t>(settings + kViewRed);
        call_game(kSetColourU8, red, green, blue);
        const uint32_t scaled = load<uint32_t>(context.address + kViewSettings);
        store<uint32_t>(frame[0], scaled);
        const float track0 = load<float>(kFade + 20);
        call_game(kSetScalePair, load<float>(scaled + kViewScaleA), load<float>(scaled + kViewScaleB) + track0);
        g_cpu.fr.u[15] = savedFr15;
    }
    tail_call_game(kFlushDirtyState);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0A4C50, match_state_dispatch, game::match::state_dispatch)
VS2_GAME_FUNCTION(0x0C0BE244, match_update_stadium_objects, game::match::update_stadium_objects)
