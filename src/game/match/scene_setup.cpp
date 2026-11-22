// Setting up a match scene (match phase 0): the HUD clock, the slot state, the replay buffer, both teams (formation,
// counters, status lines, the players' parts and states), the ball owner, the AI pairs, the event side and the HUD,
// then the screen fade. Much of it is skipped when the match state's word +84 is set or the global at 0C25B77C is
// non-zero (both mark a scene that continues an earlier one).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match/controller_fields.h"

namespace vs2::game::match {
namespace {

using namespace controller_fields;

constexpr uint32_t kApplyClock = 0x0C09311C;            // hud_display_apply_clock(display, value)
constexpr uint32_t kDisplayStep = 0x0C093C18;           // hud_display_state_step(display)
constexpr uint32_t kClampSlotIndex = 0x0C0ACDA0;        // match_clamp_slot_index()
constexpr uint32_t kUpdateSlotOffsets = 0x0C0AC7DC;     // match_update_slot_offsets()
constexpr uint32_t kSetStateBytes = 0x0C0C85FA;         // match_set_state_bytes(a, b, c, d)
constexpr uint32_t kSoundCue12 = 0x0C115F88;            // snd_cue_cmd_12(value)
constexpr uint32_t kSoundCue8 = 0x0C115F4A;             // snd_cue_cmd_8()
constexpr uint32_t kReplayReset = 0x0C0CDAF6;           // replay_reset()
constexpr uint32_t kReplayBegin = 0x0C0CDB64;           // replay_begin()
constexpr uint32_t kRandFloatAbs = 0x0C10AA1C;          // rand_float_abs() -> float
constexpr uint32_t kClearPendingRoles = 0x0C0FDDF0;     // team_clear_pending_roles(side)
constexpr uint32_t kHandleEventB = 0x0C0FD994;          // player_handle_team_event_latch(side, code)
constexpr uint32_t kChooseFormation = 0x0C0FDC98;       // team_choose_formation(side)
constexpr uint32_t kResetCounters = 0x0C0FD752;         // team_reset_counters(side)
constexpr uint32_t kSetupParts = 0x0C0DFB14;            // player_setup_parts(object)
constexpr uint32_t kBuildStatusLines = 0x0C0FEF96;      // team_build_status_lines(side)
constexpr uint32_t kObjectSetup = 0x0C0DA3DC;           // player_pose_record_init(object)
constexpr uint32_t kResetPlayerState = 0x0C0E5374;      // player_reset_state(slot record, value)
constexpr uint32_t kContinueSetup = 0x0C0BD6D4;         // match_switch_sides()
constexpr uint32_t kResetPlayerState600 = 0x0C0FFF7C;   // player_reset_state_600(side)
constexpr uint32_t kDrawMatchInfo = 0x0C0E928C;         // hud_draw_match_info()
constexpr uint32_t kShowTimeBanner = 0x0C0E99A6;        // hud_show_time_banner()
constexpr uint32_t kDrawSideCount = 0x0C0EADFA;         // hud_draw_side_count()
constexpr uint32_t kDrawTeamScores = 0x0C0AD314;        // hud_draw_team_scores()
constexpr uint32_t kDrawTableCorners = 0x0C0CC788;      // hud_table_draw_corners(kind)
constexpr uint32_t kResetSlotState = 0x0C0EF126;        // slot_reset_state(record)
constexpr uint32_t kStartBlockAction = 0x0C095BF4;      // player_start_block_action(block)
constexpr uint32_t kEventMode1Setup = 0x0C0E56CE;       // ai_event_mode1_setup(slot record)
constexpr uint32_t kUpdateBallOwner = 0x0C0FD91C;       // team_update_ball_owner(side)
constexpr uint32_t kClearRoundFlags = 0x0C0FF0E8;       // team_clear_round_flags(side)
constexpr uint32_t kPlayersFrameStep = 0x0C095D2E;      // ai_players_frame_step(block)
constexpr uint32_t kTeamFrameUpdate = 0x0C0FF0B8;       // match_team_frame_update(side)
constexpr uint32_t kPairStepEntry = 0x0C0961E6;         // ai_pair_step_entry(block)
constexpr uint32_t kFollowActiveSlot = 0x0C0FF6E6;      // team_follow_active_slot(side)
constexpr uint32_t kPairDistance = 0x0C096240;          // ai_pair_distance_to_record(block)
constexpr uint32_t kStartEventSide = 0x0C07317A;        // match_start_event_side(ring, side)
constexpr uint32_t kClearSlotTable = 0x0C0AD7DA;        // util_clear_slot_table_jump(table)
constexpr uint32_t kInitActionState = 0x0C0F5714;       // player_init_action_state(record)
constexpr uint32_t kInitStateB = 0x0C077CA4;            // player_init_state_from_slot_record(record)
constexpr uint32_t kRecordInitWithSlots = 0x0C09A9F4;   // match_record_init_with_slots(record)
constexpr uint32_t kDrawSideRows = 0x0C0E97CA;          // hud_draw_side_rows(a, b, c)
constexpr uint32_t kResetEngineTables = 0x0C0955CC;     // engine_reset_particles_and_foot_tracks()
constexpr uint32_t kSidesStatePair = 0x0C094848;        // match_sides_state_pair() -> int
constexpr uint32_t kRefreshPoses = 0x0C092784;          // player_refresh_poses()
constexpr uint32_t kRefreshEffectTable = 0x0C090F50;    // effect_table_refresh()
constexpr uint32_t kNoop116bd4 = 0x0C116BD4;            // match_scene_setup_players_hook_b_noop()
constexpr uint32_t kNoop116b94 = 0x0C116B94;            // match_scene_setup_players_hook_a_noop()
constexpr uint32_t kPlaceScaledPanels = 0x0C0EA02E;     // hud_place_scaled_panels()
constexpr uint32_t kScreenFadeStart = 0x0C08F6A6;       // screen_fade_start(flags, frames)
constexpr uint32_t kResetPlayerTables = 0x0C0E137A;     // team_reset_player_tables()
constexpr uint32_t kClearTeamStats = 0x0C0E8926;        // team_stat_clear_all()
constexpr uint32_t kClearTeamStatsOf = 0x0C0E8930;      // sub_0c0e8930(team)
constexpr uint32_t kReadSideValues = 0x0C0BE3C0;        // match_read_side_values(&first, &second) -> int
constexpr uint32_t kSetPhase = 0x0C0BD8FA;              // match_set_play_phase(phase)
constexpr uint32_t kMode6SetupA = 0x0C0C59F2;           // match_time_up_step()
constexpr uint32_t kMode6SetupB = 0x0C0C5BC0;           // match_time_up_countdown()
constexpr uint32_t kResetRecordBlock = 0x0C093EBC;      // match_start_levels(record block)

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
            call_game(kApplyClock, display, load<uint32_t>(display + kDisplayClock));
            call_game(kDisplayStep, field(kDisplay));
        }
    }
    call_game(kClampSlotIndex);
    if (not_continued()) call_game(kUpdateSlotOffsets);
    call_game(kSetStateBytes, 1, 0, 0, 0);
    store<uint8_t>(record() + kRecordByte9, 0);
    {
        const int16_t currentMode = mode();
        if (currentMode != 1 && currentMode != 5 && currentMode != 6) call_game(kSoundCue12, 95);
    }
    call_game(kSoundCue8);
    store<uint8_t>(kByte9E168, 0);
    if (not_continued()) call_game(kReplayReset);
    call_game(kReplayBegin);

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
            const float coin = call_game<float>(kRandFloatAbs);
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
        if (load<int16_t>(state() + kStateWord16) == 0 && fresh()) call_game(kClearPendingRoles, side);
        {
            const uint32_t own = slot(static_cast<int32_t>(team));
            if (load<uint8_t>(own + kSlotActive) == 1 && load<int8_t>(own + kSlotCode) != kCode37) {
                call_game(kHandleEventB, side, 0);
            } else {
                const int32_t code = load<int8_t>(slot(static_cast<int32_t>(team)) + kSlotCode);
                call_game(kHandleEventB, side, load<uint8_t>(kEventCodes + 3 * static_cast<uint32_t>(code)));
            }
        }
        call_game(kChooseFormation, side);
        if (not_continued()) {
            call_game(kResetCounters, side);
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
            call_game(kSetupParts, player);
        }
        call_game(kBuildStatusLines, side);
        // ...and are reset.
        for (uint32_t member = 1; member <= kSideMembers; ++member) {
            const uint32_t player = object(load<uint32_t>(side + 4 * member));
            call_game(kObjectSetup, player);
            call_game(kResetPlayerState, load<uint32_t>(player + kObjectSlotRecord),
                      static_cast<int32_t>(load<int8_t>(player + 12)));
        }
    }

    {
        const uint32_t continued = load<uint32_t>(state() + kStateContinued);
        if (continued == 1 || (load<uint32_t>(kContinuing) != 0 && continued == 0)) {
            call_game(kContinueSetup);
            call_game(kResetPlayerState600, side_record(0));
            call_game(kResetPlayerState600, side_record(1));
        }
    }
    if (mode() == 3) {
        call_game(kDrawMatchInfo);
        if (load<uint32_t>(kContinuing) == 1) store<uint8_t>(record() + kRecordByte9, 2);
        call_game(kShowTimeBanner);
        call_game(kDrawSideCount);
        call_game(kDrawTeamScores);
    } else {
        call_game(kDrawTableCorners, 2);
    }
    call_game(kResetSlotState, field(kFlaggedState));
    call_game(kStartBlockAction, field(kPlayBlock));
    // Each side's team (by the team indices of the flagged-state record) sets up its slot records for the AI.
    for (uint32_t index = 0; index < kTeams; ++index) {
        const uint32_t sideBytes = field(kFlaggedState);
        const uint8_t team = load<uint8_t>(sideBytes + (index == 0 ? 8 : 9));
        const uint32_t side = side_record(team);
        for (uint32_t member = 1; member <= kSideMembers; ++member) {
            call_game(kEventMode1Setup, load<uint32_t>(object(load<uint32_t>(side + 4 * member)) + kObjectSlotRecord));
        }
        call_game(kUpdateBallOwner, side);
    }
    for (uint32_t team = 0; team < kTeams; ++team) call_game(kClearRoundFlags, side_record(team));
    call_game(kPlayersFrameStep, field(kPlayBlock));
    for (uint32_t team = 0; team < kTeams; ++team) call_game(kTeamFrameUpdate, side_record(team));
    call_game(kPairStepEntry, field(kPlayBlock));
    for (uint32_t team = 0; team < kTeams; ++team) call_game(kFollowActiveSlot, side_record(team));
    call_game(kPairDistance, field(kPlayBlock));
    store<uint32_t>(kWordCFFC, load<uint32_t>(kWordCFF4));
    {
        const uint8_t firstTeam = load<uint8_t>(field(kFlaggedState) + 8);
        call_game(kStartEventSide, field(kEventRing), firstTeam);
    }
    call_game(kClearSlotTable, field(kSlotTable));
    {
        const int16_t currentMode = mode();
        if (currentMode != 1 && currentMode != 5 && currentMode != 6 && currentMode != 8) {
            call_game(kInitActionState, field(kActionState));
            call_game(kInitStateB, field(kMotionRecord));
            store<int8_t>(record() + kRecordByte12, -2);
        }
    }
    if (mode() == 3) {
        call_game(kRecordInitWithSlots, load<uint32_t>(kSlotRecordsPointer));
        if (fresh() && load<int16_t>(state() + kStateMode8) != 6) call_game(kDrawSideRows, 20, 20, 30);
    }
    call_game(kResetEngineTables);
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
        if (call_game<int32_t>(kSidesStatePair) != 0) set_bits(3);
    }
    if (fresh()) {
        update_side_word(kRecordSideWordA, [](uint32_t v) { return v & ~kSideFlag16; });
        update_side_word(kRecordSideWordB, [](uint32_t v) { return v & ~kSideFlag16; });
    }
    call_game(kRefreshPoses);
    store<uint8_t>(kByte4734, 0);
    store<uint32_t>(kWord20A0, 0);
    store<uint16_t>(kHalfword20A4, 0);
    call_game(kRefreshEffectTable);
    store<uint32_t>(kWordCFF4, load<uint32_t>(kWordCFFC));
    call_game(kNoop116bd4);
    call_game(kNoop116b94);
    call_game(kPlaceScaledPanels);
    {
        const uint32_t matchState = state();
        const bool slowFade =
            load<uint32_t>(matchState + kStateContinued) == 1 && load<int16_t>(matchState + kStateMode8) != 0;
        call_game(kScreenFadeStart, 3, slowFade ? 40 : 10);
    }
    store<uint32_t>(kSetupDone, 1);
    call_game(kResetPlayerTables);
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
            call_game(kClearTeamStats);
        else
            call_game(kClearTeamStatsOf, load<uint8_t>(record() + kRecordTeam));
    }
    {
        const uint32_t sideValue = state() + kStateSideValue;
        PushedWords pushed{sideValue};
        store<uint32_t>(sideValue, call_game<uint32_t>(kReadSideValues, pushed[8], pushed[12]));
    }
    {
        const uint32_t counter = state() + kStateCounter20;
        store<int16_t>(counter, static_cast<int16_t>(load<int16_t>(counter) + 1));
    }
    if (not_continued()) store<uint32_t>(kSideWord244, 0);
    {
        const int16_t currentMode = mode();
        if (currentMode == 1 || currentMode == 5 || currentMode == 6 || currentMode == 8) call_game(kSetPhase, 12);
    }
    if (load<int16_t>(state() + kStateMode8) == 6) {
        call_game(kMode6SetupA);
        store<uint32_t>(state() + kStateSideValue, 0);
        call_game(kMode6SetupB);
        call_game(kResetRecordBlock, load<uint32_t>(kRecordBlockPointer));
        call_game(kSetPhase, 9);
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
