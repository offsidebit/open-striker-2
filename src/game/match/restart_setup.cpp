// Setting play up again: after a stoppage the match state's sub-state (+0x10)
// tells which situation play restarts from (1 and 3, 4, 5, 7, 8, 9 have their
// own player set-up, an AI event set-up and, all but 1, a sound effect). The
// teams and their players are reset, the replay capture starts afresh and the
// per-team and per-player steps run once so the restart begins from a
// consistent state.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kReplayBegin = 0x0C0CDB64;           // replay_begin()
constexpr uint32_t kResetTeamMarkers = 0x0C0FD7CE;      // team_reset_markers(team)
constexpr uint32_t kSetupPlayerVectors = 0x0C0DA3DC;    // player_pose_record_init(player)
constexpr uint32_t kResetPlayer = 0x0C0E537E;           // player_reset_full(ai, slot)
constexpr uint32_t kResetSlotIds = 0x0C0EF1D6;          // slot_reset_ids(record)
constexpr uint32_t kStartBlockAction = 0x0C095BF4;      // player_start_block_action(record)
constexpr uint32_t kChoiceTableSetup = 0x0C07F15A;      // ai_pick_choice_table(record)
constexpr uint32_t kUpdateBallOwner = 0x0C0FD91C;       // team_update_ball_owner(team)
constexpr uint32_t kClearRoundFlags = 0x0C0FF0E8;       // team_clear_round_flags(team)
constexpr uint32_t kPlayerStateStep = 0x0C095D2E;       // ai_players_frame_step(record)
constexpr uint32_t kTeamFrameUpdate = 0x0C0FF0B8;       // match_team_frame_update(team)
constexpr uint32_t kPlayerPairCheck = 0x0C0961E6;       // ai_pair_step_entry(record)
constexpr uint32_t kTeamHolderUpdate = 0x0C0FF6E6;      // team_follow_active_slot(team)
constexpr uint32_t kPairDistance = 0x0C096240;          // ai_pair_distance_to_record(record)
constexpr uint32_t kUpdateMotion = 0x0C0F07F0;          // team_set_heading_window(record)
constexpr uint32_t kChooseHeading = 0x0C0EFACA;         // focus_choose_heading(record)
constexpr uint32_t kStartEventSide = 0x0C07317A;        // match_start_event_side(ring, side)
constexpr uint32_t kResetTables = 0x0C0955CC;           // engine_reset_particles_and_foot_tracks()
constexpr uint32_t kClearSlotTable = 0x0C0AD7DA;        // util_clear_slot_table_jump(record)
constexpr uint32_t kInitActionState = 0x0C0F5714;       // player_init_action_state(record)
constexpr uint32_t kPlayEffect = 0x0C116052;            // snd_play_se_command_3(effect)
constexpr uint32_t kInitMotionState = 0x0C077F18;       // player_init_motion_state(record)
constexpr uint32_t kEnterState3Or4 = 0x0C077FDA;        // player_enter_state_3_or_4(record)
constexpr uint32_t kEnterState5 = 0x0C07808C;           // player_enter_state_5(record)
constexpr uint32_t kEnterState6 = 0x0C0780D2;           // player_enter_state_6(record)
constexpr uint32_t kEnterState7 = 0x0C0781F6;           // player_enter_state_7(record)
constexpr uint32_t kEnterState8Or9 = 0x0C0782F2;        // player_enter_state_8(record)
constexpr uint32_t kFirstSideCall = 0x0C0EA27E;          // hud_draw_card_frame(side)
constexpr uint32_t kSecondSideCall = 0x0C0EA8A2;         // hud_draw_side_card_pieces_full(side)

