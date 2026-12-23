// Setting play up again: after a stoppage the match state's sub-state (+0x10)
// tells which situation play restarts from (1 and 3, 4, 5, 7, 8, 9 have their
// own player set-up, an AI event set-up and, all but 1, a sound effect). The
// teams and their players are reset, the replay capture starts afresh and the
// per-team and per-player steps run once so the restart begins from a
// consistent state.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "match/functions.h"
#include "match_record.h"
#include "player/ai/functions.h"
#include "player/ball/functions.h"
#include "player/events/functions.h"
#include "player/functions.h"
#include "player/motion/functions.h"
#include "player/team/functions.h"
#include "sound/functions.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kResetPlayer = 0x0C0E537E;           // player_reset_full(ai, slot)

// Controller records.
constexpr uint32_t kContextWorld = 0x04, kContextRecord8 = 0x08, kContextRecord10 = 0x10;
constexpr uint32_t kContextRecord14 = 0x14, kContextSides = 0x18, kContextRecord1C = 0x1C;
constexpr uint32_t kContextTeams = 0x4C;                // two team records
constexpr uint32_t kContextChoiceRecords = 0x64;        // one record per team
constexpr uint32_t kRecord8Word112 = 112, kRecord8Word120 = 120;
constexpr uint32_t kSidesFirst = 8, kSidesSecond = 9;   // u8 team indices of the sides record
constexpr uint32_t kSidesFocusPlayer = 796;             // word of the sides record's first record
constexpr uint32_t kTeamPlayers = 4, kTeamPlayersEnd = 48;   // eleven player numbers
constexpr uint32_t kTeamWord120 = 120;
constexpr uint32_t kPlayerSlot = 12;                    // s8
constexpr uint32_t kStateMode = 0x04, kStateSubstate = 0x10, kStateWord12 = 0x12;

constexpr int16_t kModeReacting = 3;

uint32_t team(ContextPointer context, uint32_t index) {
    return load<uint32_t>(context.address + kContextTeams + 4 * index);
}

// The AI record (+0xD00) of the player with number `number`.
uint32_t player_ai(ContextPointer context, uint32_t number) {
    return load<uint32_t>(MatchContext(context).player(number) + 0xD00);
}

// The restarts announced with a sound effect.
bool restart_with_effect(int16_t substate) {
    return substate == 3 || substate == 4 || substate == 5 || substate == 7 || substate == 8 || substate == 9;
}

}  // namespace

// match_setup_restart: sets play up again for the restart the sub-state names.
void setup_restart(ContextPointer context) {
    const MatchContext match(context);
    const auto record = [&](uint32_t offset) { return load<uint32_t>(context.address + offset); };
    const auto substate = [&] { return load<int16_t>(match.match_state() + kStateSubstate); };

    {
        // Saved r8..r13 and pr.
        GuestFrame frame(28);
        store<uint32_t>(record(kContextRecord8) + kRecord8Word112, 2);
        store<int32_t>(record(kContextRecord8) + kRecord8Word120, -2);
        call::replay_begin();

        if (load<int16_t>(match.match_state() + kStateWord12) != 0) {
            for (uint32_t side = 0; side < 2; ++side) {
                const uint32_t teamRecord = team(context, side);
                call::team_reset_markers(teamRecord);
                for (uint32_t entry = teamRecord + kTeamPlayers; entry < teamRecord + kTeamPlayersEnd; entry += 4) {
                    const uint32_t player = match.player(load<uint32_t>(entry));
                    call::player_pose_record_init(player);
                    call_game(kResetPlayer, load<uint32_t>(player + 0xD00),
                              static_cast<int32_t>(load<int8_t>(player + kPlayerSlot)));
                }
            }
        }
        call::slot_reset_ids(record(kContextSides));
        call::player_start_block_action(record(kContextRecord8));

        for (uint32_t side = 0; side < 2; ++side) {
            const uint32_t index = load<uint8_t>(record(kContextSides) + (side == 0 ? kSidesFirst : kSidesSecond));
            const uint32_t teamRecord = team(context, index);
            if (substate() == 1) call::ai_pick_choice_table(record(kContextChoiceRecords + 4 * index));
            for (uint32_t entry = teamRecord + kTeamPlayers; entry < teamRecord + kTeamPlayersEnd; entry += 4) {
                const uint32_t ai = player_ai(context, load<uint32_t>(entry));
                switch (substate()) {
                    case 1: call::ai_event_mode1_setup(ai); break;
                    case 3: call::ai_event_mode3_setup(ai); break;
                    case 4: call::ai_event_mode4_setup(ai); break;
                    case 5: call::ai_event_mode5_setup(ai); break;
                    case 7: call::ai_event_mode7_setup(ai); break;
                    case 8:
                    case 9: call::ai_event_begin(ai); break;
                    default: break;
                }
            }
            call::team_update_ball_owner(teamRecord);
        }

        for (uint32_t side = 0; side < 2; ++side) call::team_clear_round_flags(team(context, side));
        call::ai_players_frame_step(record(kContextRecord8));
        for (uint32_t side = 0; side < 2; ++side) call::match_team_frame_update(team(context, side));
        call::ai_pair_step_entry(record(kContextRecord8));
        for (uint32_t side = 0; side < 2; ++side) call::team_follow_active_slot(team(context, side));
        call::ai_pair_distance_to_record(record(kContextRecord8));

        if (substate() == 3) {
            call::team_set_heading_window(record(kContextSides));
            call::focus_choose_heading(record(kContextSides));
            const uint32_t focus = load<uint32_t>(load<uint32_t>(record(kContextSides)) + kSidesFocusPlayer);
            call::ai_event_mode3_setup(player_ai(context, focus));
        }
        call::match_start_event_side(record(kContextWorld), load<uint8_t>(record(kContextSides) + kSidesFirst));
        call::engine_reset_particles_and_foot_tracks();
        call::util_clear_slot_table_jump(record(kContextRecord14));
        call::player_init_action_state(record(kContextRecord10));

        switch (substate()) {
            case 1: call::player_init_motion_state(record(kContextRecord1C)); break;
            case 3:
                call::snd_play_se_command_3(101);
                call::player_enter_state_3_or_4(record(kContextRecord1C));
                break;
            case 4:
                call::snd_play_se_command_3(99);
                call::player_enter_state_5(record(kContextRecord1C));
                break;
            case 5:
                call::snd_play_se_command_3(97);
                call::player_enter_state_6(record(kContextRecord1C));
                break;
            case 7:
                call::snd_play_se_command_3(98);
                call::player_enter_state_7(record(kContextRecord1C));
                break;
            case 8:
                call::snd_play_se_command_3(100);
                call::player_enter_state_8(record(kContextRecord1C));
                break;
            case 9:
                call::snd_play_se_command_3(1);
                call::player_enter_state_8(record(kContextRecord1C));
                break;
            default: break;
        }

        if (load<int16_t>(match.match_state() + kStateMode) != kModeReacting) return;
        const auto sideTeamWord = [&](uint32_t slot) {
            return load<uint32_t>(load<uint32_t>(record(kContextSides) + slot) + kTeamWord120);
        };
        if (sideTeamWord(0) == 0 && restart_with_effect(substate())) {
            call::hud_draw_card_frame(static_cast<int32_t>(load<int8_t>(record(kContextSides) + kSidesFirst)));
        }
        if (sideTeamWord(4) != 0) return;
        if (substate() != 8 && substate() != 9) return;
    }
    call::hud_draw_side_card_pieces_full.tail(static_cast<int32_t>(load<int8_t>(record(kContextSides) + kSidesSecond)));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C816E, match_setup_restart, game::match::setup_restart)
