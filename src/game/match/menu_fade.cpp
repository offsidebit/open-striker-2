// The menu's fade-out sub-states, run on the match controller: the match state's s16 at +6 is the menu
// sub-state and its word +0x18 the sub-state timer. The fade lasts 13 frames, counted in the global word
// 0C29DD20: a full-screen quad drawn over the menu with its opacity falling from 1 by 1/12 per frame.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match_record.h"
#include "gfx/sprite_layout.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kFadeFrame = 0x0C29DD20;      // s32: frames of the fade drawn so far
constexpr uint32_t kSavedSubstate = 0x0C25B764;  // u8: the sub-state the fade started from
constexpr uint32_t kSubstate = 0x06;             // s16 in the match state
constexpr uint32_t kSubstateTimer = 0x18;        // s32 in the match state

void advance_substate(ContextPointer context) {
    const uint32_t state = MatchContext(context).match_state();
    store<int16_t>(state + kSubstate, static_cast<int16_t>(load<int16_t>(state + kSubstate) + 1));
}

}  // namespace

// menu_fade_out_step (0C0A78FA): on the first frame loads asset group 12 and the sounds 483 (channel 11) and
// 492 (channel 10), on the second starts track 31; from the fifth on also draws the main menu (menu_main_draw).
// Then draws the fade quad (sprite 17856 from (-1, -1), 81 x 61 units) with opacity 1 - frame / 12 and counts
// the frame; after frame 12 it resets the counter and the flags 0C29DD24 / 0C25B75D and moves to the next
// sub-state with a 64-frame timer.
void menu_fade_out_step(ContextPointer context) {
    constexpr uint32_t kAssetSlotUpdate = 0x0C0EC33C;   // asset_slot_update(group)
    constexpr uint32_t kLoadSound = 0x0C1246BC;         // snd_channel_load_sound(sound, channel, bank)
    constexpr uint32_t kPlayTrack = 0x0C115FE4;         // snd_play_track(track)
    constexpr uint32_t kDrawMainMenu = 0x0C0A79D8;     // menu_main_draw()
    constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)
    constexpr uint32_t kFlagA = 0x0C29DD24, kFlagB = 0x0C25B75D;   // bytes cleared when the fade ends
    constexpr uint32_t kAssetGroup = 12, kSoundBank = 4;
    constexpr uint32_t kSoundA = 483, kChannelA = 11, kSoundB = 492, kChannelB = 10;
    constexpr uint32_t kTrack = 31;
    constexpr int32_t kMainMenuAfter = 3, kLastFrame = 12;
    constexpr int32_t kQuadSprite = 17856;
    constexpr float kFadeFrames = 12.0f, kQuadOrigin = -1.0f, kQuadWidth = 81.0f, kQuadHeight = 61.0f;
    constexpr float kQuadDepth = 0x1.003EE8p-9f;        // 0.001955 as the game stores it (0x3B001F74)
    constexpr int32_t kNextTimer = 64;
    // The counter is read again before each test, as the original does.
    const auto frame = [] { return load<int32_t>(kFadeFrame); };
    {
        // Saved r13, fr15 and pr.
        GuestFrame guestFrame(12);
        if (frame() == 0) {
            call_game(kAssetSlotUpdate, kAssetGroup);
            call_game(kLoadSound, kSoundA, kChannelA, kSoundBank);
            call_game(kLoadSound, kSoundB, kChannelB, kSoundBank);
        }
        if (frame() == 1) call_game(kPlayTrack, kTrack);
        if (frame() > kMainMenuAfter) call_game(kDrawMainMenu);
        const float opacity = 1.0f - static_cast<float>(frame()) / kFadeFrames;
        call_game(kDrawSpriteAlpha, kQuadSprite, kQuadOrigin, kQuadOrigin, kQuadWidth, kQuadHeight, kQuadDepth,
                  opacity);
    }
    const int32_t drawn = frame();
    store<int32_t>(kFadeFrame, drawn + 1);
    if (!(drawn > kLastFrame)) return;
    store<int32_t>(kFadeFrame, 0);
    store<uint8_t>(kFlagA, 0);
    store<uint8_t>(kFlagB, 0);
    store<int32_t>(MatchContext(context).match_state() + kSubstateTimer, kNextTimer);
    advance_substate(context);
}

