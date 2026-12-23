// Steps around the start of a period: the reset of the match variables and sound queues before the next step, the
// start-level reset run when the play phase is set, and the countdown that ends a pause (the clock and score
// panels are drawn again, the players restart their state clips).
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "input/functions.h"
#include "match/functions.h"
#include "match_record.h"
#include "player/functions.h"
#include "player/team/functions.h"
#include "sound/functions.h"

namespace vs2::game::match {
namespace {

// Fields of the match state.
constexpr uint32_t kStateKind = 4;            // s16: 3 = the pause between periods
constexpr uint32_t kStateMode = 8;            // s16
constexpr uint32_t kStatePlayPhase = 16;      // s16
constexpr uint32_t kStatePreviousPhase = 18;  // s16
constexpr uint32_t kStateStep = 20;           // s16
constexpr uint32_t kStateTimer = 32;          // word
constexpr uint32_t kStateSwitchRequest = 84;  // word: 1 = switch sides

constexpr uint32_t kContextClassByte = 32;    // word of the match context: address of the class byte
constexpr uint32_t kContextPlayers = 196;     // 22 words

constexpr uint32_t kSideToggle = 0x0C25B780;        // word: 1 = switch sides as well
constexpr uint32_t kMessageRecord = 0x0C2E2060;     // word: the current message record
constexpr uint32_t kRecordBlock = 0x0C2E208C;       // word: the block match_reset_record_block resets
constexpr uint32_t kUndoRequest = 0x0C2DCEBC;       // word
constexpr uint32_t kGoalFlag = 0x0C29E16E;          // byte
constexpr uint32_t kResumePanel = 0x0C2E4974;       // word: the panel placed when play resumes
constexpr uint32_t kQueuesResetFlag = 0x0C345FA6;   // byte

uint32_t match_state(ContextPointer context) { return MatchContext(context).match_state(); }

void clear_layers_and_corner_box() {
    call::sprite_layer_clear_flag0_all(0u);
    call::sprite_layer_clear_flag0_all(1u);
    call::sprite_layer_clear_flag0_all(5u);
    call::hud_clear_corner_box();
}

}  // namespace

// match_reset_vars_and_queues @0C0C74FC: switches sides when the state or the toggle word asks for it, resets the
// match variables, sets the state bytes (1, 1, 1 and 0 outside mode 0, 1 otherwise), stops cue 8, plays sound 91,
// shows message 18404, resets the sound queues, sets the timer to 180 and runs the next step of the table at
// 0C13A2A8; then sets the byte at 0C345FA6.
void reset_vars_and_queues(ContextPointer context) {
    constexpr uint32_t kStepHandlers = 0x0C13A2A8;
    {
        GuestFrame frame(4);   // saved pr
        if (load<uint32_t>(match_state(context) + kStateSwitchRequest) == 1 || load<uint32_t>(kSideToggle) == 1) {
            call::match_switch_sides();
            store<uint32_t>(match_state(context) + kStateSwitchRequest, 0);
        }
        call::match_reset_vars(0u);
        const uint32_t last = load<int16_t>(match_state(context) + kStateMode) != 0 ? 0 : 1;
        call::match_set_state_bytes(1u, 1u, 1u, last);
        call::snd_cue_cmd_8();
        call::snd_play_se_command_3(91u);
        call::hud_show_message_18404();
        call::snd_queues_reset();
        store<uint32_t>(match_state(context) + kStateTimer, 180);
        const uint32_t step = match_state(context) + kStateStep;
        store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + 1));
        const int32_t next = load<int16_t>(match_state(context) + kStateStep);
        call_game(load<uint32_t>(kStepHandlers + 4 * static_cast<uint32_t>(next)));
    }
    store<uint8_t>(kQueuesResetFlag, 1);
}

