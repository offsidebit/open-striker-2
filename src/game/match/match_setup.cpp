// Setting up a match: the controller (the context object) owns most of the match's records inside its own block and
// keeps a pointer to each; this points them all at their blocks, resets every record and the global tables, shuffles
// the three-entry order table, picks the teams and, in the goal-of-the-day and replay modes, starts the goal
// playback. The match state's mode (s16 +4) decides the slot the match starts in.
#include <cstdint>

#include "abi.h"
#include "engine/functions.h"
#include "gfx/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "libc/runtime.h"
#include "match/controller_fields.h"
#include "match/functions.h"
#include "player/functions.h"
#include "player/motion/functions.h"
#include "player/team/functions.h"
#include "sound/functions.h"

namespace vs2::game::match {
namespace {

using namespace controller_fields;

// Game functions called here, in call order.
constexpr uint32_t kNoop116c44 = 0x0C116C44;            // scene_fade_hook_noop(a, b, c)
constexpr uint32_t kThunk122cc0 = 0x0C0E9070;           // sprite_layer_clear_flags_all_thunk()
constexpr uint32_t kResetMotionBlock = 0x0C095AC4;      // player_reset_motion_block(block)
constexpr uint32_t kResetSelectionB = 0x0C104C20;       // match_reset_team_selection_second_queue(record)
constexpr uint32_t kResetSelectionA = 0x0C1028D8;       // match_reset_team_selection_first_queue(record)
constexpr uint32_t kResetMotion = 0x0C076EDC;           // player_reset_motion(record)
constexpr uint32_t kResetObjectPair = 0x0C07A842;       // object_pair_reset(record)
constexpr uint32_t kClearSlotTable = 0x0C0AD6B0;        // util_clear_slot_table(table)
constexpr uint32_t kInitActionState = 0x0C0F5714;       // player_init_action_state(record)
constexpr uint32_t kResetStateRecord = 0x0C0F92F4;      // engine_reset_state_record(record)
constexpr uint32_t kResetRecordBlock = 0x0C093E5A;      // match_reset_record_block()
constexpr uint32_t kRecordInitWithSlots = 0x0C09A9F4;   // match_record_init_with_slots(record)
constexpr uint32_t kResetStateFlagged = 0x0C0EF118;     // slot_reset_state_flagged(record)
constexpr uint32_t kInitCompetition = 0x0C108648;       // team_init_competition_record(record)
constexpr uint32_t kClearNameTable = 0x0C10774E;        // hud_clear_name_table(table)
constexpr uint32_t kClearPlayerRecord = 0x0C0F91D4;     // player_clear_record(record)
constexpr uint32_t kResetGroupRecord = 0x0C07F8EC;      // ai_reset_group_record(record)
constexpr uint32_t kResetMarkRecord = 0x0C086864;       // ai_reset_mark_record(record)
constexpr uint32_t kResetPairTable = 0x0C089428;        // ai_reset_pair_table(table)
constexpr uint32_t kInitSlotRecordC = 0x0C085D4C;       // player_init_slot_record_small(record)
constexpr uint32_t kResetOptionRecord = 0x0C084ACC;     // ai_reset_option_record(record)

// Where the controller's own blocks start.
constexpr uint32_t kTeamSideBlocks = 300, kTeamSideSize = 960;
constexpr uint32_t kTeamLeaderBlocks = 2220, kTeamLeaderSize = 196;
constexpr uint32_t kEventRingBlock = 2612;
constexpr uint32_t kPlayBlockBlock = 18124, kActionStateBlock = 18484, kSlotTableBlock = 18604;
constexpr uint32_t kFlaggedStateBlock = 18928, kMotionRecordBlock = 19280, kStateRecordBlock = 19520;
constexpr uint32_t kObjectPairBlock = 19724, kSelectionBBlock = 20852, kSelectionABlock = 20932;
constexpr uint32_t kStepHandleBlocks = 20972, kStepHandleSize = 16;
constexpr uint32_t kSlotRecordBlocks = 21004, kSlotRecordSize = 1068;

// Match state fields.
constexpr uint32_t kStateMode = 4, kStateSubmode = 6, kStateMode8 = 8, kStateTimer = 28;
constexpr uint32_t kStateSeed = 44, kStateWord76 = 76, kStateWord80 = 80;
// Match record words whose bit 4 is cleared (or that are zeroed) for the two sides.
constexpr uint32_t kRecordSideWordA = 64, kRecordSideWordB = 100;
constexpr uint32_t kSideBit = 0x10;

// Globals.
constexpr uint32_t kFadeKeepFlag = 0x0C2DCF1C;          // u32: in mode 2, a non-zero value keeps the fade
constexpr uint32_t kWordCEBC = 0x0C2DCEBC;              // u32, cleared
constexpr uint32_t kHalfwordPairs = 0x0C2C0324;         // six pairs of s16, cleared
constexpr uint32_t kHalfwordPairsEnd = kHalfwordPairs + 24;
constexpr uint32_t kOrderTable = 0x0C25B738;            // three bytes {10, 11, 0}, shuffled
constexpr uint32_t kSetupDone = 0x0C2E46F8;             // u32, set to 1
constexpr uint32_t kGoalOfTheDayBest = 0x0C2E486C;      // s16: best goal-of-the-day score
constexpr uint32_t kReplayGoal = 0x0C29E16A;            // s8: goal played in the replay mode
constexpr uint32_t kGoalIndex = 0x0C29E15A;             // u8: goal record being played
constexpr uint32_t kGoalRecords = 0x0C29E1A0, kGoalRecordSize = 120;
constexpr uint32_t kGoalSides = 16;                     // goal record: the two sides' bit fields
constexpr uint32_t kFirstSideField = 1286, kSecondSideField = 5382;
constexpr uint32_t kGoalSideHalfword = 10, kGoalSideBits = 4;
constexpr uint32_t kGoalClock = 20;                     // goal record: u32 clock value
constexpr uint32_t kCycledByte = 0x0C29DD1E;            // u8: 0..2 (3 outside modes 1 and 2)
constexpr uint32_t kPairTablePointer = 0x0C2DB3D8;      // pointer to the AI pair table (byte +14 tested)
constexpr uint32_t kUnitScale = 0x0C2C033C;             // two floats set to 1
constexpr uint32_t kZeroPair = 0x0C2C0344;              // two floats set to 0
constexpr uint32_t kWord4C00 = 0x0C2E4C00;              // u32, cleared

// Global records (pointer global, record) set up and reset in turn.
struct GlobalRecord {
    uint32_t pointer, record, reset;
};
constexpr GlobalRecord kSlotRecordsA = {0x0C2E4974, 0x0C2E4978, kRecordInitWithSlots};
constexpr GlobalRecord kGlobalRecords[] = {
    {0x0C2E4B74, 0x0C2E4A9C, kInitCompetition},   {0x0C2E48E0, 0x0C2E48C0, kClearNameTable},
    {0x0C2E4970, 0x0C2E4948, kClearPlayerRecord}, {0x0C2DA628, 0x0C2D8C1C, kResetGroupRecord},
    {0x0C2DB094, 0x0C2DAFA4, kResetMarkRecord},   {0x0C2DB3D8, 0x0C2DB098, kResetPairTable},
    {0x0C2E48F4, 0x0C2E48E4, kInitSlotRecordC},   {0x0C2D8C18, 0x0C2D8BEE, kResetOptionRecord},
};
constexpr uint32_t kRecordBlockPointer = 0x0C2E208C, kRecordBlock = 0x0C2E2064;

constexpr uint32_t kTeams = 2, kPlayersPerTeam = 11, kObjectCount = 26;
constexpr int16_t kModeGoalReplay = 3, kModeGoalOfTheDay = 5, kModeReplay = 8;

// Points a controller field at the controller's own block and resets the record there.
void bind_and_reset(uint32_t controller, uint32_t field, uint32_t block, uint32_t reset) {
    store<uint32_t>(controller + field, controller + block);
    call_game(reset, controller + block);
}

}  // namespace

// match_setup @0C096F1C: the two side bytes of rand_pick_team_pair (or of the goal record) live in the
// original's frame, which is kept at its size (six registers, fr15, pr, MACL and 40 bytes); MACL is restored on
// exit as the original pops it, and its own products (mul.l, mulu.w) are left there as it does.
void match_setup(ContextPointer context) {
    SavedMacl savedMacl;
    GuestFrame frame(76);
    const uint32_t controller = context.address;
    const auto match_state = [controller] { return load<uint32_t>(controller + kMatchState); };
    const uint32_t firstSide = frame[12], secondSide = frame[16];

    bool goalPlayback = false;
    uint32_t goalRecord = 0;
    const int32_t mode = load<int16_t>(match_state() + kStateMode);
    if (mode != 2 || load<uint32_t>(kFadeKeepFlag) == 0) call::screen_fade_reset();
    call_game(kNoop116c44, 12288, 768, 0);
    call_game(kThunk122cc0);
    call::gfx_set_slot_position(2, 0, 0);
    call::gfx_set_slot_position(3, 0, 0);
    call::hud_reset_gauge_layers();
    store<uint32_t>(match_state() + kStateTimer, 20);
    store<uint32_t>(kWordCEBC, 0);

    // Every match object keeps its header and gets bit 0 of its first word set.
    for (uint32_t index = 0; index < kObjectCount; ++index) {
        const uint32_t object = load<uint32_t>(controller + kObjects + 4 * index);
        call::obj_reset_keep_header(object);
        store<uint32_t>(object, load<uint32_t>(object) | 1);
    }

    // The 22 players' slot records, and each team's leader record (bound to its first player).
    for (uint32_t team = 0; team < kTeams; ++team) {
        const uint32_t firstSlot = multiply_32(kPlayersPerTeam, team);
        const uint32_t leaderOffset = multiply_32(kTeamLeaderSize, team);
        for (uint32_t player = 0; player < kPlayersPerTeam; ++player) {
            const uint32_t slot = firstSlot + player;
            const uint32_t object = load<uint32_t>(controller + kObjects + 4 * slot);
            const uint32_t slotField = controller + kSlotRecords + 4 * slot;
            store<uint32_t>(slotField, multiply_32(kSlotRecordSize, slot) + controller + kSlotRecordBlocks);
            store<uint32_t>(object + kObjectSlotRecord, load<uint32_t>(slotField));
            call::player_bind_slot_record(load<uint32_t>(slotField), team, slot);
            if (player != 0) continue;
            const uint32_t leader = controller + kTeamLeaderBlocks + leaderOffset;
            store<uint32_t>(controller + kTeamLeaders + 4 * team, leader);
            call::player_clear_state_record(leader);
            store<uint32_t>(leader, object);
            store<uint32_t>(leader + 4, load<uint32_t>(object + kObjectSlotRecord));
        }
    }

    for (uint32_t pair = kHalfwordPairs; pair < kHalfwordPairsEnd; pair += 4) {
        store<int16_t>(pair + 2, 0);
        store<int16_t>(pair, 0);
    }
    bind_and_reset(controller, kPlayBlock, kPlayBlockBlock, kResetMotionBlock);
    for (uint32_t team = 0; team < kTeams; ++team) {
        const uint32_t field = controller + kTeamSides + 4 * team;
        store<uint32_t>(field, multiply_32(kTeamSideSize, team) + controller + kTeamSideBlocks);
        call::team_init_side(load<uint32_t>(field), team);
    }
    for (uint32_t index = 0; index < kTeams; ++index) {
        const uint32_t field = controller + kStepHandles + 4 * index;
        store<uint32_t>(field, controller + kStepHandleBlocks + kStepHandleSize * index);
        call::player_init_step_handle(load<uint32_t>(field), index);
    }
    bind_and_reset(controller, kSelectionB, kSelectionBBlock, kResetSelectionB);
    bind_and_reset(controller, kSelectionA, kSelectionABlock, kResetSelectionA);
    bind_and_reset(controller, kMotionRecord, kMotionRecordBlock, kResetMotion);
    bind_and_reset(controller, kObjectPair, kObjectPairBlock, kResetObjectPair);
    {
        constexpr float kEventY = 0x1.D3458Cp-4f;    // 0.11408
        store<uint32_t>(controller + kEventRing, controller + kEventRingBlock);
        call::match_event_log_init(controller + kEventRingBlock, 0.0f, kEventY, 0.0f);
    }
    bind_and_reset(controller, kSlotTable, kSlotTableBlock, kClearSlotTable);
    bind_and_reset(controller, kActionState, kActionStateBlock, kInitActionState);
    bind_and_reset(controller, kStateRecord, kStateRecordBlock, kResetStateRecord);
    store<uint32_t>(kRecordBlockPointer, kRecordBlock);
    call_game(kResetRecordBlock);
    store<uint32_t>(kSlotRecordsA.pointer, kSlotRecordsA.record);
    call_game(kSlotRecordsA.reset, kSlotRecordsA.record);
    bind_and_reset(controller, kFlaggedState, kFlaggedStateBlock, kResetStateFlagged);
    for (const GlobalRecord& global : kGlobalRecords) {
        store<uint32_t>(global.pointer, global.record);
        call_game(global.reset, global.record);
    }

    // The order table {10, 11, 0}, shuffled by swapping each entry with a random one.
    store<uint8_t>(kOrderTable + 0, 10);
    store<uint8_t>(kOrderTable + 1, kPlayersPerTeam);
    store<uint8_t>(kOrderTable + 2, 0);
    call::rand_seed(load<uint32_t>(match_state() + kStateSeed));
    for (uint32_t entry = kOrderTable; entry < kOrderTable + 3; ++entry) {
        const int32_t pick = game_mod(static_cast<int32_t>(call::rand_next()), 3);
        const uint32_t other = kOrderTable + static_cast<uint32_t>(pick);
        const uint8_t picked = load<uint8_t>(other);
        const uint8_t current = load<uint8_t>(entry);
        store<uint8_t>(entry, picked);
        store<uint8_t>(other, current);
    }
    call::engine_reset_particles_and_foot_tracks();
    call::rand_init_pos_table();
    call::util_init_ai_slots();
    call::player_refresh_poses();
    call::player_reset_all();
    call::player_init_lane_entries();
    call::util_clear_flag_triplet();
    store<uint32_t>(kSetupDone, 1);

    if (mode == kModeGoalReplay) {
        call::match_setup_hook_noop();
        if (load<int16_t>(match_state() + kStateMode8) == 0) {
            call::match_select_slot(0);
        } else {
            const int16_t mode8 = load<int16_t>(match_state() + kStateMode8);
            if (mode8 == 3) {
                call::match_select_slot(7);
            } else {
                const bool pairFlag = mode8 == 1 && load<int8_t>(load<uint32_t>(kPairTablePointer) + 14) != 0;
                call::match_select_slot(pairFlag ? 5 : 4);
            }
        }
    } else {
        call::rand_pick_team_pair(firstSide, secondSide);
        bool startPlayback = false;
        int32_t playbackGoal = 0;
        if (mode == kModeGoalOfTheDay && load<int16_t>(kGoalOfTheDayBest) > 0) {
            startPlayback = true;
            playbackGoal = 6;
        } else if (mode == kModeReplay) {
            startPlayback = true;
            playbackGoal = load<int8_t>(kReplayGoal);
        }
        if (startPlayback) {
            // The sides come from the goal record being played instead.
            call::replay_start_goal_playback(1, playbackGoal, 0);
            goalRecord = kGoalRecords + multiply_u16(kGoalRecordSize, load<uint8_t>(kGoalIndex));
            store<uint8_t>(firstSide,
                           static_cast<uint8_t>(bitfield_extract_u32(goalRecord + kGoalSides, kFirstSideField)));
            store<uint8_t>(secondSide,
                           static_cast<uint8_t>(bitfield_extract_u32(goalRecord + kGoalSides, kSecondSideField)));
            goalPlayback = true;
        }

        const uint32_t matchRecord = controller + kMatchRecord;
        if (mode == 1 || mode == 2) {
            for (const uint32_t word : {kRecordSideWordA, kRecordSideWordB}) {
                const uint32_t address = load<uint32_t>(matchRecord) + word;
                store<uint32_t>(address, load<uint32_t>(address) & ~kSideBit);
            }
        } else {
            call::match_set_slot_value(0, static_cast<int32_t>(load<int8_t>(firstSide)));
            call::match_set_slot_value(1, static_cast<int32_t>(load<int8_t>(secondSide)));
            store<uint32_t>(load<uint32_t>(matchRecord) + kRecordSideWordA, 0);
            store<uint32_t>(load<uint32_t>(matchRecord) + kRecordSideWordB, 0);
        }

        const auto state_record = [controller] { return load<uint32_t>(controller + kStateRecord); };
        if (goalPlayback) {
            const uint32_t side = bitfield_extract_s16(goalRecord + kGoalSideHalfword, kGoalSideBits);
            call::util_store_byte_if_changed(state_record(), side);
        } else {
            // A byte cycled 0, 1, 2 from match to match in mode 2 (shown as 1, 3, 0), 2 in mode 1, and kept
            // (2 turned into 3) otherwise.
            const int16_t currentMode = load<int16_t>(match_state() + kStateMode);
            const uint8_t cycled = load<uint8_t>(kCycledByte);
            uint32_t value;
            if (currentMode == 1) {
                value = 2;
            } else if (currentMode == 2) {
                store<uint8_t>(kCycledByte, static_cast<uint8_t>(game_mod(cycled + 1, 3)));
                const uint8_t next = load<uint8_t>(kCycledByte);
                value = next == 0 ? 1 : next == 1 ? 3 : 0;
            } else {
                if (cycled == 2) store<uint8_t>(kCycledByte, 3);
                value = load<uint8_t>(kCycledByte);
            }
            call::util_store_byte_if_changed(state_record(), value);
        }
        call::player_read_state_bytes(state_record());
        if (goalPlayback) {
            call::match_apply_side_setting_bits(goalRecord, 0);
            call::match_apply_side_setting_bits(goalRecord, 1);
            call::hud_display_apply_clock(load<uint32_t>(controller + kDisplay),
                                          load<uint32_t>(goalRecord + kGoalClock));
            call::hud_display_state_step_thunk(load<uint32_t>(controller + kDisplay));
        } else if (mode != 1 && mode != 2) {
            call::match_update_slot_roles(0);
        }
        call::match_select_slot(2);
        store<uint32_t>(match_state() + kStateTimer, 45);
    }

    store<float>(kUnitScale + 4, 1.0f);
    store<float>(kUnitScale, 1.0f);
    store<float>(kZeroPair + 4, 0.0f);
    store<float>(kZeroPair, 0.0f);
    store<uint32_t>(match_state() + kStateWord76, 1);
    store<uint32_t>(kWord4C00, 0);
    {
        const uint32_t state = match_state();
        if (load<int16_t>(state + kStateMode) != 1 || load<int16_t>(state + kStateSubmode) != 0) {
            call::snd_channel_load_sound(506, 2, 8);
            call::snd_channel_load_sound(503, 3, 8);
            call::snd_channel_load_sound(508, 4, 32);
        }
    }
    store<uint32_t>(match_state() + kStateWord80, 1);
    call::asset_release_scene_handles();
    call::effect_reset_color();
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C096F1C, match_setup, game::match::match_setup)
