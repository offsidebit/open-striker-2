// Random spread of a freshly randomised effect entry: when the effect table is refreshed, each entry gets a random
// horizontal offset and a random scale factor.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kRandFloatAbs = 0x0C10AA1C;      // rand_float_abs() -> [0, 1], uses the context
constexpr uint32_t kEffectModeByte = 0x0C2E6506;    // low two bits: how the entries are spread (0 = off)
constexpr uint32_t kOffsetField = 8;                // float of the entry: horizontal offset
constexpr uint32_t kScaleField = 20;                // float of the entry: scale factor
constexpr uint8_t kModeMask = 3;
constexpr uint8_t kModeLeft = 1;                    // every entry offset to the negative side
constexpr uint8_t kModeSplit = 3;                   // the first half of the table to the negative side
constexpr int32_t kSplitIndex = 24;
constexpr uint32_t kSavedBytes = 16;                // the original's saved registers and return address
constexpr float kOffsetRange = 52.5f;
// The scale is 0.04 + random * 0.04: one constant serves as base and as range.
constexpr float kScaleStep = 0x1.47ae14p-5f;        // the game's 0.04, bits 0x3D23D70A

}  // namespace

// Sets the offset (+8) and scale (+20) of effect entry `entry` from two draws of the game's random generator. The
// offset is random * 52.5, negated for the negative side: mode 1 always, mode 3 for entries below 24 of the table
// (`index` is the entry's position), every other mode (0 and 2 included) the positive side.
void effect_entry_spread(uint32_t entry, int32_t index) {
    GuestFrame frame(kSavedBytes);
    uint8_t side = static_cast<uint8_t>(load<int8_t>(kEffectModeByte) & kModeMask);
    if (side == kModeSplit) side = index < kSplitIndex ? kModeLeft : 2;
    const float offset = call_game<float>(kRandFloatAbs) * kOffsetRange;
    store<float>(entry + kOffsetField, side == kModeLeft ? -offset : offset);
    store<float>(entry + kScaleField, call_game<float>(kRandFloatAbs) * kScaleStep + kScaleStep);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C090E94, effect_entry_spread, game::gfx::effect_entry_spread)
