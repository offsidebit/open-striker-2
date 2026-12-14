// A scripted camera path driven by the display clock (0C29E19E): the camera record's position (+0..+8) and look-at
// point (+24..+32) are moved through fixed key views, blending linearly between them over a number of frames, with
// the camera's view saved when a blend starts. Outside the scripted windows a short eased swing towards key 0 or 3
// and back runs on the camera's own timer (+236). Called once a frame by the replay camera director.
//
// Key views (0C193214): eight pairs of vectors 24 bytes apart, the position first and the look-at point 12 bytes
// later. The timetable, in display-clock frames:
//      566..620   blend from the saved view to key 1 (56 steps)
//      621..770   hold key 1
//      771..800   blend key 1 -> key 2 (29 steps, the original's divisor)
//      801..1016  hold key 2
//     1370..1401  blend from the saved view to key 4, or key 7 with context flag 0x400 or 0x04000000 (31 steps)
//     1552..1595  blend from the saved view to key 5 (43 steps)
//     1596..1627  blend key 5 -> key 6 (32 steps)
//    1628..11852  hold key 6; before frame 1827 a freeze of 4 frames is requested once
// The hold byte (+232) is set to 1 in the windows above except 1552..1627, which leave it alone, and cleared
// otherwise.
#include <cstdint>

#include "abi.h"
#include "camera/replay_state.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/fsca.h"
#include "sh4ctx.h"

