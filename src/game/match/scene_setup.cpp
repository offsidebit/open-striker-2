// Setting up a match scene (match phase 0): the HUD clock, the slot state, the replay buffer, both teams (formation,
// counters, status lines, the players' parts and states), the ball owner, the AI pairs, the event side and the HUD,
// then the screen fade. Much of it is skipped when the match state's word +84 is set or the global at 0C25B77C is
// non-zero (both mark a scene that continues an earlier one).
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "match/controller_fields.h"
#include "match/functions.h"
#include "player/ai/functions.h"
#include "player/events/functions.h"
#include "player/functions.h"
#include "player/motion/functions.h"
#include "player/team/functions.h"
#include "sound/functions.h"

namespace vs2::game::match {
namespace {

using namespace controller_fields;

constexpr uint32_t kResetPlayerState = 0x0C0E5374;      // player_reset_state(slot record, value)

// Match state fields.
constexpr uint32_t kStateMode = 4, kStateMode8 = 8, kStateWord16 = 16, kStateCounter20 = 20, kStateSideValue = 32;
constexpr uint32_t kStateContinued = 84;                // u32: 1 when the scene continues an earlier one

// Match record fields (bytes unless noted).
constexpr uint32_t kRecordKind = 8, kRecordByte9 = 9, kRecordSide = 10, kRecordTeam = 11, kRecordByte12 = 12;
constexpr uint32_t kRecordByte32 = 32, kRecordNoSide = 35, kRecordSideValueA = 44, kRecordSideValueB = 80;
constexpr uint32_t kRecordSideWordA = 64, kRecordSideWordB = 100;    // u32 flag words of the two sides
constexpr uint32_t kSlots = 36, kSlotSize = 36;          // the two side slots
constexpr uint32_t kSlotByte6 = 6, kSlotCode = 8, kSlotByte18 = 18, kSlotActive = 24, kSlotFlags = 28;
constexpr uint8_t kNoSide = 255;
constexpr int8_t kCode37 = 37;    // a slot code treated specially here (meaning not established)

// Display fields.
constexpr uint32_t kDisplayClock = 168, kDisplayByte172 = 172, kDisplayNoSide = 173;

// Play block fields.
constexpr uint32_t kPickedSide = 44, kOtherSide = 48;

// Globals.
constexpr uint32_t kSideWords = 0x0C2C0248;             // u32 per side
constexpr uint32_t kCode37SideFlags = 0x0C2C023C;      // u32 per side, set when that side's slot has code 37
constexpr uint32_t kSideWord244 = 0x0C2C0244;
constexpr uint32_t kContinuing = 0x0C25B77C;            // u32
constexpr uint32_t kByte9E168 = 0x0C29E168;
constexpr uint32_t kWordB780 = 0x0C25B780;
constexpr uint32_t kRememberedSide = 0x0C25B784;        // u8: the picked side, kept for a continued scene
constexpr uint32_t kEventCodes = 0x0C17ADC0;            // three bytes per slot code; the first goes to the team
constexpr uint32_t kWordCFF4 = 0x0C2DCFF4, kWordCFFC = 0x0C2DCFFC;
constexpr uint32_t kSlotRecordsPointer = 0x0C2E4974;
constexpr uint32_t kHalfword6530 = 0x0C2E6530;
constexpr uint32_t kSceneTeam = 0x0C2E674C;             // u8 copy of the record's team, then the two side values
constexpr uint32_t kSideFlagBits = 0x0C2E6506;          // u8: bit 0/1 per side flag 8, both when the pair says so
constexpr uint32_t kByte4734 = 0x0C2E4734, kWord20A0 = 0x0C2E20A0, kHalfword20A4 = 0x0C2E20A4;
constexpr uint32_t kSetupDone = 0x0C2E46F8;
constexpr uint32_t kUnitScale = 0x0C2C033C, kZeroPair = 0x0C2C0344;
constexpr uint32_t kByte4705 = 0x0C2E4705;
constexpr uint32_t kRecordBlockPointer = 0x0C2E208C;
constexpr uint32_t kClearedTriples = 0x0C2E65B4;        // two rows of three bytes

constexpr uint32_t kTeams = 2, kSideMembers = 11;

}  // namespace

// match_scene_setup_teams_players @0C0BE41E: every test of the match state, the match record and the globals is
// re-read where the original re-reads it (game code runs in between). The original's frame (six registers, pr and
// 24 bytes) is kept; it pushes one more word around rand_float_abs and around match_read_side_values, whose two
// outputs land in that frame.
void scene_setup_teams_players(ContextPointer context) {
    GuestFrame frame(52);
    const uint32_t owner = context.address;
    const auto field = [owner](uint32_t offset) { return load<uint32_t>(owner + offset); };
    const auto state = [&field] { return field(kMatchState); };
    const auto record = [&field] { return field(kMatchRecord); };
    const auto slot = [&record](int32_t side) { return record() + kSlots + kSlotSize * static_cast<uint32_t>(side); };
    const auto side_record = [owner](uint32_t team) { return load<uint32_t>(owner + kTeamSides + 4 * team); };
    const auto object = [owner](uint32_t index) { return load<uint32_t>(owner + kObjects + 4 * index); };
    const auto mode = [&state] { return load<int16_t>(state() + kStateMode); };
    // A fresh scene: neither continued (match state +84) nor flagged by the global.
    const auto fresh = [&state] {
        return load<uint32_t>(state() + kStateContinued) == 0 && load<uint32_t>(kContinuing) == 0;
    };
    const auto not_continued = [&state] {
        return load<uint32_t>(state() + kStateContinued) != 1 && load<uint32_t>(kContinuing) == 0;
    };

    store<uint8_t>(field(kDisplay) + kDisplayNoSide, load<uint8_t>(record() + kRecordNoSide) == kNoSide ? 1 : 0);
    {
        const uint32_t matchState = state();
        if (load<uint32_t>(matchState + kStateContinued) != 1 && load<uint32_t>(kContinuing) == 0 &&
            load<int16_t>(matchState + kStateMode8) != 0) {
            store<uint32_t>(kSideWords + 4, 0);
            store<uint32_t>(kSideWords, 0);
        }
    }
    {
        const int16_t currentMode = mode();
        if (currentMode != 5 && currentMode != 8 && load<int8_t>(field(kDisplay) + kDisplayNoSide) == 0) {
            store<uint8_t>(field(kDisplay) + kDisplayByte172, 0);
            const uint32_t display = field(kDisplay);
            call::hud_display_apply_clock(display, load<uint32_t>(display + kDisplayClock));
            call::hud_display_state_step(field(kDisplay));
        }
    }
    call::match_clamp_slot_index();
    if (not_continued()) call::match_update_slot_offsets();
    call::match_set_state_bytes(1, 0, 0, 0);
    store<uint8_t>(record() + kRecordByte9, 0);
    {
        const int16_t currentMode = mode();
        if (currentMode != 1 && currentMode != 5 && currentMode != 6) call::snd_cue_cmd_12(95);
    }
    call::snd_cue_cmd_8();
    store<uint8_t>(kByte9E168, 0);
    if (not_continued()) call::replay_reset();
    call::replay_begin();

    // The picked side: for a fresh scene the only active side slot (or, with mode 8 at zero, from the record),
    // otherwise a coin toss; a continued scene takes the remembered one.
    if (fresh()) {
        store<uint32_t>(kWordB780, 0);
        store<int8_t>(kRememberedSide, load<int8_t>(record() + kRecordSide));
        bool toss = false;
        if (load<int16_t>(state() + kStateMode8) != 0) {
            const uint32_t first = slot(0);
            if (load<int8_t>(first + kSlotActive) != 0 && load<int8_t>(first + kSlotSize + kSlotActive) != 0) {
                toss = true;
            } else if (load<int8_t>(record() + kSlots + kSlotActive) != 0) {
                store<uint32_t>(field(kPlayBlock) + kPickedSide, 0);
            } else if (load<int8_t>(record() + kSlots + kSlotSize + kSlotActive) == 0) {
                toss = true;
            } else {
                store<uint32_t>(field(kPlayBlock) + kPickedSide, 1);
            }
        } else {
            const uint8_t kind = load<uint8_t>(record() + kRecordKind);
            if (kind == 0) {
                const int32_t side = load<int8_t>(record() + kRecordSide);
                store<uint32_t>(field(kPlayBlock) + kPickedSide, static_cast<uint32_t>(side));
            } else if (kind == 1) {
                if (load<uint32_t>(state() + kStateContinued) == 0) {
                    const int32_t side = load<int8_t>(record() + kRecordSide);
                    if (load<int8_t>(slot(side) + kSlotByte6) == 0) {
                        toss = true;
                    } else {
                        const bool firstSide = load<int8_t>(record() + kRecordSide) == 0;
                        store<uint32_t>(field(kPlayBlock) + kPickedSide, firstSide ? 1 : 0);
                    }
                }
            } else {
                toss = true;
            }
        }
        if (toss) {
            constexpr float kHalf = 0.5f;
            const uint32_t picked = field(kPlayBlock) + kPickedSide;
            PushedWords pushed{picked};
            const float coin = call::rand_float_abs();
            store<uint32_t>(picked, coin > kHalf ? 1 : 0);
        }
        store<uint8_t>(kRememberedSide, static_cast<uint8_t>(load<uint32_t>(field(kPlayBlock) + kPickedSide)));
    } else {
        store<uint32_t>(field(kPlayBlock) + kPickedSide, load<uint8_t>(kRememberedSide));
    }
    {
        const uint32_t block = field(kPlayBlock);
        store<uint32_t>(block + kOtherSide, load<uint32_t>(block + kPickedSide) == 0 ? 1 : 0);
    }

    for (uint32_t team = 0; team < kTeams; ++team) {
        const uint32_t side = side_record(team);
        if (load<int16_t>(state() + kStateWord16) == 0 && fresh()) call::team_clear_pending_roles(side);
        {
            const uint32_t own = slot(static_cast<int32_t>(team));
            if (load<uint8_t>(own + kSlotActive) == 1 && load<int8_t>(own + kSlotCode) != kCode37) {
                call::player_handle_team_event_latch(side, 0);
            } else {
                const int32_t code = load<int8_t>(slot(static_cast<int32_t>(team)) + kSlotCode);
                call::player_handle_team_event_latch(side,
                                                     load<uint8_t>(kEventCodes + 3 * static_cast<uint32_t>(code)));
            }
        }
        call::team_choose_formation(side);
        if (not_continued()) {
            call::team_reset_counters(side);
            if (not_continued() && load<int8_t>(record() + kRecordKind) == 0) {
                const int32_t other = 1 - load<int8_t>(record() + kRecordSide);
                if (load<int8_t>(slot(other) + kSlotCode) == kCode37) {
                    const int32_t again = 1 - load<int8_t>(record() + kRecordSide);
                    store<uint32_t>(kCode37SideFlags + 4 * static_cast<uint32_t>(again), 1);
                    store<uint32_t>(kSideWords + 4 * static_cast<uint32_t>(again), 0);
                }
            }
        }
        if (load<int8_t>(slot(static_cast<int32_t>(team)) + kSlotCode) != kCode37) {
            store<uint32_t>(kSideWords + 4 * team, 0);
        }
        // The team's eleven objects take the slot's code and set up their parts...
        for (uint32_t member = 1; member <= kSideMembers; ++member) {
            const uint32_t player = object(load<uint32_t>(side + 4 * member));
            store<int8_t>(player + 16, load<int8_t>(slot(static_cast<int32_t>(team)) + kSlotCode));
            call::player_setup_parts(player);
        }
        call::team_build_status_lines(side);
        // ...and are reset.
        for (uint32_t member = 1; member <= kSideMembers; ++member) {
            const uint32_t player = object(load<uint32_t>(side + 4 * member));
            call::player_pose_record_init(player);
            call_game(kResetPlayerState, load<uint32_t>(player + kObjectSlotRecord),
                      static_cast<int32_t>(load<int8_t>(player + 12)));
        }
    }

    {
        const uint32_t continued = load<uint32_t>(state() + kStateContinued);
        if (continued == 1 || (load<uint32_t>(kContinuing) != 0 && continued == 0)) {
            call::match_switch_sides();
            call::player_reset_state_600(side_record(0));
            call::player_reset_state_600(side_record(1));
        }
    }
    if (mode() == 3) {
        call::hud_draw_match_info();
        if (load<uint32_t>(kContinuing) == 1) store<uint8_t>(record() + kRecordByte9, 2);
        call::hud_show_time_banner();
        call::hud_draw_side_count();
        call::hud_draw_team_scores();
    } else {
        call::hud_table_draw_corners(2);
    }
    call::slot_reset_state(field(kFlaggedState));
    call::player_start_block_action(field(kPlayBlock));
    // Each side's team (by the team indices of the flagged-state record) sets up its slot records for the AI.
    for (uint32_t index = 0; index < kTeams; ++index) {
        const uint32_t sideBytes = field(kFlaggedState);
        const uint8_t team = load<uint8_t>(sideBytes + (index == 0 ? 8 : 9));
        const uint32_t side = side_record(team);
        for (uint32_t member = 1; member <= kSideMembers; ++member) {
            call::ai_event_mode1_setup(load<uint32_t>(object(load<uint32_t>(side + 4 * member)) + kObjectSlotRecord));
        }
        call::team_update_ball_owner(side);
    }
    for (uint32_t team = 0; team < kTeams; ++team) call::team_clear_round_flags(side_record(team));
    call::ai_players_frame_step(field(kPlayBlock));
    for (uint32_t team = 0; team < kTeams; ++team) call::match_team_frame_update(side_record(team));
    call::ai_pair_step_entry(field(kPlayBlock));
    for (uint32_t team = 0; team < kTeams; ++team) call::team_follow_active_slot(side_record(team));
    call::ai_pair_distance_to_record(field(kPlayBlock));
    store<uint32_t>(kWordCFFC, load<uint32_t>(kWordCFF4));
    {
        const uint8_t firstTeam = load<uint8_t>(field(kFlaggedState) + 8);
        call::match_start_event_side(field(kEventRing), firstTeam);
    }
    call::util_clear_slot_table_jump(field(kSlotTable));
    {
        const int16_t currentMode = mode();
        if (currentMode != 1 && currentMode != 5 && currentMode != 6 && currentMode != 8) {
            call::player_init_action_state(field(kActionState));
            call::player_init_state_from_slot_record(field(kMotionRecord));
            store<int8_t>(record() + kRecordByte12, -2);
        }
    }
    if (mode() == 3) {
        call::match_record_init_with_slots(load<uint32_t>(kSlotRecordsPointer));
        if (fresh() && load<int16_t>(state() + kStateMode8) != 6) call::hud_draw_side_rows(20, 20, 30);
    }
    call::engine_reset_particles_and_foot_tracks();
    store<int16_t>(kHalfword6530, 0);
    store<int8_t>(kSceneTeam, load<int8_t>(record() + kRecordTeam));
    if (fresh()) {
        store<int8_t>(kSceneTeam + 1, load<int8_t>(record() + kRecordSideValueA));
        store<int8_t>(kSceneTeam + 2, load<int8_t>(record() + kRecordSideValueB));
    }

    // Flag 8 of the side opposite the record's side follows whether that slot's code is 3.
    constexpr uint32_t kSideFlag8 = 0x08, kSideFlag16 = 0x10, kSideFlag32 = 0x20;
    if (load<int8_t>(record() + kRecordKind) == 0) {
        const int32_t other = static_cast<int8_t>(1 - load<int8_t>(record() + kRecordSide));
        if (load<int8_t>(slot(other) + kSlotCode) == 3) {
            const uint32_t flags = slot(other) + kSlotFlags;
            store<uint32_t>(flags, load<uint32_t>(flags) | kSideFlag8);
        } else {
            const uint32_t flags = slot(other) + kSlotFlags;
            store<uint32_t>(flags, load<uint32_t>(flags) & ~kSideFlag8);
        }
    }
    const auto update_side_word = [&record](uint32_t word, auto change) {
        const uint32_t address = record() + word;
        store<uint32_t>(address, change(load<uint32_t>(address)));
    };
    if (load<uint8_t>(record() + kRecordNoSide) != kNoSide) {
        update_side_word(kRecordSideWordA, [](uint32_t v) { return v | kSideFlag32; });
        update_side_word(kRecordSideWordB, [](uint32_t v) { return v | kSideFlag32; });
        if (load<int16_t>(state() + kStateMode8) != 0) {
            // Both stores go to the first side's word (the original reuses its offset).
            update_side_word(kRecordSideWordA, [](uint32_t v) { return v | kSideFlag8; });
            update_side_word(kRecordSideWordA, [](uint32_t v) { return v | kSideFlag8; });
        }
    } else {
        update_side_word(kRecordSideWordA, [](uint32_t v) { return v & ~kSideFlag32; });
        update_side_word(kRecordSideWordB, [](uint32_t v) { return v & ~kSideFlag32; });
    }
    {
        const auto set_bits = [](uint8_t bits) {
            store<uint8_t>(kSideFlagBits, static_cast<uint8_t>(load<uint8_t>(kSideFlagBits) | bits));
        };
        store<uint8_t>(kSideFlagBits, static_cast<uint8_t>(load<uint8_t>(kSideFlagBits) & 0xFC));
        if (load<uint32_t>(record() + kRecordSideWordA) & kSideFlag8) set_bits(1);
        if (load<uint32_t>(record() + kRecordSideWordB) & kSideFlag8) set_bits(2);
        if (call::match_sides_state_pair() != 0) set_bits(3);
    }
    if (fresh()) {
        update_side_word(kRecordSideWordA, [](uint32_t v) { return v & ~kSideFlag16; });
        update_side_word(kRecordSideWordB, [](uint32_t v) { return v & ~kSideFlag16; });
    }
    call::player_refresh_poses();
    store<uint8_t>(kByte4734, 0);
    store<uint32_t>(kWord20A0, 0);
    store<uint16_t>(kHalfword20A4, 0);
    call::effect_table_refresh();
    store<uint32_t>(kWordCFF4, load<uint32_t>(kWordCFFC));
    call::match_scene_setup_players_hook_b_noop();
    call::match_scene_setup_players_hook_a_noop();
    call::hud_place_scaled_panels();
    {
        const uint32_t matchState = state();
        const bool slowFade =
            load<uint32_t>(matchState + kStateContinued) == 1 && load<int16_t>(matchState + kStateMode8) != 0;
        call::screen_fade_start(3, slowFade ? 40 : 10);
    }
    store<uint32_t>(kSetupDone, 1);
    call::team_reset_player_tables();
    store<float>(kUnitScale + 4, 1.0f);
    store<float>(kUnitScale, 1.0f);
    store<float>(kZeroPair + 4, 0.0f);
    store<float>(kZeroPair, 0.0f);
    store<uint8_t>(kByte4705, 0);
    if (load<uint32_t>(state() + kStateContinued) != 1) {
        store<uint8_t>(slot(1) + kSlotByte18, 0);
        store<uint8_t>(slot(0) + kSlotByte18, 0);
    }
    store<uint8_t>(record() + kRecordByte32, 0);
    if (fresh()) {
        if (load<int8_t>(record() + kRecordTeam) == 0)
            call::team_stat_clear_all();
        else
            call::team_stat_clear_one_team(load<uint8_t>(record() + kRecordTeam));
    }
    {
        const uint32_t sideValue = state() + kStateSideValue;
        PushedWords pushed{sideValue};
        store<uint32_t>(sideValue, static_cast<uint32_t>(call::match_read_side_values(pushed[8], pushed[12])));
    }
    {
        const uint32_t counter = state() + kStateCounter20;
        store<int16_t>(counter, static_cast<int16_t>(load<int16_t>(counter) + 1));
    }
    if (not_continued()) store<uint32_t>(kSideWord244, 0);
    {
        const int16_t currentMode = mode();
        if (currentMode == 1 || currentMode == 5 || currentMode == 6 || currentMode == 8) call::match_set_play_phase(12);
    }
    if (load<int16_t>(state() + kStateMode8) == 6) {
        call::match_time_up_step();
        store<uint32_t>(state() + kStateSideValue, 0);
        call::match_time_up_countdown();
        call::match_start_levels(load<uint32_t>(kRecordBlockPointer));
        call::match_set_play_phase(9);
        store<uint32_t>(state() + kStateSideValue, 0);
    }
    if (load<uint32_t>(kContinuing) == 1) store<uint8_t>(record() + kRecordByte9, 2);
    if (not_continued()) {
        for (uint32_t row = kClearedTriples; row < kClearedTriples + 6; row += 3) {
            for (uint32_t column = 0; column < 3; ++column) store<uint8_t>(row + column, 0);
        }
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0BE41E, match_scene_setup_teams_players, game::match::scene_setup_teams_players)