// menu_fade_out_begin (0C0A78C8): resets the match event block, the menu cursor bytes 0C2DB4A0/0C2DB4A1, the
// display flag 0C345FA4, the fade counter and the match variables; saves the current sub-state to 0C25B764 and
// advances it, then runs the first fade step at once (it follows in the original's code).
void menu_fade_out_begin(ContextPointer context) {
    constexpr uint32_t kScreenFadeReset = 0x0C08F618;   // screen_fade_reset()
    constexpr uint32_t kResetVars = 0x0C11904C;         // match_reset_vars(mode)
    constexpr uint32_t kCursor = 0x0C2DB4A0;            // two bytes
    constexpr uint32_t kDisplayFlag = 0x0C345FA4;       // byte
    constexpr uint32_t kFadeStep = 0x0C0A78FA;          // menu_fade_out_step()
    {
        // Saved pr.
        GuestFrame frame(4);
        call_game(kScreenFadeReset);
        store<uint8_t>(kCursor, 0);
        store<uint8_t>(kCursor + 1, 0);
        store<uint8_t>(kDisplayFlag, 0);
        store<int32_t>(kFadeFrame, 0);
        call_game(kResetVars, 0);
        const int16_t substate = load<int16_t>(MatchContext(context).match_state() + kSubstate);
        store<uint8_t>(kSavedSubstate, static_cast<uint8_t>(substate));
        advance_substate(context);
    }
    tail_call_game(kFadeStep, context);
}