// match_start_level_reset @0C093F68: the part of match_set_play_phase that depends on the new play phase, on the
// message record `record`: phase 0 marks it 1; phase 1 caps it at 4 (resetting the current message record when it was
// above) and starts the class sounds; phases 4, 5 and 7 after phase 11 mark it 3, give the current message record
// 900 at +12 and +16, clear the record's +4, +8, +16 and +32 and start the class sounds; phases 8 and 9 stop cue 8,
// play sound 315 and mark it 7 / 14; 10 and 14 play sound 315; 11, 18 and any phase past 19 stop cue 8; 12, 13 and
// 15..17 reset the record block. Then goes on with match_check_pos_cond (a tail jump).
void start_level_reset(ContextPointer context, uint32_t record) {
    constexpr uint32_t kSound = 315;
    constexpr uint32_t kPhaseCount = 20;
    {
        GuestFrame frame(24);   // saved r9..r13 and pr
        const auto start_class_sounds = [&] {
            const uint32_t classByte = load<uint32_t>(context.address + kContextClassByte);
            call::snd_start_class_sounds(static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(classByte))));
        };
        const uint32_t phase = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(match_state(context) +
                                                                                         kStatePlayPhase)));
        switch (phase < kPhaseCount ? phase : kPhaseCount) {
            case 0: store<uint32_t>(record, 1); break;
            case 1:
                if (load<int32_t>(record) > 4) {
                    store<uint32_t>(record, 4);
                    call::match_reset_message_record(load<uint32_t>(kMessageRecord));
                }
                start_class_sounds();
                break;
            case 4:
            case 5:
            case 7:
                if (load<int16_t>(match_state(context) + kStatePreviousPhase) != 11) break;
                store<uint32_t>(record, 3);
                store<uint32_t>(load<uint32_t>(kMessageRecord) + 12, 900);
                store<uint32_t>(load<uint32_t>(kMessageRecord) + 16, 900);
                store<uint32_t>(record + 32, 0);
                store<uint32_t>(record + 4, 0);
                store<uint32_t>(record + 8, 0);
                store<uint32_t>(record + 16, 0);
                start_class_sounds();
                break;
            case 8:
            case 9:
                call::snd_cue_cmd_8();
                call::snd_play_se_command_2(kSound);
                store<uint32_t>(record, phase == 8 ? 7 : 14);
                break;
            case 10:
            case 14: call::snd_play_se_command_2(kSound); break;
            case 12:
            case 13:
            case 15:
            case 16:
            case 17: call::match_reset_record_block(load<uint32_t>(kRecordBlock)); break;
            case 11:
            case 18:
            case kPhaseCount: call::snd_cue_cmd_8(); break;
            default: break;   // 2, 3, 6 and 19
        }
    }
    call::match_check_pos_cond.tail();
}

// match_reset_counters_and_hud_scores @0C0C0CD8: the countdown of the pause between periods. In the pause, while the
// timer is above 780, the side scores are drawn; then match_counter_reset_check runs and the timer counts down. When
// it was 0: the sprite layers 0, 1, 5 and the corner box are cleared, the goal flag reset and all 22 players restart
// their state clip; in the pause the play phase becomes 11 and match_copy_side_byte_to_slot follows (a tail jump),
// otherwise it becomes 1, the state block is initialised and the undo request set. When the timer has just reached
// 780 in the pause, the match info, side count, team scores and time banner are drawn and the resume panel is placed
// (a tail jump to hud_panel_place_sprites).
void reset_counters_and_hud_scores(ContextPointer context) {
    constexpr int32_t kBannerTime = 780;
    constexpr int16_t kPause = 3;
    bool resumed;   // which tail jump follows: match_copy_side_byte_to_slot or hud_panel_place_sprites
    {
        GuestFrame frame(16);   // saved r11..r13 and pr
        const uint32_t state = match_state(context);
        if (load<int16_t>(state + kStateKind) == kPause && load<int32_t>(state + kStateTimer) > kBannerTime) {
            call::hud_draw_side_scores();
        }
        call::match_counter_reset_check();
        const uint32_t timer = match_state(context) + kStateTimer;
        const uint32_t before = load<uint32_t>(timer);
        store<uint32_t>(timer, before - 1);
        if (before == 0) {
            clear_layers_and_corner_box();
            store<uint8_t>(kGoalFlag, 0);
            for (uint32_t offset = 0;;) {
                call::player_start_state_clip(load<uint32_t>(context.address + kContextPlayers + offset));
                offset += 4;
                if (offset >= 88) break;
                loop_back_edge(0x0C0C0D28);
            }
            if (load<int16_t>(match_state(context) + kStateKind) != kPause) {
                call::match_set_play_phase(1u);
                call::match_init_state_block();
                store<uint32_t>(kUndoRequest, 1);
                return;
            }
            call::match_set_play_phase(11u);
            resumed = true;
        } else {
            if (load<int32_t>(match_state(context) + kStateTimer) != kBannerTime) return;
            if (load<int16_t>(match_state(context) + kStateKind) != kPause) return;
            clear_layers_and_corner_box();
            call::hud_draw_match_info();
            call::hud_draw_side_count();
            call::hud_draw_team_scores();
            call::hud_show_time_banner();
            resumed = false;
        }
    }
    if (resumed) {
        call::match_copy_side_byte_to_slot.tail();
    } else {
        call::hud_panel_place_sprites.tail(load<uint32_t>(kResumePanel));
    }
}

