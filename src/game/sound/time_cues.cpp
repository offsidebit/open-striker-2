// Sprite cues shown at fixed points of the 0x0C29E19E frame counter.
#include <cstdint>

#include "abi.h"
#include "gfx/functions.h"
#include "gfx/sprite_layout.h"
#include "guest.h"

namespace vs2::game::sound {

namespace {

// Halves a signed value rounding toward zero (the original adds the sign before the arithmetic shift).
int32_t half_toward_zero(int32_t value) { return (value + (value < 0 ? 1 : 0)) >> 1; }

}  // namespace

// clock_sprite_cues_update @0C0A58EC: per-frame update driven by the halfword counter at kCounter.
//  * A word (kOffsetWord) drifts down by one frame in the windows 100..130 and 390..420 and up by one in the windows
//    249..279 and 539..569; it is handed to the sprite layer 2 as its position on every frame.
//  * On the frames 100, 280, 390 and 570 sprites from the layout table (kSpriteLayouts, 6-byte entries: +4 width - 1,
//    +5 height - 1) are placed centred in an 80 x 60 area, five pixels above the middle: frames 100 and 280 put two
//    adjacent sprites (ids 0x4951 and 0x4950) side by side, frames 390 and 570 a single sprite (id 0x494D). Frames 100
//    and 390 allocate through sprite_layer_alloc, 280 and 570 through its second entry point.
//  * At frame 1130 the word is cleared.
void clock_sprite_cues_update() {
    constexpr uint32_t kCounter = 0x0C29E19E;       // halfword
    constexpr uint32_t kOffsetWord = 0x0C25B778;
    constexpr uint32_t kPairFirstWidth = kSpriteLayouts + 14308;     // entry 2384
    constexpr uint32_t kPairSecond = kSpriteLayouts + 14310;         // entry 2385 (width at +4, height at +5)
    constexpr uint32_t kSingle = kSpriteLayouts + 14286;             // entry 2381
    constexpr uint32_t kWidth = 4, kHeight = 5;
    constexpr uint32_t kSpriteAlloc = 0x0C122798, kFreeSpritesAt = 0x0C12287C;
    constexpr uint32_t kLayer = 2;
    constexpr uint32_t kPairSecondId = 0x4950, kPairFirstId = 0x4951, kSingleId = 0x494D;
    constexpr int32_t kAreaWidth = 80, kAreaHeight = 60, kRaise = 5;
    constexpr uint32_t kFrameBytes = 7 * 4 + 4;     // six saved registers, return address and one local
    GuestFrame frame(kFrameBytes);

    const auto counter = [&]() { return static_cast<uint32_t>(load<uint16_t>(kCounter)); };
    const auto in_window = [](uint32_t t, uint32_t low, uint32_t high) { return t >= low && t <= high; };

    uint32_t t = counter();
    if (in_window(t, 100, 130) || in_window(t, 390, 420)) {
        store<int32_t>(kOffsetWord, load<int32_t>(kOffsetWord) - 1);
    }
    t = counter();
    if (in_window(t, 249, 279) || in_window(t, 539, 569)) {
        store<int32_t>(kOffsetWord, load<int32_t>(kOffsetWord) + 1);
    }
    const uint32_t offset = load<uint32_t>(kOffsetWord);
    call::sprite_layer_set_position(kLayer, offset, offset, offset);

    // Places the pair of sprites (ids kPairFirstId then kPairSecondId) through the given allocator entry point.
    const auto place_pair = [&](uint32_t allocator) {
        int32_t x = -static_cast<int32_t>(load<uint8_t>(kPairSecond + kWidth));
        x -= static_cast<int32_t>(load<uint8_t>(kPairFirstWidth));
        x = half_toward_zero(x + kAreaWidth);
        const int32_t y_area = kAreaHeight - static_cast<int32_t>(load<uint8_t>(kPairSecond + kHeight));
        const int32_t y = half_toward_zero(y_area) - kRaise;
        call_game<void>(allocator, kLayer, static_cast<uint32_t>(x), static_cast<uint32_t>(y), kPairFirstId);
        x += static_cast<int32_t>(load<uint8_t>(kPairSecond + kWidth));
        call_game<void>(allocator, kLayer, static_cast<uint32_t>(x), static_cast<uint32_t>(y), kPairSecondId);
    };
    // Places the single sprite centred in the area.
    const auto place_single = [&](uint32_t allocator) {
        const int32_t y_area = kAreaHeight - static_cast<int32_t>(load<uint8_t>(kSingle + kHeight));
        const int32_t x_area = kAreaWidth - static_cast<int32_t>(load<uint8_t>(kSingle + kWidth));
        call_game<void>(allocator, kLayer, static_cast<uint32_t>(half_toward_zero(x_area)),
                        static_cast<uint32_t>(half_toward_zero(y_area) - kRaise), kSingleId);
    };

    if (counter() == 100) place_pair(kSpriteAlloc);
    if (counter() == 280) place_pair(kFreeSpritesAt);
    if (counter() == 390) place_single(kSpriteAlloc);
    if (counter() == 570) place_single(kFreeSpritesAt);
    if (counter() == 1130) store<uint32_t>(kOffsetWord, 0);
}

}  // namespace vs2::game::sound

VS2_GAME_FUNCTION(0x0C0A58EC, clock_sprite_cues_update, game::sound::clock_sprite_cues_update)
