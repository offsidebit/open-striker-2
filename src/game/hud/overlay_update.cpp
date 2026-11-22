// hud_overlay_update: the per-frame step of the overlay record at 0C2D8198. Its byte at +282 is a small state
// (0 idle, 1 and 2 waiting for a confirm, anything else reset) and its halfword at +280 collects button
// bits. What the two buttons (bit 6 = 64 and bit 7 = 128, which must both be set to confirm) stand for in
// the game is not established, so they are named by their bit values.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sh4ctx.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kOverlay = 0x0C2D8198;
constexpr uint32_t kButtons = 280;                 // overlay: u16 button bits
constexpr uint32_t kStage = 282;                   // overlay: u8 state
constexpr uint32_t kPointerRecord = 0x0C2E2060;    // u32 pointer to a record with timers at +12 and +16
constexpr uint32_t kBlock0248 = 0x0C2C0248;        // two u32 cleared by stage 1
constexpr uint32_t kRequestFlag = 0x0C25B77C;      // u32 cleared when the match state's +84 is 1
constexpr uint32_t kFlag345FA5 = 0x0C345FA5;       // u8 set when leaving stage 2 from phase 3
constexpr uint32_t kReleaseTable = 0x0C165254;     // u32 per group index
constexpr uint32_t kReleaseIndex = 0x0C2DCEB8;     // u32 index into that table

constexpr uint32_t kBit64 = 64, kBit128 = 128;
constexpr uint32_t kClearedMask = 0xFFF9;          // stage 0 clears bits 1 and 2
constexpr int32_t kTimerValue = 900;
constexpr int32_t kConfirmedPhase = 3;
constexpr int32_t kStage2Phase = 11;
constexpr int32_t kStage1Group = 10;
constexpr uint32_t kSoundIdle = 297, kSoundOther = 289;   // effect played at the end

constexpr uint32_t kReleaseGroup = 0x0C0EC45C;     // asset_group_release_all(group)
constexpr uint32_t kResetBanners = 0x0C09A9AA;     // hud_reset_banners()
constexpr uint32_t kRandomizeTimer = 0x0C0AD42A;   // match_randomize_timer()
constexpr uint32_t kInitStateBlock = 0x0C0ABC8A;   // match_init_state_block()
constexpr uint32_t kInitAfterRestart = 0x0C0ABD80; // match_begin_side_turn(value)
constexpr uint32_t kSetPhase = 0x0C0A4A48;         // match_set_phase(phase)
constexpr uint32_t kPrepareRestart = 0x0C0BD6D4;   // match_switch_sides()
constexpr uint32_t kPlaySoundEffect = 0x0C11603E;  // snd_play_se_command_2(effect)
constexpr uint32_t kMatchSelector = 84;            // match state: s32

}  // namespace

// hud_overlay_update @0C11397E: per stage of the overlay (byte +282):
//   0  clears bits 1 and 2 of the buttons and sets the two timers of the record at 0C2E2060 (when there
//      is one) to 900, then plays effect 297;
//   1  needs bits 64 and 128 both set to go on, otherwise toggles bit 64 and plays effect 289. Going on
//      releases the banners and asset groups, restarts the match state (phase 3) and clears the stage and
//      buttons, then plays 297;
//   2  likewise needs both bits; clears stage and buttons, resets the banners and switches the phase to
//      11 (setting the flag at 0C345FA5 first when the phase is 3), then plays 297;
//   other  clears the stage and plays 289.
// The effect is started by a tail call.
void overlay_update(ContextPointer context) {
    const auto state = [&context]() { return load<uint32_t>(context.address + 0x34); };
    uint32_t effect;
    {
        GuestFrame frame(16);    // r13, r12, pr and a local
        const uint32_t stage = load<uint8_t>(kOverlay + kStage);
        effect = kSoundIdle;
        const auto both_pressed = [] {
            const uint32_t buttons = load<uint16_t>(kOverlay + kButtons);
            return (buttons & kBit64) != 0 && (buttons & kBit128) != 0;
        };
        const auto toggle_and_beep = [&effect] {
            store<uint16_t>(kOverlay + kButtons, static_cast<uint16_t>(load<int16_t>(kOverlay + kButtons) ^ kBit64));
            effect = kSoundOther;
        };
        if (stage == 0) {
            store<uint16_t>(kOverlay + kButtons,
                            static_cast<uint16_t>(load<int16_t>(kOverlay + kButtons) & kClearedMask));
            if (load<uint32_t>(kPointerRecord) != 0) {
                store<int32_t>(load<uint32_t>(kPointerRecord) + 12, kTimerValue);
                store<int32_t>(load<uint32_t>(kPointerRecord) + 16, kTimerValue);
            }
        } else if (stage == 1) {
            if (!both_pressed()) {
                toggle_and_beep();
            } else {
                if (load<int32_t>(state() + kMatchSelector) == 1) {
                    call_game(kPrepareRestart);
                    store<int32_t>(state() + kMatchSelector, 0);
                    store<int32_t>(kRequestFlag, 0);
                }
                const int32_t restartValue = load<int8_t>(load<uint32_t>(context.address + 12) + 10);
                store<int32_t>(kBlock0248, 0);
                store<int32_t>(kBlock0248 + 4, 0);
                call_game(kResetBanners);
                call_game(kReleaseGroup, static_cast<uint32_t>(kStage1Group));
                call_game(kReleaseGroup, load<uint32_t>(kReleaseTable + 4 * load<uint32_t>(kReleaseIndex)));
                call_game(kRandomizeTimer);
                call_game(kInitStateBlock);
                call_game(kInitAfterRestart, static_cast<uint32_t>(restartValue));
                call_game(kSetPhase, static_cast<uint32_t>(kConfirmedPhase));
                store<int16_t>(state() + 6, 0);
                store<int16_t>(kOverlay + kButtons, 0);
                store<uint8_t>(kOverlay + kStage, 0);
            }
        } else if (stage == 2) {
            if (!both_pressed()) {
                toggle_and_beep();
            } else {
                store<uint8_t>(kOverlay + kStage, 0);
                store<int16_t>(kOverlay + kButtons, 0);
                call_game(kResetBanners);
                if (load<int16_t>(state() + 4) == kConfirmedPhase) store<uint8_t>(kFlag345FA5, 1);
                call_game(kSetPhase, static_cast<uint32_t>(kStage2Phase));
            }
        } else {
            store<uint8_t>(kOverlay + kStage, 0);
            effect = kSoundOther;
        }
    }
    tail_call_game(kPlaySoundEffect, effect);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C11397E, hud_overlay_update, game::hud::overlay_update)
