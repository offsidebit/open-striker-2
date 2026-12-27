// The camera's state machine: the handler of each state and the counters kept between frames.
#include "abi.h"
#include "camera/camera_record.h"
#include "guest.h"
#include "player/ai/functions.h"
#include "player/context.h"
#include "player/motion/functions.h"
#include "player/player.h"

namespace vs2::game::camera {

using player::Player;
using player::context_word;
using player::kCtxClock;
namespace {

// The match clock record (context +0x34): a 16-bit mode at +16 and a 16-bit sub-state at +8.
constexpr uint32_t kClockSubState = 8, kClockMode = 16;

constexpr int16_t kModeSkipAll = 18;     // no state handler runs
constexpr int16_t kModeRestricted = 21;  // handlers run only in the two sub-states below
constexpr int16_t kSubStateRunA = 5, kSubStateRunB = 7;

// One handler per state, each taking the camera's record (and the match context in r14). The original reaches them
// through a table of `bra`/`jmp` tail jumps; state 20 has no handler. Most handlers have no known name yet; several
// end in camera_follow_player_step (0C0789CC) or camera_update_eye (0C079F2C).
constexpr uint32_t kNoHandler = 0;

constexpr uint32_t kStateHandlers[] = {
    0x0C077D8C,  //  0
    0x0C077F7A,  //  1: runs camera_update_eye
    0x0C07848C,  //  2
    0x0C0785C8,  //  3
    0x0C078022,  //  4: ends in camera_follow_player_step
    0x0C0780B2,  //  5: ends in camera_follow_player_step
    0x0C0780E6,  //  6: ends in camera_follow_player_step
    0x0C078238,  //  7
    0x0C078330,  //  8
    0x0C078514,  //  9
    0x0C0B9F46,  // 10
    0x0C0D20A0,  // 11
    0x0C0BA4BC,  // 12
    0x0C07871A,  // 13
    0x0C0783CA,  // 14
    0x0C0D75D4,  // 15
    0x0C0B9F82,  // 16
    0x0C077334,  // 17
    0x0C0777FA,  // 18: runs camera_update_eye
    0x0C077646,  // 19
    kNoHandler,  // 20
    0x0C0BA638,  // 21
    0x0C0778CE,  // 22
};

constexpr uint32_t kStateCount = sizeof kStateHandlers / sizeof kStateHandlers[0];

}  // namespace

// camera_dispatch_state(camera): no handler runs while the match clock is in mode 18, nor in mode 21 outside its
// sub-states 5 and 7; otherwise the handler of the camera's state byte runs as a tail call. Out-of-range states and
// state 20 do nothing.
void dispatch_state(camera::CameraRecord& cam, ContextPointer context) {
    // The clock pointer and the sub-state are re-read for each test, as the original does.
    if (load<int16_t>(context_word(context, kCtxClock) + kClockMode) == kModeSkipAll) return;
    const uint32_t clock = context_word(context, kCtxClock);
    if (load<int16_t>(clock + kClockMode) == kModeRestricted) {
        if (load<int16_t>(clock + kClockSubState) != kSubStateRunA &&
            load<int16_t>(clock + kClockSubState) != kSubStateRunB) {
            return;
        }
    }
    const uint32_t state = cam.state;
    if (state >= kStateCount) return;
    const uint32_t handler = kStateHandlers[state];
    if (handler == kNoHandler) return;
    tail_call_game<void>(handler, address_of(cam));
}

// Advances the counters of the camera: byte +0xB0 is copied to +0xB1 first; any other value than 2 or 3 ends it there.
// Otherwise it is set to 2 or 3 again by a test that involves the context's +8 record (words +0x3C, +0x50, +0xCC)
// and the record of the player that +0x3C indexes in the context's table at +0xC4:
// 2 when a limit (1.0, 2.0 or 3.0 chosen from that record) exceeds the
// float at its +0x94, else 3. The word at +0x88 then counts frames with +0xB0 equal to 2 (reset to 0 otherwise), and
// the word at +0x8C counts down while the 16-bit word at +0x10 of the context's +0x34 record is 2. The original also
// tests byte +0x66 against a copy of itself (it can never differ), so that block is not reproduced.
void advance_state_counters(camera::CameraRecord& cam, ContextPointer context) {
    const uint8_t value = cam.state;
    cam.motionDirty = static_cast<int8_t>(value);
    if (value != 2 && value != 3) return;  // the original stops here: the counters below are not touched
    {
        const uint32_t control = load<uint32_t>(context.address + 8);
        const uint32_t reference = load<uint32_t>(control + 60);
        const uint32_t pending = load<uint32_t>(load<uint32_t>(context.address + 4) + 14504);
        bool replace = false;
        if (reference != 0xFFFFFFFEu && reference == pending) {
            const uint32_t second = load<uint32_t>(context.address + 8);
            const uint32_t other = load<uint32_t>(context.address + 196 + 4 * load<uint32_t>(second + 60));
            const uint32_t team = Player(other).team();
            const uint32_t extra = load<uint32_t>(team + 632);
            float limit = 2.0f;
            if (load<uint32_t>(second + 60) == load<uint32_t>(second + 80) &&
                load<uint32_t>(load<uint32_t>(team + 628)) == 506) {
                const uint8_t kind = load<uint8_t>(extra + 17);
                limit = (load<uint8_t>(team + 836) == 1 && (kind == 11 || kind == 12)) ? 1.0f : 3.0f;
            }
            replace = limit > load<float>(team + 148);
        }
        cam.state = replace ? 2 : 3;
    }
    if (cam.state == 2) {
        cam.stateFrames = cam.stateFrames + 1;
    } else {
        cam.stateFrames = 0;
    }
    if (load<int16_t>(load<uint32_t>(context.address + 52) + 16) == 2) {
        const uint32_t counter = cam.tracking;
        if (counter != 0) cam.tracking = counter - 1;
    }
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C077154, camera_dispatch_state, game::camera::dispatch_state)
VS2_GAME_FUNCTION(0x0C07702C, camera_advance_state_counters, game::camera::advance_state_counters)