// match_reset_default_fields_and_formation @0C0C47AC (the step at 0C13A224): above timer 1440 the display's default
// fields and the sprite rows are drawn at random (7 percent of frames); at 1440 the display fields are cleared, the
// state bytes set to 1, 0, 0, 1 and both teams' formations set up, every player of a team taking the team's +88 word
// into its team record's +520. Every frame, the team records' byte +23 of 1 is cleared and their +740 / +741 when the
// player stands more than 3 away from the centre on either axis; the first players of both teams get +524 = -50 and
// 50. Below 400 the screen ends (timer 0) when the side's button 4 or 2 is free in a match of a kind other than 0 and
// 4. The timer counts down and the step goes on when it was 0.
void reset_default_fields_and_formation(ContextPointer context) {
    constexpr int32_t kFormationTime = 1440, kSkipTime = 400;
    constexpr uint32_t kContextDisplay = 36, kContextTeams = 76, kContextFirstAway = 240;
    constexpr uint32_t kTeamFirstPlayer = 4, kTeamLastPlayer = 44, kTeamFormationWord = 88;
    constexpr uint32_t kPlayerTeamRecord = 3328, kPlayerX = 1136, kPlayerZ = 1144;
    constexpr uint32_t kRecordFormationWord = 520, kRecordMarkX = 524, kRecordFlag = 23, kRecordMarks = 740;
    const uint32_t ctx = context.address;
    const auto timer = [&] { return load<int32_t>(match_state(context) + kStateTimer); };
    GuestFrame frame(24);   // saved r9..r13 and pr

    if (timer() > kFormationTime) {
        const float random = call::rand_float_abs();
        if (0x1.1eb85p-4f > random) {   // 0.07 (0x3D8F5C28)
            call::hud_record_set_default_fields(load<uint32_t>(ctx + kContextDisplay));
            call::hud_draw_sprite_17866_rows();
        }
    }
    if (timer() == kFormationTime) {
        call::hud_clear_fields(load<uint32_t>(ctx + kContextDisplay));
        call::match_set_state_bytes(1u, 0u, 0u, 1u);
        for (uint32_t teamIndex = 0;;) {
            const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * teamIndex);
            call::team_setup_formation(team);
            // A loop tested at its foot, entered at the test: the safe point comes before every pass.
            for (int32_t index = load<int32_t>(team + kTeamFirstPlayer);;) {
                if (index > load<int32_t>(team + kTeamLastPlayer)) break;
                loop_back_edge(0x0C0C483C);
                const uint32_t player = load<uint32_t>(ctx + kContextPlayers + 4 * static_cast<uint32_t>(index));
                ++index;
                store<uint32_t>(load<uint32_t>(player + kPlayerTeamRecord) + kRecordFormationWord,
                                load<uint32_t>(team + kTeamFormationWord));
            }
            if (++teamIndex >= 2) break;
            loop_back_edge(0x0C0C4800);
        }
    }

    constexpr float kNearCentre = 3.0f;
    for (uint32_t offset = 0;;) {
        const uint32_t player = load<uint32_t>(ctx + kContextPlayers + offset);
        const uint32_t record = load<uint32_t>(player + kPlayerTeamRecord);
        if (load<uint8_t>(record + kRecordFlag) == 1) store<uint8_t>(record + kRecordFlag, 0);
        if (std::fabs(load<float>(load<uint32_t>(ctx + kContextPlayers + offset) + kPlayerX)) > kNearCentre ||
            std::fabs(load<float>(load<uint32_t>(ctx + kContextPlayers + offset) + kPlayerZ)) > kNearCentre) {
            store<uint8_t>(record + kRecordMarks, 0);
            store<uint8_t>(record + kRecordMarks + 1, 0);
        }
        offset += 4;
        if (offset >= 88) break;
        loop_back_edge(0x0C0C486E);
    }
    store<float>(load<uint32_t>(load<uint32_t>(ctx + kContextPlayers) + kPlayerTeamRecord) + kRecordMarkX, -50.0f);
    store<float>(load<uint32_t>(load<uint32_t>(ctx + kContextFirstAway) + kPlayerTeamRecord) + kRecordMarkX, 50.0f);

    const uint32_t record = load<uint32_t>(ctx + 0x0C);
    const uint32_t side = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + 10)));
    if (!(timer() >= kSkipTime) && load<uint8_t>(record + 11) != 4 && load<int8_t>(record + 11) != 0) {
        if (static_cast<uint32_t>(call::input_button_4_free(side)) != 0 || static_cast<uint32_t>(call::input_button_2_free(side)) != 0) {
            store<uint32_t>(match_state(context) + kStateTimer, 0);
        }
    }
    const uint32_t timerWord = match_state(context) + kStateTimer;
    const uint32_t before = load<uint32_t>(timerWord);
    store<uint32_t>(timerWord, before - 1);
    if (before == 0) {
        const uint32_t step = match_state(context) + kStateStep;
        store<int16_t>(step, static_cast<int16_t>(load<int16_t>(step) + 1));
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C74FC, match_reset_vars_and_queues, game::match::reset_vars_and_queues)
VS2_GAME_FUNCTION(0x0C093F68, match_start_level_reset, game::match::start_level_reset)
VS2_GAME_FUNCTION(0x0C0C0CD8, match_reset_counters_and_hud_scores, game::match::reset_counters_and_hud_scores)
VS2_GAME_FUNCTION(0x0C0C47AC, match_reset_default_fields_and_formation, game::match::reset_default_fields_and_formation)