namespace vs2::game::camera {
namespace {

constexpr uint32_t kDisplayClock = 0x0C29E19E;   // u16
constexpr uint32_t kKeyViews = 0x0C193214;       // 8 x (position, look-at), 3 floats each
constexpr uint32_t kSlowMotion = 0x0C29E140;     // s32: > 0 a freeze counting down
constexpr int32_t kFreezeFrames = 4;

constexpr uint32_t kViewBytes = 12;              // one vector
constexpr uint32_t kKeyBytes = 24;               // a key: position then look-at

// Camera record.
constexpr uint32_t kCameraPosition = 0, kCameraLookAt = 24;
constexpr uint32_t kCameraHold = 232;            // u8
constexpr uint32_t kCameraSwingTimer = 236;      // float: frames into the swing; reset to -1

// Match context: three words pointing to flag words set from the clock, and a word of mode flags.
constexpr uint32_t kCtxFlagLate = 260, kCtxFlagA = 244, kCtxFlagB = 256;
constexpr uint32_t kCtxModeFlags = 60;
constexpr uint32_t kAlternateKeyFlagA = 0x400, kAlternateKeyFlagB = 0x04000000;  // either one selects key 7

// Swing: 20 frames easing in (sine of a quarter turn), a pause until frame 130, 20 frames easing out; the timer
// wraps to 0 after 150.
constexpr float kSwingEase = 20.0f, kSwingReturn = 130.0f, kSwingEnd = 150.0f;
constexpr float kQuarterTurn = 16384.0f;

uint32_t key_position(int32_t key) { return kKeyViews + kKeyBytes * static_cast<uint32_t>(key); }
uint32_t key_look_at(int32_t key) { return key_position(key) + kViewBytes; }

// A view: position and look-at.
struct View {
    float position[3], lookAt[3];
};

View key_view(int32_t key) {
    View view;
    for (int i = 0; i < 3; ++i) {
        view.position[i] = load<float>(key_position(key) + 4 * static_cast<uint32_t>(i));
        view.lookAt[i] = load<float>(key_look_at(key) + 4 * static_cast<uint32_t>(i));
    }
    return view;
}

// The view a blend starts from (0C2854A8 / 0C2854B4).
View saved_view(const SavedViewBlock& saved) {
    View view;
    for (int i = 0; i < 3; ++i) {
        view.position[i] = saved.position.get(i);
        view.lookAt[i] = saved.lookAt.get(i);
    }
    return view;
}

// The camera's view becomes the given one (word copies, as fmov.s moves bits).
void set_view(uint32_t camera, uint32_t position, uint32_t lookAt) {
    for (uint32_t i = 0; i < kViewBytes; i += 4) {
        store<uint32_t>(camera + kCameraPosition + i, load<uint32_t>(position + i));
        store<uint32_t>(camera + kCameraLookAt + i, load<uint32_t>(lookAt + i));
    }
}

// The camera's view becomes from + t * (to - from), component by component.
void blend_view(uint32_t camera, const View& from, const View& to, float t) {
    for (int i = 0; i < 3; ++i) {
        const uint32_t offset = 4 * static_cast<uint32_t>(i);
        const float position = from.position[i];
        store<float>(camera + kCameraPosition + offset, t * (to.position[i] - position) + position);
        const float lookAt = from.lookAt[i];
        store<float>(camera + kCameraLookAt + offset, t * (to.lookAt[i] - lookAt) + lookAt);
    }
}

// Remembers the camera's current view as the start of a blend (word copies, as the original's struct copy).
void save_view(SavedViewBlock& saved, uint32_t camera) {
    for (int i = 0; i < 3; ++i) {
        saved.position.set(i, load<float>(camera + kCameraPosition + 4 * static_cast<uint32_t>(i)));
        saved.lookAt.set(i, load<float>(camera + kCameraLookAt + 4 * static_cast<uint32_t>(i)));
    }
}

float blend_fraction(int32_t frame, int32_t start, float steps) { return static_cast<float>(frame - start) / steps; }

// The eased swing towards key `key` and back; with the timer at or below 0 (just reset) the view is saved instead.
// Then the timer advances.
void swing(SavedViewBlock& saved, uint32_t camera, int32_t key) {
    const uint32_t timerAt = camera + kCameraSwingTimer;
    if (load<float>(timerAt) > 0.0f) {
        if (!(load<float>(timerAt) > kSwingEase)) {
            const uint32_t angle = op_ftrc(load<float>(timerAt) / kSwingEase * kQuarterTurn);
            const float t = math::fsca_sin_cos(angle).sin;
            blend_view(camera, saved_view(saved), key_view(key), t);
        } else if (!(kSwingReturn > load<float>(timerAt))) {
            const uint32_t angle = op_ftrc((load<float>(timerAt) + -kSwingReturn) / kSwingEase * kQuarterTurn);
            const float t = math::fsca_sin_cos(angle).sin;
            blend_view(camera, key_view(key), saved_view(saved), t);
        }
    } else {
        save_view(saved, camera);
    }
    const float timer = load<float>(timerAt);
    store<float>(timerAt, kSwingEnd > timer ? timer + 1.0f : 0.0f);
}

}  // namespace

// camera_clock_keyframe_path @0C0D2E6C: see the file comment. The clock is re-read where the original re-reads it.
void camera_clock_keyframe_path(uint32_t camera, ContextPointer context) {
    const auto clock = [] { return static_cast<int32_t>(load<uint16_t>(kDisplayClock)); };
    const auto set_flag = [&](uint32_t field, bool value) {
        store<uint32_t>(load<uint32_t>(context.address + field), value ? 1 : 0);
    };
    const auto set_hold = [&](uint8_t value) { store<uint8_t>(camera + kCameraHold, value); };
    SavedViewBlock& saved = saved_view_block("camera_clock_keyframe_path");

    set_flag(kCtxFlagLate, clock() >= 1851);
    const bool afterFirstAct = clock() >= 1017;
    set_flag(kCtxFlagA, afterFirstAct);
    set_flag(kCtxFlagB, afterFirstAct);

    const int32_t frame = clock();
    if (frame >= 566 && frame < 1017) {
        if (frame == 566) save_view(saved, camera);
        if (clock() < 621) {
            blend_view(camera, saved_view(saved), key_view(1), blend_fraction(clock(), 566, 56.0f));
        } else if (clock() < 771) {
            set_view(camera, key_position(1), key_look_at(1));
        } else if (clock() < 801) {
            blend_view(camera, key_view(1), key_view(2), blend_fraction(clock(), 771, 29.0f));
        } else {
            set_view(camera, key_position(2), key_look_at(2));
        }
        set_hold(1);
        return;
    }

    // From here the original compares the clock value read above.
    if (frame >= 1370 && frame < 1402) {
        if (frame == 1370) save_view(saved, camera);
        const uint32_t modeFlags = load<uint32_t>(context.address + kCtxModeFlags);
        const bool alternate = (modeFlags & kAlternateKeyFlagA) != 0 || (modeFlags & kAlternateKeyFlagB) != 0;
        const int32_t key = alternate ? 7 : 4;
        blend_view(camera, saved_view(saved), key_view(key), blend_fraction(clock(), 1370, 31.0f));
        set_hold(1);
        return;
    }
    if (frame >= 1552 && frame < 1628) {
        if (frame >= 1596) {
            blend_view(camera, key_view(5), key_view(6), blend_fraction(frame, 1596, 32.0f));
            return;
        }
        if (frame == 1552) save_view(saved, camera);
        blend_view(camera, saved_view(saved), key_view(5), blend_fraction(clock(), 1552, 43.0f));
        return;
    }
    if (frame > 1627 && frame < 11853) {
        set_view(camera, key_position(6), key_look_at(6));
        if (clock() < 1827 && load<int32_t>(kSlowMotion) == 0) store<int32_t>(kSlowMotion, kFreezeFrames);
        set_hold(1);
        return;
    }

    set_hold(0);
    const int32_t now = clock();
    if (now == 1) {
        // The timer restarts; the swing only saves the view this frame, so its key does not matter (the original
        // computes it from a register it never set).
        store<float>(camera + kCameraSwingTimer, -1.0f);
        swing(saved, camera, 0);
    } else if (now >= 282 && !(now > 432)) {
        swing(saved, camera, 0);
    } else if (now >= 1048 && !(now > 1198)) {
        swing(saved, camera, 3);
    }
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C0D2E6C, camera_clock_keyframe_path, game::camera::camera_clock_keyframe_path)
