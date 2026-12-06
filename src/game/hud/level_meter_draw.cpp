// The level meter's sound cue and its drawing (see level_meter.cpp for the meter record at 0C2E6750).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kMeterStep = 0x0C2E6758;      // u8: the shown step
constexpr uint32_t kCueFlags = 0x0C2E4735;       // u8 flag bits
constexpr uint32_t kSpriteLayerAlloc = 0x0C122798;   // sprite_layer_alloc(layer, x, y, frame)

}  // namespace

// hud_level_meter_sound_cue: at step 9 sets flag bit 2; at steps 0..3 plays sound effect 124 (command 3) and sets
// bit 4 for step 0, else bit 3.
void level_meter_sound_cue() {
    constexpr uint32_t kTopStep = 9, kLowSteps = 3;
    constexpr uint32_t kTopFlag = 0x04, kLowFlag = 0x08, kEmptyFlag = 0x10;
    constexpr uint32_t kPlaySeCommand3 = 0x0C116052;   // snd_play_se_command_3(sound)
    constexpr uint32_t kCueSound = 124;
    const uint32_t step = load<uint8_t>(kMeterStep);
    if (step == kTopStep) {
        store<uint8_t>(kCueFlags, static_cast<uint8_t>(load<uint8_t>(kCueFlags) | kTopFlag));
        return;
    }
    if (static_cast<int32_t>(step) > static_cast<int32_t>(kLowSteps)) return;
    GuestFrame frame(8);   // saved r13 and pr
    call_game(kPlaySeCommand3, kCueSound);
    const uint32_t flag = load<int8_t>(kMeterStep) == 0 ? kEmptyFlag : kLowFlag;
    store<uint8_t>(kCueFlags, static_cast<uint8_t>(load<uint8_t>(kCueFlags) | flag));
}

// hud_refresh_level_meter_entry_plus_148_bytes (0C0CD96C): draws the meter at (x, y) on layer 0 - the frame sprite
// (18442), then the step's sprite (the s16 frame for `step` at 0C1931F4) one frame width (layout entry 0C1A5AD4)
// plus one to its right, as a tail call. x, y and step are bytes.
void draw_level_meter(uint32_t x, uint32_t y, uint32_t step) {
    constexpr uint32_t kFrameSprite = 18442;
    constexpr uint32_t kStepSprites = 0x0C1931F4;   // s16 per step
    constexpr uint32_t kFrameLayout = 0x0C1A5AD4;   // layout entry: width at +4
    const uint32_t column = x & 0xFF, row = y & 0xFF;
    {
        GuestFrame frame(24);   // saved pr and 20 bytes of locals
        call_game(kSpriteLayerAlloc, 0u, column, row, kFrameSprite);
    }
    const uint32_t sprite =
        static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(kStepSprites + 2 * (step & 0xFF))));
    tail_call_game(kSpriteLayerAlloc, 0u, column + load<uint8_t>(kFrameLayout + 4) + 1, row, sprite);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0CD86A, hud_level_meter_sound_cue, game::hud::level_meter_sound_cue)
VS2_GAME_FUNCTION(0x0C0CD96C, hud_refresh_level_meter_entry_plus_148_bytes, game::hud::draw_level_meter)
