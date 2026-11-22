// The opening phase of a screen made of eight menu pages (drawn by hud_draw_menu_page), run by sub_0c08a440 while
// the screen record's phase byte +12 is 0. The record's s16 at +10 is the phase timer.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kPlaySoundA = 0x0C11603E;         // snd_play_se_command_2(id)
constexpr uint32_t kPlaySoundB = 0x0C116052;         // snd_play_se_command_3(id)
constexpr uint32_t kDrawUnitSprite = 0x0C0ED110;     // hud_draw_unit_sprite(sprite, x, y, depth)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;    // hud_draw_sprite_alpha(sprite, six floats; depth, alpha last)
constexpr uint32_t kDrawMenuPage = 0x0C08A0F6;       // hud_draw_menu_page(screen, page, fade)
constexpr uint32_t kSideControllerClass = 0x0C085CD8;  // side_controller_class(side)
constexpr uint32_t kButtonFree = 0x0C1157E0;         // input_button_4_free(pad)
constexpr uint32_t kReleaseAssetGroup = 0x0C0EC45C;  // asset_group_release_all(group)
constexpr uint32_t kUpdateAssetSlot = 0x0C0EC33C;    // asset_slot_update(slot)
constexpr uint32_t kLoadChannelSound = 0x0C1246BC;   // snd_channel_load_sound(sound, channel, flags)

constexpr uint32_t kContextOptions = 0x0C;   // context word: the match options record
constexpr uint32_t kOptionsSide = 10;        // options: s8 side whose controller is read
constexpr uint32_t kModeRecordPointer = 0x0C2DA628;  // u32: a record whose byte +2 is a mode
constexpr uint32_t kModeByte = 2;
constexpr int8_t kSingleModeLimit = 1;       // above this mode the screen reads side 2
constexpr uint32_t kBothSides = 2;

constexpr uint32_t kTimer = 10;              // s16
constexpr uint32_t kPhase = 12;              // s8

constexpr int32_t kPageCount = 8;
constexpr int32_t kPageDelay = 20;           // the pages fade in one after another, this many ticks apart
constexpr int32_t kFadeLimit = 160;
constexpr int16_t kWaitTime = 360;           // the timer stops here until the button is pressed
constexpr int16_t kFadeOutStart = 361;
constexpr int16_t kPhaseEnd = 382;           // after this the phase ends
constexpr float kFadeOutTicks = 18.0f;

constexpr uint32_t kOpenSound = 225, kConfirmSoundA = 286, kConfirmSoundB = 285, kEndSound = 207;
constexpr uint32_t kTitleSprite = 0x4F52, kPromptSpriteA = 0x4F5F, kPromptSpriteB = 0x4F60, kFadeSprite = 0x45C0;
constexpr float kTitleX = 128.0f, kTitleY = 40.0f, kTitleDepth = 0x1.00e6aep-9f;  // 0.00196 (0x3B007357)
constexpr float kPromptXA = 560.0f, kPromptXB = 584.0f, kPromptY = 416.0f;
constexpr float kPromptDepth = 0x1.0385c4p-9f;                                     // 0.00198 (0x3B01C2E2)
constexpr float kFadeScale = -8.0f, kFadeX = 82.0f, kFadeY = 62.0f;
constexpr float kFadeDepth = 0x1.003ee8p-9f;                                       // 0.001955 (0x3B001F74)
constexpr uint32_t kReleasedGroup = 43, kUpdatedSlot = 42;
constexpr uint32_t kChannelSound = 514, kChannel = 11, kChannelFlags = 32;

int16_t timer(uint32_t screen) { return load<int16_t>(screen + kTimer); }

bool confirm_pressed(uint32_t side) {
    if (call_game<uint32_t>(kButtonFree, side) == 0) return false;
    call_game<void>(kPlaySoundA, kConfirmSoundA);
    call_game<void>(kPlaySoundA, kConfirmSoundB);
    return true;
}

}  // namespace

// screen_opening_phase_tick @0C08A298: one tick of the opening phase. Plays the opening sound on the first tick, draws the title
// and lets the eight pages fade in (page n at timer - 20n, clamped to 0..160). The timer counts up to 360, where it
// waits for the button of the options' side (side 2 in the modes above 1); the button, also earlier, sounds the
// confirmation and jumps to 360 or, at 360, on to 361. From there two prompt sprites stay up and a sprite fades with
// (timer - 361) / 18; past 382 the screen's assets are released, a sound loaded and the phase advanced.
void opening_phase_tick(uint32_t screen, ContextPointer context) {
    // Six saved registers, fr14, fr15 and pr.
    const GuestFrame frame(36);
    uint32_t side = static_cast<uint32_t>(
        static_cast<int32_t>(load<int8_t>(load<uint32_t>(context.address + kContextOptions) + kOptionsSide)));
    if (timer(screen) == 0) call_game<void>(kPlaySoundB, kOpenSound);
    call_game<void>(kDrawUnitSprite, kTitleSprite, kTitleX, kTitleY, kTitleDepth);
    if (load<int8_t>(load<uint32_t>(kModeRecordPointer) + kModeByte) > kSingleModeLimit) side = kBothSides;
    call_game<void>(kSideControllerClass, side);

    for (int32_t page = 0; page < kPageCount; ++page) {
        int32_t fade = timer(screen) - page * kPageDelay;
        if (!(fade >= 0)) fade = 0;
        if (fade > kFadeLimit) fade = kFadeLimit;
        call_game<void>(kDrawMenuPage, screen, static_cast<uint32_t>(page), static_cast<uint32_t>(fade));
    }

    if (timer(screen) < kWaitTime) {
        store<int16_t>(screen + kTimer, static_cast<int16_t>(timer(screen) + 1));
        if (confirm_pressed(side)) store<int16_t>(screen + kTimer, kWaitTime);
        return;
    }

    call_game<void>(kDrawUnitSprite, kPromptSpriteA, kPromptXA, kPromptY, kPromptDepth);
    call_game<void>(kDrawUnitSprite, kPromptSpriteB, kPromptXB, kPromptY, kPromptDepth);
    const int16_t now = timer(screen);
    if (now == kWaitTime) {
        if (confirm_pressed(side)) store<int16_t>(screen + kTimer, kFadeOutStart);
        return;
    }

    store<int16_t>(screen + kTimer, static_cast<int16_t>(now + 1));
    const float fadeOut = static_cast<float>(timer(screen) - kFadeOutStart) / kFadeOutTicks;
    call_game<void>(kDrawSpriteAlpha, kFadeSprite, kFadeScale, kFadeScale, kFadeX, kFadeY, kFadeDepth, fadeOut);
    if (timer(screen) > kPhaseEnd) {
        call_game<void>(kReleaseAssetGroup, kReleasedGroup);
        call_game<void>(kUpdateAssetSlot, kUpdatedSlot);
        call_game<void>(kLoadChannelSound, kChannelSound, kChannel, kChannelFlags);
        call_game<void>(kPlaySoundB, kEndSound);
        store<int16_t>(screen + kTimer, 0);
        store<int8_t>(screen + kPhase, static_cast<int8_t>(load<int8_t>(screen + kPhase) + 1));
    }
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C08A298, screen_opening_phase_tick, game::competition::opening_phase_tick)