// menu_draw_main @0C0A6A40: draws the main menu: a bordered panel (centre sprite 17857, edges 17865) centred on the
// 80-unit row by the width of layout entry 28014, then six entries 36 units apart from y = 144, each centred by its
// frame's width (entry 3 shares the row with an on/off sprite, 21115 when it is the selected entry, else 21114;
// entry 5 is moved 6 units right). The selected entry (cursor 0C2DB4A0) takes its frame from 0C192FAC instead of
// 0C192FA0.
// Opacities follow the fade counter 0C29DD20 (f = frames / 12): while fading in (flag 0C25B75C clear) the panel
// has min(0.75 f, 1) and the entries min(0.4 + 0.55 f, 1), the selected entry pulsing with
// 0.75 (0.4 + |match state word +44 % 60 - 30| / 50); while fading out the panel has 1 - 0.7 min(f, 1), the
// entries 1 - 0.6 min(f, 1) and the selected entry 0.8.
void menu_draw_main(ContextPointer context) {
    // hud_draw_bordered_panel(centre, edge, border, x, y, width, height, alpha, z)
    constexpr uint32_t kDrawBorderedPanel = 0x0C0ED2E0;
    constexpr uint32_t kDrawSpriteScaled = 0x0C0ED124;    // hud_draw_sprite_scaled(frame, x, y, z, alpha)
    constexpr uint32_t kFadingOut = 0x0C25B75C;           // s8
    constexpr uint32_t kCursor = 0x0C2DB4A0;              // s8
    constexpr uint32_t kFrames = 0x0C192FA0, kSelectedFrames = 0x0C192FAC;   // s16 per entry
    constexpr uint32_t kLayout = kSpriteLayouts, kLayoutEntrySize = 6, kLayoutWidth = 4;
    constexpr uint32_t kPanelEntry = kLayout + 28014, kToggleEntry = kLayout + 28386;
    constexpr uint32_t kFrameIndexMask = 0xFFFFBFFF;
    constexpr uint32_t kPulseClock = 44;                  // match state: s32
    constexpr int32_t kPanelCentre = 17857, kPanelEdge = 17865;
    constexpr int32_t kToggleOn = 21115, kToggleOff = 21114;
    constexpr int32_t kRowWidth = 80, kHalfRow = 40, kEntryCount = 6, kToggleRow = 3, kShiftedRow = 5;
    constexpr int32_t kPulsePeriod = 60, kPulseMiddle = 30;
    constexpr float kFadeFrames = 12.0f, kOpaque = 1.0f, kUnit = 8.0f;
    constexpr float kPanelFadeIn = 0.75f, kPanelFadeOut = 0x1.666666p-1f;          // 0.7 (0x3F333333)
    constexpr float kEntryBase = 0x1.999998p-2f, kEntryFadeIn = 0x1.199998p-1f;     // 0.4, 0.55 as stored
    constexpr float kEntryFadeOut = 0x1.333332p-1f, kSelectedFadingOut = 0x1.999998p-1f;   // 0.6, 0.8
    constexpr float kPulseScale = 0.75f, kPulseRange = 50.0f;
    constexpr float kPanelLeftExtra = -8.0f, kPanelRightExtra = 16.0f, kPanelBorderWidth = 4.0f;
    constexpr float kPanelY = 128.0f, kPanelHeight = 240.0f, kPanelDepth = 0x1.057d14p-9f;   // 0.001995 (0x3B02BE8A)
    constexpr float kEntryDepth = 0x1.042d88p-9f;                                 // 0.001985 (0x3B0216C4)
    constexpr float kFirstEntryY = 144.0f, kEntryStep = 36.0f, kShiftedExtra = 6.0f;
    const auto fade = [] { return static_cast<float>(load<int32_t>(kFadeFrame)) / kFadeFrames; };
    const auto fading_out = [] { return load<int8_t>(kFadingOut) != 0; };
    const auto width_of = [](uint32_t entry) { return static_cast<int32_t>(load<uint8_t>(entry + kLayoutWidth)); };
    // (span - width) / 2, rounded toward zero.
    const auto centred = [](int32_t span) { return (span + (0 > span ? 1 : 0)) >> 1; };
    // Saved r8..r13, fr12..fr15, pr and 20 bytes of locals.
    GuestFrame frame(64);

    float panelAlpha;
    if (!fading_out()) {
        panelAlpha = fade() * kPanelFadeIn;
        if (panelAlpha > kOpaque) panelAlpha = kOpaque;
    } else {
        float f = fade();
        if (f > kOpaque) f = kOpaque;
        panelAlpha = kOpaque - f * kPanelFadeOut;
    }
    const int32_t panelWidth = width_of(kPanelEntry);
    const float left = kUnit * static_cast<float>(centred(kRowWidth - panelWidth)) + kPanelLeftExtra;
    const float right = kUnit * static_cast<float>(panelWidth) + left + kPanelRightExtra;
    call_game(kDrawBorderedPanel, kPanelCentre, kPanelEdge, kPanelBorderWidth, left, kPanelY, right - left,
              kPanelHeight, panelAlpha, kPanelDepth);

    float entryAlpha;
    if (!fading_out()) {
        entryAlpha = kEntryFadeIn * fade() + kEntryBase;
        if (entryAlpha > kOpaque) entryAlpha = kOpaque;
    } else {
        float f = fade();
        if (f > kOpaque) f = kOpaque;
        entryAlpha = kOpaque - f * kEntryFadeOut;
    }
    float y = kFirstEntryY;
    for (int32_t entry = 0; entry < kEntryCount; ++entry) {
        float alpha = entryAlpha;
        int32_t frameNumber;
        if (load<int8_t>(kCursor) == entry) {
            const bool out = fading_out();
            frameNumber = load<int16_t>(kSelectedFrames + 2 * static_cast<uint32_t>(entry));
            if (!out) {
                const int32_t phase =
                    game_mod(load<int32_t>(MatchContext(context).match_state() + kPulseClock), kPulsePeriod) -
                    kPulseMiddle;
                alpha = (std::fabs(static_cast<float>(phase)) / kPulseRange + kEntryBase) * kPulseScale;
            } else {
                alpha = kSelectedFadingOut;
            }
        } else {
            frameNumber = load<int16_t>(kFrames + 2 * static_cast<uint32_t>(entry));
        }
        const uint32_t layout =
            kLayout + kLayoutEntrySize * (static_cast<uint32_t>(static_cast<uint16_t>(frameNumber)) & kFrameIndexMask);
        float x;
        if (entry == kToggleRow) {
            const int32_t pairWidth = width_of(layout) + width_of(kToggleEntry) + 1;
            x = static_cast<float>(kHalfRow - centred(pairWidth)) * kUnit;
            call_game(kDrawSpriteScaled, frameNumber, x, y, kEntryDepth, alpha);
            const float labelEnd = static_cast<float>(width_of(layout) + 1);
            const bool selected = load<int8_t>(kCursor) == entry;
            x = kUnit * labelEnd + x;
            frameNumber = selected ? kToggleOn : kToggleOff;
        } else if (entry == kShiftedRow) {
            x = kUnit * static_cast<float>(centred(kRowWidth - width_of(layout))) + kShiftedExtra;
        } else {
            x = static_cast<float>(centred(kRowWidth - width_of(layout))) * kUnit;
        }
        call_game(kDrawSpriteScaled, frameNumber, x, y, kEntryDepth, alpha);
        y = y + kEntryStep;
    }
}

// menu_fade_reset_begin @0C0A7F8C: starts the menu's fade-in: resets the screen fade, remembers the current
// sub-state in 0C25B764 and advances it.
void menu_fade_reset_begin(ContextPointer context) {
    constexpr uint32_t kScreenFadeReset = 0x0C08F618;   // screen_fade_reset()
    GuestFrame frame(4);   // pr
    call_game(kScreenFadeReset);
    store<uint8_t>(kSavedSubstate, static_cast<uint8_t>(load<int16_t>(MatchContext(context).match_state() + kSubstate)));
    advance_substate(context);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0A78FA, menu_fade_out_step, game::match::menu_fade_out_step)
VS2_GAME_FUNCTION(0x0C0A78C8, menu_fade_out_begin, game::match::menu_fade_out_begin)
VS2_GAME_FUNCTION(0x0C0A6A40, menu_draw_main, game::match::menu_draw_main)
VS2_GAME_FUNCTION(0x0C0A7F8C, menu_fade_reset_begin, game::match::menu_fade_reset_begin)
