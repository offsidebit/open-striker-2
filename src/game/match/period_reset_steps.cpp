// Steps around the start of a period: the reset of the match variables and sound queues before the next step, the
// start-level reset run when the play phase is set, and the countdown that ends a pause (the clock and score
// panels are drawn again, the players restart their state clips).
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kSwitchSides = 0x0C0BD6D4;         // match_switch_sides()
constexpr uint32_t kResetVars = 0x0C11904C;           // match_reset_vars(flag)
constexpr uint32_t kSetStateBytes = 0x0C0C85FA;       // match_set_state_bytes(a, b, c, d)
constexpr uint32_t kSoundCue8 = 0x0C115F4A;           // snd_cue_cmd_8()
constexpr uint32_t kPlaySoundCommand3 = 0x0C116052;   // snd_play_se_command_3(sound)
constexpr uint32_t kPlaySoundCommand2 = 0x0C11603E;   // snd_play_se_command_2(sound)
constexpr uint32_t kShowMessage18404 = 0x0C0E9CE2;    // hud_show_message_18404()
constexpr uint32_t kResetSoundQueues = 0x0C0765CA;    // snd_queues_reset()
constexpr uint32_t kSetPlayPhase = 0x0C0BD8FA;        // match_set_play_phase(phase)
constexpr uint32_t kResetMessageRecord = 0x0C09491E;  // match_reset_message_record(record)
constexpr uint32_t kResetRecordBlock = 0x0C093E5A;    // match_reset_record_block(block)
constexpr uint32_t kStartClassSounds = 0x0C093D5E;    // snd_start_class_sounds(class)
constexpr uint32_t kCheckPosCond = 0x0C093D24;        // match_check_pos_cond()
constexpr uint32_t kClearLayerFlag0 = 0x0C122C3C;     // sprite_layer_clear_flag0_all(layer)
constexpr uint32_t kDrawSideScores = 0x0C0EAB7C;      // hud_draw_side_scores()
constexpr uint32_t kCounterResetCheck = 0x0C0BB2B8;   // match_counter_reset_check()
constexpr uint32_t kClearCornerBox = 0x0C0EB0C2;      // hud_clear_corner_box()
constexpr uint32_t kStartStateClip = 0x0C0E0234;      // player_start_state_clip(player)
constexpr uint32_t kInitStateBlock = 0x0C0ABC8A;      // match_init_state_block()
constexpr uint32_t kCopySideByteToSlot = 0x0C0C84FC;  // match_copy_side_byte_to_slot()
constexpr uint32_t kDrawMatchInfo = 0x0C0E928C;       // hud_draw_match_info()
constexpr uint32_t kDrawSideCount = 0x0C0EADFA;       // hud_draw_side_count()
constexpr uint32_t kDrawTeamScores = 0x0C0AD314;      // hud_draw_team_scores()
constexpr uint32_t kShowTimeBanner = 0x0C0E99A6;      // hud_show_time_banner()
constexpr uint32_t kPanelPlaceSprites = 0x0C09AD32;   // hud_panel_place_sprites(panel)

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
    call_game(kClearLayerFlag0, 0u);
    call_game(kClearLayerFlag0, 1u);
    call_game(kClearLayerFlag0, 5u);
    call_game(kClearCornerBox);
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
            call_game(kSwitchSides);
            store<uint32_t>(match_state(context) + kStateSwitchRequest, 0);
        }
        call_game(kResetVars, 0u);
        const uint32_t last = load<int16_t>(match_state(context) + kStateMode) != 0 ? 0 : 1;
        call_game(kSetStateBytes, 1u, 1u, 1u, last);
        call_game(kSoundCue8);
        call_game(kPlaySoundCommand3, 91u);
        call_game(kShowMessage18404);
        call_game(kResetSoundQueues);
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
            call_game(kStartClassSounds, static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(classByte))));
        };
        const uint32_t phase = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(match_state(context) +
                                                                                         kStatePlayPhase)));
        switch (phase < kPhaseCount ? phase : kPhaseCount) {
            case 0: store<uint32_t>(record, 1); break;
            case 1:
                if (load<int32_t>(record) > 4) {
                    store<uint32_t>(record, 4);
                    call_game(kResetMessageRecord, load<uint32_t>(kMessageRecord));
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
                call_game(kSoundCue8);
                call_game(kPlaySoundCommand2, kSound);
                store<uint32_t>(record, phase == 8 ? 7 : 14);
                break;
            case 10:
            case 14: call_game(kPlaySoundCommand2, kSound); break;
            case 12:
            case 13:
            case 15:
            case 16:
            case 17: call_game(kResetRecordBlock, load<uint32_t>(kRecordBlock)); break;
            case 11:
            case 18:
            case kPhaseCount: call_game(kSoundCue8); break;
            default: break;   // 2, 3, 6 and 19
        }
    }
    tail_call_game(kCheckPosCond);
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
            call_game(kDrawSideScores);
        }
        call_game(kCounterResetCheck);
        const uint32_t timer = match_state(context) + kStateTimer;
        const uint32_t before = load<uint32_t>(timer);
        store<uint32_t>(timer, before - 1);
        if (before == 0) {
            clear_layers_and_corner_box();
            store<uint8_t>(kGoalFlag, 0);
            for (uint32_t offset = 0;;) {
                call_game(kStartStateClip, load<uint32_t>(context.address + kContextPlayers + offset));
                offset += 4;
                if (offset >= 88) break;
                loop_back_edge(0x0C0C0D28);
            }
            if (load<int16_t>(match_state(context) + kStateKind) != kPause) {
                call_game(kSetPlayPhase, 1u);
                call_game(kInitStateBlock);
                store<uint32_t>(kUndoRequest, 1);
                return;
            }
            call_game(kSetPlayPhase, 11u);
            resumed = true;
        } else {
            if (load<int32_t>(match_state(context) + kStateTimer) != kBannerTime) return;
            if (load<int16_t>(match_state(context) + kStateKind) != kPause) return;
            clear_layers_and_corner_box();
            call_game(kDrawMatchInfo);
            call_game(kDrawSideCount);
            call_game(kDrawTeamScores);
            call_game(kShowTimeBanner);
            resumed = false;
        }
    }
    if (resumed) {
        tail_call_game(kCopySideByteToSlot);
    } else {
        tail_call_game(kPanelPlaceSprites, load<uint32_t>(kResumePanel));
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
    constexpr uint32_t kRandFloatAbs = 0x0C10AA1C;        // rand_float_abs() -> 0..1
    constexpr uint32_t kSetDefaultFields = 0x0C0932C6;    // hud_record_set_default_fields(display)
    constexpr uint32_t kDrawSpriteRows = 0x0C08F3F4;      // hud_draw_sprite_17866_rows()
    constexpr uint32_t kClearFields = 0x0C093476;         // hud_clear_fields(display)
    constexpr uint32_t kSetupFormation = 0x0C0FDD30;      // team_setup_formation(team)
    constexpr uint32_t kButton4Free = 0x0C1157E0;         // input_button_4_free(side)
    constexpr uint32_t kButton2Free = 0x0C115842;         // input_button_2_free(side)
    constexpr int32_t kFormationTime = 1440, kSkipTime = 400;
    constexpr uint32_t kContextDisplay = 36, kContextTeams = 76, kContextFirstAway = 240;
    constexpr uint32_t kTeamFirstPlayer = 4, kTeamLastPlayer = 44, kTeamFormationWord = 88;
    constexpr uint32_t kPlayerTeamRecord = 3328, kPlayerX = 1136, kPlayerZ = 1144;
    constexpr uint32_t kRecordFormationWord = 520, kRecordMarkX = 524, kRecordFlag = 23, kRecordMarks = 740;
    const uint32_t ctx = context.address;
    const auto timer = [&] { return load<int32_t>(match_state(context) + kStateTimer); };
    GuestFrame frame(24);   // saved r9..r13 and pr

    if (timer() > kFormationTime) {
        const float random = call_game<float>(kRandFloatAbs);
        if (0x1.1eb85p-4f > random) {   // 0.07 (0x3D8F5C28)
            call_game(kSetDefaultFields, load<uint32_t>(ctx + kContextDisplay));
            call_game(kDrawSpriteRows);
        }
    }
    if (timer() == kFormationTime) {
        call_game(kClearFields, load<uint32_t>(ctx + kContextDisplay));
        call_game(kSetStateBytes, 1u, 0u, 0u, 1u);
        for (uint32_t teamIndex = 0;;) {
            const uint32_t team = load<uint32_t>(ctx + kContextTeams + 4 * teamIndex);
            call_game(kSetupFormation, team);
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
        if (call_game<uint32_t>(kButton4Free, side) != 0 || call_game<uint32_t>(kButton2Free, side) != 0) {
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