constexpr uint32_t kEventSetupMode1 = 0x0C0E56CE;       // ai_event_mode1_setup(ai)
constexpr uint32_t kEventSetupMode3 = 0x0C0E57B8;       // ai_event_mode3_setup(ai)
constexpr uint32_t kEventSetupMode4 = 0x0C0E5BD8;       // ai_event_mode4_setup(ai)
constexpr uint32_t kEventSetupMode5 = 0x0C0E58F8;       // ai_event_mode5_setup(ai)
constexpr uint32_t kEventSetupMode7 = 0x0C0E5A40;       // ai_event_mode7_setup(ai)
constexpr uint32_t kEventSetupMode8Or9 = 0x0C0E5B16;    // ai_event_begin(ai)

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
        call_game(kReplayBegin);

        if (load<int16_t>(match.match_state() + kStateWord12) != 0) {
            for (uint32_t side = 0; side < 2; ++side) {
                const uint32_t teamRecord = team(context, side);
                call_game(kResetTeamMarkers, teamRecord);
                for (uint32_t entry = teamRecord + kTeamPlayers; entry < teamRecord + kTeamPlayersEnd; entry += 4) {
                    const uint32_t player = match.player(load<uint32_t>(entry));
                    call_game(kSetupPlayerVectors, player);
                    call_game(kResetPlayer, load<uint32_t>(player + 0xD00),
                              static_cast<int32_t>(load<int8_t>(player + kPlayerSlot)));
                }
            }
        }
        call_game(kResetSlotIds, record(kContextSides));
        call_game(kStartBlockAction, record(kContextRecord8));

        for (uint32_t side = 0; side < 2; ++side) {
            const uint32_t index = load<uint8_t>(record(kContextSides) + (side == 0 ? kSidesFirst : kSidesSecond));
            const uint32_t teamRecord = team(context, index);
            if (substate() == 1) call_game(kChoiceTableSetup, record(kContextChoiceRecords + 4 * index));
            for (uint32_t entry = teamRecord + kTeamPlayers; entry < teamRecord + kTeamPlayersEnd; entry += 4) {
                const uint32_t ai = player_ai(context, load<uint32_t>(entry));
                switch (substate()) {
                    case 1: call_game(kEventSetupMode1, ai); break;
                    case 3: call_game(kEventSetupMode3, ai); break;
                    case 4: call_game(kEventSetupMode4, ai); break;
                    case 5: call_game(kEventSetupMode5, ai); break;
                    case 7: call_game(kEventSetupMode7, ai); break;
                    case 8:
                    case 9: call_game(kEventSetupMode8Or9, ai); break;
                    default: break;
                }
            }
            call_game(kUpdateBallOwner, teamRecord);
        }

        for (uint32_t side = 0; side < 2; ++side) call_game(kClearRoundFlags, team(context, side));
        call_game(kPlayerStateStep, record(kContextRecord8));
        for (uint32_t side = 0; side < 2; ++side) call_game(kTeamFrameUpdate, team(context, side));
        call_game(kPlayerPairCheck, record(kContextRecord8));
        for (uint32_t side = 0; side < 2; ++side) call_game(kTeamHolderUpdate, team(context, side));
        call_game(kPairDistance, record(kContextRecord8));

        if (substate() == 3) {
            call_game(kUpdateMotion, record(kContextSides));
            call_game(kChooseHeading, record(kContextSides));
            const uint32_t focus = load<uint32_t>(load<uint32_t>(record(kContextSides)) + kSidesFocusPlayer);
            call_game(kEventSetupMode3, player_ai(context, focus));
        }
        call_game(kStartEventSide, record(kContextWorld), load<uint8_t>(record(kContextSides) + kSidesFirst));
        call_game(kResetTables);
        call_game(kClearSlotTable, record(kContextRecord14));
        call_game(kInitActionState, record(kContextRecord10));

        switch (substate()) {
            case 1: call_game(kInitMotionState, record(kContextRecord1C)); break;
            case 3:
                call_game(kPlayEffect, 101);
                call_game(kEnterState3Or4, record(kContextRecord1C));
                break;
            case 4:
                call_game(kPlayEffect, 99);
                call_game(kEnterState5, record(kContextRecord1C));
                break;
            case 5:
                call_game(kPlayEffect, 97);
                call_game(kEnterState6, record(kContextRecord1C));
                break;
            case 7:
                call_game(kPlayEffect, 98);
                call_game(kEnterState7, record(kContextRecord1C));
                break;
            case 8:
                call_game(kPlayEffect, 100);
                call_game(kEnterState8Or9, record(kContextRecord1C));
                break;
            case 9:
                call_game(kPlayEffect, 1);
                call_game(kEnterState8Or9, record(kContextRecord1C));
                break;
            default: break;
        }

        if (load<int16_t>(match.match_state() + kStateMode) != kModeReacting) return;
        const auto sideTeamWord = [&](uint32_t slot) {
            return load<uint32_t>(load<uint32_t>(record(kContextSides) + slot) + kTeamWord120);
        };
        if (sideTeamWord(0) == 0 && restart_with_effect(substate())) {
            call_game(kFirstSideCall, static_cast<int32_t>(load<int8_t>(record(kContextSides) + kSidesFirst)));
        }
        if (sideTeamWord(4) != 0) return;
        if (substate() != 8 && substate() != 9) return;
    }
    tail_call_game(kSecondSideCall, static_cast<int32_t>(load<int8_t>(record(kContextSides) + kSidesSecond)));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0C816E, match_setup_restart, game::match::setup_restart)
