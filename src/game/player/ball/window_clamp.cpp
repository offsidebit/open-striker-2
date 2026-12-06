// player_clamp_angle_to_window: keeps a 16-bit angle inside a window around the AI record's reference angle (+660)
// and around that angle's eighth-turn step.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

// The 16-bit gap a - b (sign-extended) and its magnitude as the original takes it (`neg`, then `extu.w`).
int16_t gap16(uint32_t a, uint32_t b) { return static_cast<int16_t>(a - b); }
uint32_t magnitude16(int16_t gap) { return static_cast<uint32_t>(gap >= 0 ? gap : -static_cast<int32_t>(gap)) & 0xFFFF; }

// Pulls `from` by the excess `excess` toward the side the gap's sign points to: from - excess for a non-negative
// gap, excess + from otherwise, cut to 16 bits.
uint32_t pull(uint32_t from, uint32_t excess, int16_t gap) {
    return (gap >= 0 ? from - excess : excess + from) & 0xFFFF;
}

}  // namespace

// The angle word at `angle` of `player`, held within the window of kind `kind` (1: 24575, 2: 16383, else 0) of the
// AI record's (+3328) reference angle +660: a first candidate is the angle pulled into the window around the
// reference rounded to its eighth-turn step (reference +-4096 masked with -8192); the second is the first candidate
// pulled into the window around the reference itself when the angle lies outside it (else the angle unchanged).
// The first candidate is stored when it lies within the window around the reference and the AI byte +752 is 0, the
// second otherwise.
void clamp_angle_to_window(uint32_t player, uint32_t angle, uint32_t kind) {
    constexpr uint32_t kPlayerAi = 3328, kAiReference = 660, kAiPreferSecond = 752;
    constexpr int32_t kWideWindow = 24575, kNarrowWindow = 16383;
    constexpr uint32_t kStepMask = 0xFFFFE000u, kHalfStep = 4096;
    const GuestFrame frame(16);   // r11-r13 and a local
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const int32_t window = kind == 1 ? kWideWindow : kind == 2 ? kNarrowWindow : 0;
    const uint32_t original = load<uint32_t>(angle);
    const uint32_t reference = load<uint32_t>(ai + kAiReference);
    const uint32_t nudge = static_cast<int32_t>(reference) >= 0 ? kHalfStep : 0u - kHalfStep;
    const uint32_t step = (nudge + reference) & kStepMask;
    store<uint32_t>(frame[0], step);

    uint32_t first = original;
    const int16_t stepGap = gap16(original, step);
    const int32_t stepExcess = static_cast<int32_t>(magnitude16(stepGap)) - window;
    if (stepExcess > 0) first = pull(original, static_cast<uint32_t>(stepExcess), stepGap);

    uint32_t second = original;
    const int16_t ownGap = gap16(original, reference);
    const int32_t ownExcess = static_cast<int32_t>(magnitude16(ownGap)) - window;
    if (ownExcess > 0) second = pull(first, static_cast<uint32_t>(ownExcess), ownGap);

    const int32_t firstGap = static_cast<int32_t>(magnitude16(gap16(first, reference)));
    if (firstGap > window || load<uint8_t>(ai + kAiPreferSecond) != 0)
        store<uint32_t>(angle, second);
    else
        store<uint32_t>(angle, first);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B21A2, player_clamp_angle_to_window, game::player::clamp_angle_to_window)
