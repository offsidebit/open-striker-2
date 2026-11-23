// Per-side button checks of the match controller (pad mapping: pad.h).
#include <cstdint>

#include "abi.h"
#include "libc/runtime.h"
#include "guest.h"
#include "match_record.h"
#include "pad.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kPlaySoundEffect = 0x0C11603E;    // snd_play_se_command_2(effect)
constexpr uint32_t kSidePressed = 0x0C25B768;        // u32 per side: 1 when its buttons were pressed
constexpr uint32_t kSideCount = 2;
constexpr uint32_t kPressSoundA = 282, kPressSoundB = 283;

// Kick-off confirmation (match_check_kickoff_press).
constexpr uint32_t kReturnStub = 0x0C09A954;          // util_return_stub()
constexpr uint32_t kConfirmSide = 0x0C09A71C;         // (side): confirmation sounds and HUD for a side
constexpr uint32_t kSetNameChar = 0x0C107966;         // hud_set_name_char(entry, side)
constexpr uint32_t kNameEntry = 0x0C2E48E0;           // u32 argument for hud_set_name_char
constexpr uint32_t kResetStepHud = 0x0C0E9D1C;        // ()
constexpr uint32_t kSetPhase = 0x0C0BD8FA;            // match_set_play_phase(phase)
constexpr uint32_t kSoundRingPush = 0x0C076600;       // (channel, count, value)
constexpr uint32_t kPaused = 0x0C2D82B0;              // s16: nonzero while paused
constexpr uint32_t kOptions = 0x0C2E1F84;             // three u32 words tested before accepting input
constexpr uint32_t kNetsActive = 0x0C29E120;          // u32, cleared when the restart is confirmed
constexpr uint32_t kWorldGoalSide = 0x39A0;           // world (+4 of the controller): side that scored
constexpr int16_t kPhaseRestart = 18;

// Match state fields (the controller's +0x34 record).
constexpr uint32_t kStateBusy = 0x08;                 // s16, nonzero: no input
constexpr uint32_t kStateStep = 0x0A;                 // s16: 0 entry, 1 confirm, 2 restart
constexpr uint32_t kStateCount = 0x0E;                // s16
constexpr uint32_t kStatePhase = 0x10;                // s16
constexpr uint32_t kStateTimer = 0x1C;                // u32

uint32_t match_state(ContextPointer context) { return load<uint32_t>(context.address + 0x34); }
int16_t state_field(ContextPointer context, uint32_t offset) { return load<int16_t>(match_state(context) + offset); }

}  // namespace

// match_check_side_buttons: for each side, clears its "pressed" flag and, when one of its
// pad's mapped buttons is down, sets it and plays the two confirmation
// sounds. Returns 1 when any side pressed, else 0.
int32_t check_side_buttons(ContextPointer context) {
    SavedMacl savedMacl;    // the original pushes MACL around its multiplications and calls
    // Saved r8..r13, pr and MACL.
    GuestFrame frame(32);
    int32_t anyPressed = 0;
    for (uint32_t side = 0; side < kSideCount; ++side) {
        const uint32_t flag = kSidePressed + 4 * side;
        store<uint32_t>(flag, 0);
        if (side_pressed_confirm(context, side)) {
            store<uint32_t>(flag, 1);
            call_game(kPlaySoundEffect, kPressSoundA);
            call_game(kPlaySoundEffect, kPressSoundB);
            anyPressed = 1;
        }
    }
    return anyPressed;
}

// match_check_kickoff_press: on the kick-off / restart screens, a press by the side not
// on the ball (the match record's current slot) advances the screen: step 0
// confirms (and, from the second count on, enters a name character and
// starts a 1200-frame timer), step 1 moves to count 4 with a 65-frame timer,
// step 2 restarts the match (phase 18) unless the phase forbids it or - after
// a goal in phases 10/11 with mode 2 - the side on the ball did not score.
// Steps 1 and 2 end by pushing two byte runs on the side's sound ring.
void check_kickoff_press(ContextPointer context) {
    enum class Then { Return, ConfirmOther, PushSoundRuns };
    Then then = Then::Return;
    uint32_t other = 0;
    int32_t side = 0;
    {
        SavedMacl savedMacl;    // MACL is pushed on entry and popped before the tail calls
        // Saved r11..r13, pr and MACL.
        GuestFrame frame(20);
        const int16_t entryStep = state_field(context, kStateStep);
        if (MatchRecord(context).mode() == 1) return;
        if (state_field(context, kStateBusy) != 0) return;
        if (state_field(context, kStateCount) == 0 && (entryStep == 0 || entryStep == 1 || entryStep == 2)) return;
        if (load<int16_t>(kPaused) != 0) return;
        if (load<uint32_t>(kOptions + 8) != 0) return;
        if (load<uint32_t>(kOptions + 4) != 0) return;
        if (load<uint32_t>(kOptions) == 2) return;
        if (load<uint32_t>(kOptions) == 0) return;
        call_game(kReturnStub);

        other = MatchRecord(context).current_slot() == 0 ? 1 : 0;
        if (!side_pressed_confirm(context, other)) return;
        side = MatchRecord(context).current_slot();

        switch (state_field(context, kStateStep)) {
            case 0:
                if (state_field(context, kStateCount) >= 2) {
                    call_game(kSetNameChar, load<uint32_t>(kNameEntry), other);
                    store<uint32_t>(match_state(context) + kStateTimer, 1200);
                    store<int16_t>(match_state(context) + kStateCount, 2);
                }
                then = Then::ConfirmOther;
                break;
            case 1:
                call_game(kResetStepHud);
                store<int16_t>(match_state(context) + kStateCount, 4);
                store<uint32_t>(match_state(context) + kStateTimer, 65);
                call_game(kConfirmSide, other);
                then = Then::PushSoundRuns;
                break;
            case 2: {
                const int16_t phase = state_field(context, kStatePhase);
                if (phase == 14 || phase == 15 || phase == 16 || phase == 17 || phase == 13 || phase == 19) return;
                if (phase == 10 || phase == 11) {
                    const MatchRecord record(context);
                    if (load<uint8_t>(record.address() + 0x09) == 2 &&    // u8 +0x09: a second mode byte
                        load<int32_t>(load<uint32_t>(context.address + 4) + kWorldGoalSide) != record.current_slot()) {
                        return;
                    }
                }
                call_game(kResetStepHud);
                call_game(kSetPhase, kPhaseRestart);
                call_game(kConfirmSide, other);
                store<uint32_t>(kNetsActive, 0);
                then = Then::PushSoundRuns;
                break;
            }
            default: return;
        }
        if (then == Then::PushSoundRuns) {
            const uint32_t sideBit = static_cast<uint32_t>(side) << 4;
            call_game(kSoundRingPush, side, 40, ~(static_cast<uint32_t>(-55) | sideBit));
        }
    }
    if (then == Then::ConfirmOther) {
        tail_call_game(kConfirmSide, other);
    } else if (then == Then::PushSoundRuns) {
        const uint32_t sideBit = static_cast<uint32_t>(side) << 4;
        tail_call_game(kSoundRingPush, side, 1, ~(static_cast<uint32_t>(-23) | sideBit));
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C09A794, match_check_kickoff_press, game::match::check_kickoff_press)
VS2_GAME_FUNCTION(0x0C0A8462, match_check_side_buttons, game::match::check_side_buttons)
