// Step 0 of the pre-kickoff window (phase 10, steps at 0C13A0E8 indexed by the match state's s16 +0x14; see
// match_calls.cpp), run on the match controller: shows the clock, the score panel and the side rows, queues the
// kicking side's sound sequence and moves on to step 1.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"

namespace vs2::game::match {

// Clears 0C29E16E; while the display record's byte +173 is clear, sets its byte +172 to 2 and applies the
// display's clock (+168) and state step; sets the four match state bytes to 1; in phase 3 also redraws the score
// panel. Then updates the side balances and the motion record (+28), and in phase 3 draws the side rows (centred
// in an 80-unit row) and scores. When the setup entry of the side whose turn it is (controller +4, word +14752)
// has its byte +24 set, resets the sound queues and pushes the side's sequence to both. Finally a 900-frame timer
// and the next step of the window, as a tail call.
void pre_kickoff_show_panels(ContextPointer context) {
    constexpr uint32_t kClearedByte = 0x0C29E16E;
    constexpr uint32_t kApplyClock = 0x0C09311C;         // hud_display_apply_clock(display, clock)
    constexpr uint32_t kDisplayStep = 0x0C093C18;        // hud_display_state_step(display)
    constexpr uint32_t kSetStateBytes = 0x0C0C85FA;      // match_set_state_bytes(a, b, c, d)
    constexpr uint32_t kUpdatePanel = 0x0C09AACE;        // hud_update_panel(panel), on the context
    constexpr uint32_t kScorePanel = 0x0C2E4974;         // u32: the score panel record
    constexpr uint32_t kUpdateBalances = 0x0C0ACBC0;     // match_update_side_balances(), on the context
    constexpr uint32_t kMotionRecordStep = 0x0C0B9DA8;   // motion_record_update_state(record), on the context
    constexpr uint32_t kDrawSideRows = 0x0C0E97CA;       // hud_draw_side_rows(x, first y, second y)
    constexpr uint32_t kDrawSideScores = 0x0C0EAB7C;     // hud_draw_side_scores(), on the context
    constexpr uint32_t kRowLayout = 0x0C1A3D94;          // layout entry, +4 width
    constexpr uint32_t kResetQueues = 0x0C0765CA;        // snd_queues_reset()
    constexpr uint32_t kPushBytes = 0x0C076600;          // snd_queue_push_bytes(queue, count, value)
    constexpr uint32_t kWindowSteps = 0x0C13A0E8;        // code address per step
    constexpr uint32_t kDisplayShown = 173, kDisplayMode = 172, kDisplayClock = 168;
    constexpr uint32_t kContextDisplay = 36, kContextMotionRecord = 28, kContextTurn = 4, kContextSetup = 12;
    constexpr uint32_t kTurnSide = 14752, kSetupEntries = 36, kSetupEntryBytes = 36, kEntryKicks = 24;
    constexpr uint32_t kStatePhase = 4, kStateWindowStep = 20, kStateWindowTimer = 32;
    constexpr int16_t kMatchPhase = 3;
    constexpr int32_t kRowWidth = 80;
    constexpr uint32_t kFirstRowY = 14, kSecondRowY = 30;
    constexpr int32_t kWindowFrames = 900;
    const auto display = [context] { return load<uint32_t>(context.address + kContextDisplay); };
    const auto state = [context] { return MatchContext(context).match_state(); };
    {
        GuestFrame frame(28);   // saved r9..r13 and pr; a local
        store<uint8_t>(kClearedByte, 0);
        if (load<int8_t>(display() + kDisplayShown) == 0) {
            store<uint8_t>(display() + kDisplayMode, 2);
            store<uint32_t>(frame[0], display());
            call_game(kApplyClock, load<uint32_t>(frame[0]), load<uint32_t>(load<uint32_t>(frame[0]) + kDisplayClock));
            call_game(kDisplayStep, display());
        }
        call_game(kSetStateBytes, 1u, 1u, 1u, 1u);
        if (load<int16_t>(state() + kStatePhase) == kMatchPhase) call_game(kUpdatePanel, load<uint32_t>(kScorePanel));
        call_game(kUpdateBalances);
        call_game(kMotionRecordStep, load<uint32_t>(context.address + kContextMotionRecord));
        if (load<int16_t>(state() + kStatePhase) == kMatchPhase) {
            const int32_t free = kRowWidth - static_cast<int32_t>(load<uint8_t>(kRowLayout + 4));
            call_game(kDrawSideRows, free / 2, kFirstRowY, kSecondRowY);
            call_game(kDrawSideScores);
        }

        const uint32_t side = load<uint32_t>(load<uint32_t>(context.address + kContextTurn) + kTurnSide);
        const uint32_t entry =
            load<uint32_t>(context.address + kContextSetup) + kSetupEntries + kSetupEntryBytes * side;
        if (load<int8_t>(entry + kEntryKicks) != 0) {
            // The side's codes in the sequences of queue 0 and queue 1, and the sequences: after an opening byte,
            // seven notes per queue, alternating between the queues, each note ~(mask | code) followed by 15 zero
            // bytes.
            const uint32_t codes[2] = {side == 0 ? 0u : 2u, side == 0 ? 4u : 6u};
            constexpr int32_t kNoteMasks[7][2] = {{-8, -8}, {8, -8}, {0, 8}, {80, 0}, {-88, 80}, {-8, -88}, {-8, -8}};
            constexpr uint32_t kRestBytes = 15;
            const auto push = [](uint32_t queue, uint32_t count, uint32_t value) {
                call_game(kPushBytes, queue, count, value);
            };
            call_game(kResetQueues);
            // The opening byte goes to queue 0 as a word and, read back from the stack, to queue 1 as a signed byte.
            const uint32_t opening = ~((side << 4) | static_cast<uint32_t>(-55));
            store<uint8_t>(frame[0], static_cast<uint8_t>(opening));
            push(0, 1, opening);
            push(1, 1, static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(frame[0]))));
            for (const auto& masks : kNoteMasks) {
                for (uint32_t queue = 0; queue < 2; ++queue) {
                    push(queue, 1, ~(static_cast<uint32_t>(masks[queue]) | codes[queue]));
                    push(queue, kRestBytes, 0);
                }
            }
        }
    }
    store<int32_t>(state() + kStateWindowTimer, kWindowFrames);
    store<int16_t>(state() + kStateWindowStep, static_cast<int16_t>(load<int16_t>(state() + kStateWindowStep) + 1));
    const int32_t next = load<int16_t>(state() + kStateWindowStep);
    tail_call_game(load<uint32_t>(kWindowSteps + 4 * static_cast<uint32_t>(next)));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C0A88, match_pre_kickoff_show_panels, game::match::pre_kickoff_show_panels)
