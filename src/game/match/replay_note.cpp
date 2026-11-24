// The replay note: the touch and time a replay is cued on (replay.cpp notes them while it is idle, commits them when
// the replay starts). Its words are 0C2E48A0 (state: 0 idle) .. 0C2E48B8.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kNoteState = 0x0C2E48A0, kTouch = 0x0C2E48A4, kTime = 0x0C2E48A8;
constexpr uint32_t kCommittedTouch = 0x0C2E48AC, kCommittedTime = 0x0C2E48B0;
constexpr uint32_t kBallX = 0x0C2E48B4, kBallZ = 0x0C2E48B8;
constexpr uint32_t kWorldOffset = 4;        // the controller's pointer to the world object
constexpr uint32_t kBallPointer = 14488;    // the world's pointer to the ball object
constexpr uint32_t kBallLimitField = 8;     // float in the ball object

constexpr float kOutsideLimit = 0x1.A5D344p+5f;   // 52.728157 (0x4252E9A2)
constexpr float kInsideLimit = 0x1.A02CBAp+5f;    // 52.0218391 (0x4250165D)
constexpr float kInitialBallX = 52.5f;            // 0x42520000
static_assert(__builtin_bit_cast(uint32_t, kOutsideLimit) == 0x4252E9A2u);
static_assert(__builtin_bit_cast(uint32_t, kInsideLimit) == 0x4250165Du);

}  // namespace

// replay_note_init @0C0D7754 (the replay note's initial state): idle, the committed touch 1 and the touch
// 1, both times -2, the ball position (52.5, 0).
void replay_note_init() {
    store<uint32_t>(kNoteState, 0);
    store<uint32_t>(kCommittedTouch, 1);
    store<uint32_t>(kTouch, 1);
    store<int32_t>(kCommittedTime, -2);
    store<int32_t>(kTime, -2);
    g_cpu.fr.f[3] = kInitialBallX;
    store<float>(kBallX, g_cpu.fr.f[3]);
    g_cpu.fr.f[3] = 0.0f;
    store<float>(kBallZ, g_cpu.fr.f[3]);
}

// replay_note_check_ball_limit @0C0D777E: while the note is idle looks at the float +8 of the ball object (behind the
// world's +14488), by magnitude: beyond 52.728157 it marks the note taken (1), within 52.0218391 it sets the
// committed touch to 1.
void replay_note_check_ball_limit(ContextPointer context) {
    GuestFrame frame(8);   // the world pointer and the ball pointer
    if (load<uint32_t>(kNoteState) != 0) return;
    const uint32_t world = load<uint32_t>(context.address + kWorldOffset);
    store<uint32_t>(frame[4], world);
    const uint32_t ball = load<uint32_t>(world + kBallPointer);
    store<uint32_t>(frame[0], ball);
    float limit = load<float>(ball + kBallLimitField);
    if (0.0f > limit) limit = -limit;
    if (limit > kOutsideLimit) {
        store<uint32_t>(kNoteState, 1);
    } else if (kInsideLimit > limit) {
        store<uint32_t>(kCommittedTouch, 1);
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0D7754, replay_note_init, game::match::replay_note_init)
VS2_GAME_FUNCTION(0x0C0D777E, replay_note_check_ball_limit, game::match::replay_note_check_ball_limit)
