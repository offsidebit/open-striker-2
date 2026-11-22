// Choosing the heading window a ball AI record's aim angle (+148) is clamped to.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kClampToWindow = 0x0C0B21A2;  // (player, &angle, window kind): 1 = 24575, 2 = 16383 around +660
constexpr uint32_t kRecordWideWindow = 228;      // word: non-zero selects window kind 1
constexpr uint32_t kRecordNarrowWindow = 232;    // word: non-zero selects window kind 2
constexpr uint32_t kRecordAngle = 148;
constexpr uint8_t kWindowNone = 0, kWindowWide = 1, kWindowNarrow = 2;

}  // namespace

// ball_clamp_heading_to_window @0C0B22A2: picks the window kind from the record's flags and, with one, clamps
// the record's angle (a tail branch into the clamp in the original).
void clamp_heading_to_window(uint32_t record, uint32_t player) {
    uint8_t kind = kWindowNone;
    if (load<uint32_t>(record + kRecordWideWindow) != 0) {
        kind = kWindowWide;
    } else if (load<uint32_t>(record + kRecordNarrowWindow) != 0) {
        kind = kWindowNarrow;
    }
    if (kind == kWindowNone) return;
    tail_call_game(kClampToWindow, player, record + kRecordAngle, static_cast<uint32_t>(kind));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B22A2, ball_clamp_heading_to_window, game::player::clamp_heading_to_window)
