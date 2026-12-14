// Match steps on the two end-of-competition paths: the knockout's lining up of both teams (the step window at
// 0C13A22C) and the league's credits line-up (the window at 0C13A238), their two dispatchers, the player resets
// they finish with (player_reset_motion_fade_tail, player_reset_motion_turn_limits), the input wait between them and
// the release of the slot table that leads back to the menus.
#include <cstdint>
#include <cstring>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/fsca.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kCtxPlayerTable = 8, kCtxOptions = 12, kCtxMotion = 28, kCtxStateBytes = 32, kCtxDisplay = 36;
constexpr uint32_t kCtxMatchState = 52, kCtxTeams = 76, kCtxPlayers = 196;
constexpr uint32_t kStateStep = 20, kStateTimer = 32;   // match state: s16 step, s32 timer
constexpr uint32_t kOptionsSide = 10, kOptionsSides = 36, kSideSize = 36, kSideTeam = 8, kSideControlled = 24;
constexpr uint32_t kTeamPlayers = 4, kTeamSize = 11;
constexpr uint32_t kPlayerActive = 0, kPlayerTeamId = 16, kPlayerSlot = 12, kPlayerFlags = 24, kPlayerHeading = 44;
constexpr uint32_t kPlayerX = 1136, kPlayerY = 1140, kPlayerZ = 1144, kPlayerTeam = 3328;
constexpr int8_t kNoTeam = 37;

constexpr uint32_t kRefreshPoses = 0x0C092784;      // player_refresh_poses()
constexpr uint32_t kLoadSound = 0x0C1246BC;         // snd_channel_load_sound(id, 11, 4)
constexpr uint32_t kPlayTrack = 0x0C115FE4;         // snd_play_track(track)
constexpr uint32_t kSetStateBytes = 0x0C0C85FA;     // match_set_state_bytes(a, b, c, d)
constexpr uint32_t kRankPlayers = 0x0C0C13D8;       // team_rank_players_by_level(ranks, levels)
constexpr uint32_t kEventLatch = 0x0C0FD994;        // player_handle_team_event_latch(team, value)
constexpr uint32_t kClearPendingRoles = 0x0C0FDDF0; // team_clear_pending_roles(team)
constexpr uint32_t kChooseFormation = 0x0C0FDC98;   // team_choose_formation(team)
constexpr uint32_t kSetupParts = 0x0C0DFB14;        // player_setup_parts(player)
constexpr uint32_t kPoseRecordInit = 0x0C0DA3DC;    // player_pose_record_init(player)
constexpr uint32_t kResetState = 0x0C0E5374;        // player_reset_state(team record, slot)
constexpr uint32_t kPlaceScaledPanels = 0x0C0EA02E; // hud_place_scaled_panels()
constexpr uint32_t kReadStateBytes = 0x0C0F94FA;    // player_read_state_bytes(record)
constexpr uint32_t kStartBlockAction = 0x0C095BF4;  // player_start_block_action(table)
constexpr uint32_t kFadeStart = 0x0C08F6A6;         // screen_fade_start(kind, frames)
constexpr uint32_t kFadeReset = 0x0C08F618;         // screen_fade_reset()
constexpr uint32_t kResetPlayerTables = 0x0C0E137A; // team_reset_player_tables()
constexpr uint32_t kRandFloatAbs = 0x0C10AA1C;      // rand_float_abs() -> [0, 1]
constexpr uint32_t kAnimSet = 0x0C0DA4E0;           // player_anim_set(player, id, flags; a, b)
constexpr uint32_t kResetMotion = 0x0C076EDC;       // player_reset_motion(record)
constexpr uint32_t kResetTurnState = 0x0C0793BC;    // player_reset_turn_state(record)
constexpr uint32_t kSetPlayPhase = 0x0C0BD8FA;      // match_set_play_phase(phase)
constexpr uint32_t kInitTwoParamSets = 0x0C07725A;  // player_init_state_two_param_sets(record)
constexpr uint32_t kButton4Free = 0x0C1157E0;       // input_button_4_free(side) -> 0 / 1
constexpr uint32_t kButton2Free = 0x0C115842;       // input_button_2_free(side) -> 0 / 1
constexpr uint32_t kReleaseSlots = 0x0C115CA8;      // snd_release_slots(side)
constexpr uint32_t kSlotUpdate = 0x0C0EC33C;        // asset_slot_update(slot)
constexpr uint32_t kApplyClock = 0x0C09311C;        // hud_display_apply_clock(display, clock)
constexpr uint32_t kDisplayStateStep = 0x0C093C18;  // hud_display_state_step(display)
constexpr uint32_t kSetAllPlayersState = 0x0C0926FE;// match_set_all_players_state()
constexpr uint32_t kBeginEventTrack = 0x0C070E30;   // match_begin_event_track(track; x, y, z)
constexpr uint32_t kBindBlock = 0x0C116A08;         // hud_bind_asset_block_28695(side, block)
constexpr uint32_t kGroupReleaseAll = 0x0C0EC45C;   // asset_group_release_all(group)
constexpr uint32_t kSlotTableRelease = 0x0C116AA2;  // slot_table_release(side, block)
constexpr uint32_t kResetBanners = 0x0C09A9AA;      // hud_reset_banners()
constexpr uint32_t kInitFromSlotRecord = 0x0C077CA4;// player_init_state_from_slot_record(record)
constexpr uint32_t kReleaseSceneHandles = 0x0C0A85F0; // asset_release_scene_handles()
constexpr uint32_t kRandomizeTimer = 0x0C0AD42A;    // match_randomize_timer()
constexpr uint32_t kSetPhase = 0x0C0A4A48;          // match_set_phase(phase)
constexpr uint32_t kResetMotionFadeTail = 0x0C0775E8;   // player_reset_motion_fade_tail(record)
constexpr uint32_t kResetMotionTurnLimits = 0x0C077870; // player_reset_motion_turn_limits(record)

constexpr uint32_t kTeamCodes = 0x0C17ADC0;         // 3 bytes per team: the first is the event latch value
constexpr uint32_t kSideWordsA = 0x0C2C023C, kSideWordsB = 0x0C2C0248;   // word per side
constexpr uint32_t kScaleA = 0x0C2C033C, kScaleB = 0x0C2C0344;           // two floats each
constexpr uint32_t kPlayerTablesFlag = 0x0C2E46F8, kLineupByte = 0x0C2E4705, kEventMask = 0x0C29E120;
constexpr uint32_t kSlotKind = 0x0C2DCEB8, kSlotsByKind = 0x0C165254, kReturnFlag = 0x0C2DCEBC;
constexpr uint32_t kBlock = 28691;

float bits(uint32_t word) {
    float value;
    std::memcpy(&value, &word, sizeof value);
    return value;
}

uint32_t options(ContextPointer context) { return load<uint32_t>(context.address + kCtxOptions); }
uint32_t match_state(ContextPointer context) { return load<uint32_t>(context.address + kCtxMatchState); }
uint32_t team(ContextPointer context, uint32_t side) { return load<uint32_t>(context.address + kCtxTeams + 4 * side); }
uint32_t player(ContextPointer context, uint32_t index) {
    return load<uint32_t>(context.address + kCtxPlayers + 4 * index);
}
uint32_t side_record(ContextPointer context, uint32_t side) { return options(context) + kOptionsSides + kSideSize * side; }

void next_step(ContextPointer context) {
    const uint32_t state = match_state(context);
    store<int16_t>(state + kStateStep, static_cast<int16_t>(load<int16_t>(state + kStateStep) + 1));
}

// The handler of the current step (s16 +20 of the match state) in a window of code addresses, for a tail jump.
uint32_t step_handler(ContextPointer context, uint32_t table) {
    const int32_t step = load<int16_t>(match_state(context) + kStateStep);
    return load<uint32_t>(table + 4 * static_cast<uint32_t>(step));
}

}  // namespace

// match_step_jump_field20_near_store_team @0C0C4946, match_step_jump_field20_near_init_reset @0C0C4CE2: jump to
// the handler of the current step in the windows at 0C13A22C (knockout line-up) and 0C13A238 (credits line-up).
void step_jump_knockout_lineup(ContextPointer context) { tail_call_game(step_handler(context, 0x0C13A22C)); }
void step_jump_credits_lineup(ContextPointer context) { tail_call_game(step_handler(context, 0x0C13A238)); }

// match_rank_and_refresh_frame @0C0C4988: lines both teams up for the knockout's celebration. Refreshes the poses,
// loads sound 491 and plays track 39, sets the state bytes (1, 0, 0, 0) and ranks the players by level (two lists of
// 11 per team at sp +96, levels at sp +8). Per side: clears the team's pending roles, latches its event value (0 for
// a player-controlled side whose team is set, else the team's code byte of 0C17ADC0) and chooses its formation;
// when options byte +8 is clear and the other side (1 - options +10) has no team (37), that side's words of
// 0C2C023C / 0C2C0248 become 1 / 0. Every player of the team gets the side's team id and its parts, then a pose
// record and a state reset. Then the scaled panels, the state bytes record, the event mask 255, the block action,
// fade 3 over 10 frames, the player tables (flag 0C2E46F8 = 1), the two scale pairs (1, 1) and (0, 0), line-up
// byte 0. The 22 ranked players are placed in two rows (row = rank / 11: x = 1.6 row + 0.3 rand - 0.95,
// z = -21.1 - 1.1 (rank % 11), height 0, heading 0, flags & ~0xA5 | 0x150, animation 549 at a random frame of 20)
// and made active. Ends with the motion/fade reset, a timer of 1000 and the next step.
void rank_and_refresh_frame(ContextPointer context) {
    const float kRowStep = bits(0x3FCCCCCC);       // 1.6
    const float kSpread = bits(0x3E999999);        // 0.3
    const float kRowBase = bits(0xBF733332);       // -0.95
    const float kColumnStep = bits(0x3F8CCCCC);    // 1.1
    const float kColumnBase = bits(0xC1A8CCCC);    // -21.1
    const float kFrames = bits(0x41A00000);        // 20
    constexpr uint32_t kRanks = 96, kLevels = 8, kRankListSize = 44;
    constexpr uint32_t kFlagsKeep = 0xFFFFFF5A, kFlagsSet = 336;
    constexpr uint32_t kLineupAnim = 549;

    GuestFrame frame(232);   // r8..r13, fr12..fr15, pr, macl and 184 bytes of locals
    call_game(kRefreshPoses);
    call_game(kLoadSound, 491u, 11u, 4u);
    call_game(kPlayTrack, 39u);
    call_game(kSetStateBytes, 1u, 0u, 0u, 0u);
    call_game(kRankPlayers, frame[kRanks], frame[kLevels]);

    for (uint32_t side = 0; side < 2; ++side) {
        const uint32_t teamRecord = team(context, side);
        call_game(kClearPendingRoles, teamRecord);
        const uint32_t sideRecord = side_record(context, side);
        uint32_t latch;
        if (load<uint8_t>(sideRecord + kSideControlled) == 1 && load<int8_t>(sideRecord + kSideTeam) != kNoTeam) {
            latch = 0;
        } else {
            latch = load<uint8_t>(kTeamCodes + 3 * static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(sideRecord + kSideTeam))));
        }
        call_game(kEventLatch, teamRecord, latch);
        call_game(kChooseFormation, teamRecord);
        if (load<int8_t>(options(context) + 8) == 0) {
            const uint32_t other = 1u - static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(options(context) + kOptionsSide)));
            if (load<int8_t>(options(context) + kOptionsSides + kSideSize * other + kSideTeam) == kNoTeam) {
                const uint32_t otherSide = 1u - static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(options(context) + kOptionsSide)));
                store<uint32_t>(kSideWordsA + 4 * otherSide, 1);
                store<uint32_t>(kSideWordsB + 4 * otherSide, 0);
            }
        }
        for (uint32_t cursor = teamRecord + kTeamPlayers;;) {
            const uint32_t member = player(context, load<uint32_t>(cursor));
            cursor += 4;
            store<int8_t>(member + kPlayerTeamId, load<int8_t>(side_record(context, side) + kSideTeam));
            call_game(kSetupParts, member);
            if (cursor >= teamRecord + 48) break;
            loop_back_edge(0x0C0C4A8C);
        }
        for (uint32_t cursor = teamRecord + kTeamPlayers;;) {
            const uint32_t member = player(context, load<uint32_t>(cursor));
            cursor += 4;
            call_game(kPoseRecordInit, member);
            call_game(kResetState, load<uint32_t>(member + kPlayerTeam),
                      static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(member + kPlayerSlot))));
            if (cursor >= teamRecord + 48) break;
            loop_back_edge(0x0C0C4AB6);
        }
    }

    call_game(kPlaceScaledPanels);
    call_game(kReadStateBytes, load<uint32_t>(context.address + kCtxStateBytes));
    store<uint32_t>(kEventMask, 255);
    call_game(kStartBlockAction, load<uint32_t>(context.address + kCtxPlayerTable));
    call_game(kFadeStart, 3u, 10u);
    store<uint32_t>(kPlayerTablesFlag, 1);
    call_game(kResetPlayerTables);
    store<float>(kScaleA + 4, 1.0f);
    store<float>(kScaleA, 1.0f);
    store<float>(kScaleB + 4, 0.0f);
    store<float>(kScaleB, 0.0f);
    store<uint8_t>(kLineupByte, 0);

    for (int32_t rank = 0;;) {
        const int32_t row = game_div(rank, static_cast<int32_t>(kTeamSize));
        store<int32_t>(frame[0], row);
        const uint32_t list = frame[kRanks] + kRankListSize * static_cast<uint32_t>(row);
        const int32_t column = game_mod(rank, static_cast<int32_t>(kTeamSize));
        store<int32_t>(frame[4], column);
        const uint32_t member = player(context, load<uint32_t>(list + 4 * static_cast<uint32_t>(column)));
        store<uint32_t>(member + kPlayerHeading, 0);
        store<float>(member + kPlayerY, 0.0f);
        const float rowValue = static_cast<float>(load<int32_t>(frame[0]));
        float roll;
        {
            GuestFrame pushed(4);   // the row's float stays pushed during the call
            store<float>(pushed[0], rowValue);
            roll = call_game<float>(kRandFloatAbs);
        }
        float x = roll * kSpread;
        x = kRowStep * rowValue + x;
        x = x + kRowBase;
        store<float>(member + kPlayerX, x);
        float z = static_cast<float>(load<int32_t>(frame[4]));
        z = z * kColumnStep;
        z = kColumnBase - z;
        z = z * 1.0f;
        store<float>(member + kPlayerZ, z);
        store<uint32_t>(member + kPlayerFlags, load<uint32_t>(member + kPlayerFlags) & kFlagsKeep);
        store<uint32_t>(member + kPlayerFlags, load<uint32_t>(member + kPlayerFlags) | kFlagsSet);
        const float frameIndex = static_cast<float>(static_cast<int32_t>(op_ftrc(call_game<float>(kRandFloatAbs) * kFrames)));
        call_game(kAnimSet, member, kLineupAnim, load<uint32_t>(member + kPlayerFlags), frameIndex, 1.0f);
        store<uint32_t>(member + kPlayerActive, 1);
        if (++rank >= 2 * static_cast<int32_t>(kTeamSize)) break;
        loop_back_edge(0x0C0C4B36);
    }

    call_game(kResetMotionFadeTail, load<uint32_t>(context.address + kCtxMotion));
    store<uint32_t>(match_state(context) + kStateTimer, 1000);
    next_step(context);
}

// match_input_buttons_free_check @0C0C4C78: while the step timer (match state +32) is below 880 and the options'
// byte +11 is neither 4 nor 0, a press (button 4 or button 2 of the options' side, byte +10) zeroes the timer. The
// timer then counts down; the step advances when it was 0.
void input_buttons_free_check(ContextPointer context) {
    constexpr int32_t kSkippableBelow = 880;
    {
        const GuestFrame frame(12);   // r13, r12 and pr
        const uint32_t record = options(context);
        const uint32_t side = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + kOptionsSide)));
        if (load<int32_t>(match_state(context) + kStateTimer) < kSkippableBelow && load<uint8_t>(record + 11) != 4 &&
            load<int8_t>(record + 11) != 0) {
            if (call_game<uint32_t>(kButton4Free, side) != 0 || call_game<uint32_t>(kButton2Free, side) != 0) {
                store<uint32_t>(match_state(context) + kStateTimer, 0);
            }
        }
    }
    const uint32_t state = match_state(context);
    const uint32_t timer = load<uint32_t>(state + kStateTimer);
    store<uint32_t>(state + kStateTimer, timer - 1);
    if (timer == 0) next_step(context);
}

// match_init_state_two_param_sets_then_phase @0C0C4CD2: initialises the motion record's two parameter sets, then
// sets play phase 23 (a tail call).
void init_two_param_sets_then_phase(ContextPointer context) {
    {
        const GuestFrame frame(4);   // pr
        call_game(kInitTwoParamSets, load<uint32_t>(context.address + kCtxMotion));
    }
    tail_call_game(kSetPlayPhase, 23u);
}

// match_release_slots_and_panels @0C0C4D30: lines the options' side up for the credits. Releases the other side's
// sound slots, updates the asset slot of the state bytes' kind (+10, kept in 0C2DCEB8), places the scaled panels and
// refreshes the poses; the display's byte +173 is set when options byte +35 is 255 (else cleared), and while it is
// clear the display clock is applied (byte +172 cleared) and the display stepped. State bytes (1, 0, 1, 0); the
// side's team: pending roles cleared, its 11 players get the side's team id and their parts, then a pose record
// and a state reset. Then the player tables (flag 0C2E46F8 = 1), the scale pairs (1, 1) and (0, 0), line-up byte 0,
// all players' state, event mask 255 and an event track at (44.5, 0.1, 1). The side's ranked players (by level,
// lists at sp +100) are placed in a row (x = 0.5 rand, z = index - 52, height 0, heading 0, flags & ~5 | 0x100,
// +1228 = 31, +1232 = 0, +1236 = 10, +1240 = -50, animation 614 at a random frame of 20) and made active. Then sound
// 486, track 34, the other side's asset block, the motion/turn reset, a timer of 6900 and the next step.
void release_slots_and_panels(ContextPointer context) {
    const float kTrackX = bits(0x42320000), kTrackY = bits(0x3DCCCCCC);   // 44.5, 0.1
    const float kSpread = bits(0x3F000000);                                // 0.5
    const float kRowZ = bits(0xC2500000), kFarZ = bits(0xC2480000);        // -52, -50
    const float kAnimFrames = bits(0x41A00000), kTenth = bits(0x41200000); // 20, 10
    constexpr uint32_t kRanks = 100, kLevels = 12, kRankListSize = 44;
    constexpr uint32_t kDisplayClockDone = 173, kDisplayClockFlag = 172, kDisplayClock = 168;
    constexpr uint32_t kFlagsKeep = 0xFFFFFFFA, kFlagsSet = 256, kCreditsAnim = 614;

    GuestFrame frame(236);   // r8..r13, fr12..fr15, pr, macl and 188 bytes of locals
    const int32_t side = load<int8_t>(options(context) + kOptionsSide);
    const uint32_t other = static_cast<uint32_t>(side) ^ 1u;
    store<uint8_t>(frame[0], static_cast<uint8_t>(other));
    const uint32_t otherSigned = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(other)));
    store<uint32_t>(frame[8], otherSigned);
    call_game(kReleaseSlots, otherSigned);
    {
        const uint32_t kind = load<uint8_t>(load<uint32_t>(context.address + kCtxStateBytes) + 10);
        store<uint32_t>(kSlotKind, kind);
        call_game(kSlotUpdate, load<uint32_t>(kSlotsByKind + 4 * kind));
    }
    call_game(kPlaceScaledPanels);
    call_game(kRefreshPoses);
    const uint32_t display = load<uint32_t>(context.address + kCtxDisplay);
    store<uint8_t>(display + kDisplayClockDone, load<uint8_t>(options(context) + 35) == 255 ? 1 : 0);
    if (load<int8_t>(load<uint32_t>(context.address + kCtxDisplay) + kDisplayClockDone) == 0) {
        store<uint8_t>(load<uint32_t>(context.address + kCtxDisplay) + kDisplayClockFlag, 0);
        const uint32_t record = load<uint32_t>(context.address + kCtxDisplay);
        store<uint32_t>(frame[0], record);
        call_game(kApplyClock, load<uint32_t>(frame[0]), load<uint32_t>(record + kDisplayClock));
        call_game(kDisplayStateStep, load<uint32_t>(context.address + kCtxDisplay));
    }
    call_game(kSetStateBytes, 1u, 0u, 1u, 0u);

    const uint32_t teamRecord = team(context, static_cast<uint32_t>(side));
    call_game(kClearPendingRoles, teamRecord);
    const int32_t first = static_cast<int32_t>(static_cast<int16_t>(side) * static_cast<int16_t>(kTeamSize));
    const uint32_t sideOffset = kSideSize * static_cast<uint32_t>(side);
    store<int32_t>(frame[4], first);
    store<uint32_t>(frame[0], sideOffset);
    for (int32_t index = first; index < first + static_cast<int32_t>(kTeamSize);) {
        const int32_t slot = game_mod(index, static_cast<int32_t>(kTeamSize));
        const uint32_t member = player(context, load<uint32_t>(teamRecord + kTeamPlayers + 4 * static_cast<uint32_t>(slot)));
        store<int8_t>(member + kPlayerTeamId,
                      load<int8_t>(options(context) + kOptionsSides + load<uint32_t>(frame[0]) + kSideTeam));
        call_game(kSetupParts, member);
        if (++index >= first + static_cast<int32_t>(kTeamSize)) break;
        loop_back_edge(0x0C0C4E26);
    }
    {
        const int32_t start = load<int32_t>(frame[4]);
        store<int32_t>(frame[0], start + static_cast<int32_t>(kTeamSize));
        for (int32_t index = start; index < start + static_cast<int32_t>(kTeamSize);) {
            const int32_t slot = game_mod(index, static_cast<int32_t>(kTeamSize));
            const uint32_t member =
                player(context, load<uint32_t>(teamRecord + kTeamPlayers + 4 * static_cast<uint32_t>(slot)));
            call_game(kPoseRecordInit, member);
            call_game(kResetState, load<uint32_t>(member + kPlayerTeam),
                      static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(member + kPlayerSlot))));
            if (++index >= load<int32_t>(frame[0])) break;
            loop_back_edge(0x0C0C4E6A);
        }
    }

    store<uint32_t>(kPlayerTablesFlag, 1);
    call_game(kResetPlayerTables);
    store<float>(kScaleA + 4, 1.0f);
    store<float>(kScaleA, 1.0f);
    store<float>(kScaleB + 4, 0.0f);
    store<float>(kScaleB, 0.0f);
    store<uint8_t>(kLineupByte, 0);
    call_game(kSetAllPlayersState, kScaleB);
    store<uint32_t>(kEventMask, 255);
    call_game(kBeginEventTrack, load<uint32_t>(context.address + 4), kTrackX, kTrackY, 1.0f);
    call_game(kRankPlayers, frame[kRanks], frame[kLevels]);

    const int32_t start = load<int32_t>(frame[4]);
    store<int32_t>(frame[0], start + static_cast<int32_t>(kTeamSize));
    const uint32_t list =
        frame[kRanks] + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(side) * static_cast<int16_t>(kRankListSize)));
    store<uint32_t>(frame[4], list);
    for (int32_t index = start; index < start + static_cast<int32_t>(kTeamSize);) {
        const int32_t slot = game_mod(index, static_cast<int32_t>(kTeamSize));
        const uint32_t member = player(context, load<uint32_t>(load<uint32_t>(frame[4]) + 4 * static_cast<uint32_t>(slot)));
        store<uint32_t>(member + kPlayerActive, 1);
        store<uint32_t>(member + kPlayerHeading, 0);
        store<float>(member + kPlayerY, 0.0f);
        const float roll = call_game<float>(kRandFloatAbs);
        store<float>(member + kPlayerX, roll * kSpread + 0.0f);
        store<float>(member + kPlayerZ, 1.0f * static_cast<float>(index) + kRowZ);
        store<uint32_t>(member + kPlayerFlags, load<uint32_t>(member + kPlayerFlags) & kFlagsKeep);
        store<uint32_t>(member + kPlayerFlags, load<uint32_t>(member + kPlayerFlags) | kFlagsSet);
        store<uint32_t>(member + 1228, 31);
        store<float>(member + 1232, 0.0f);
        store<float>(member + 1236, kTenth);
        store<float>(member + 1240, kFarZ);
        const float frameIndex =
            static_cast<float>(static_cast<int32_t>(op_ftrc(call_game<float>(kRandFloatAbs) * kAnimFrames)));
        call_game(kAnimSet, member, kCreditsAnim, load<uint32_t>(member + kPlayerFlags), frameIndex, 1.0f);
        if (++index >= load<int32_t>(frame[0])) break;
        loop_back_edge(0x0C0C4F6E);
    }

    call_game(kLoadSound, 486u, 11u, 4u);
    call_game(kPlayTrack, 34u);
    call_game(kBindBlock, load<uint32_t>(frame[8]), kBlock);
    call_game(kResetMotionTurnLimits, load<uint32_t>(context.address + kCtxMotion));
    store<uint32_t>(match_state(context) + kStateTimer, 6900);
    next_step(context);
}

// match_backdrop_camera_follow_frame @0C0C5088: a frame of the credits line-up. The backdrop follows the camera;
// while the timer (match state +32) is below 1200 the camera looks at the motion record's object, the third marker
// pair is drawn and the stadium models are drawn on the identity moved 45 along x and turned a quarter about y:
// 28691 in match mode 13, 28692 in mode 14, else 28693 and (on a fresh such matrix) 28694. Then the four credit
// sprites of 0C13A244 (copied to sp +36) slide up the screen: sprite n at y = timer + 600 n - 3300, drawn while
// -600 < y < 600 (sprite 3 also once the timer passes 500, sprite 2 while y > -720). Sprites 0 and 1 are single
// sprites; sprite 2 is drawn as four bands (y, +224, +352, +480); sprite 3 as two bands (y + 88 and its +368 copy,
// at least 160, the second fading in over 40 frames from timer 500) and, while the timer is in (900, 1150), a third
// band at y 312 fading in from 900 and out from 1110. At timer 5600 the side's players turn to a random heading of
// up to 12 degrees (alternating sides), at 4000 they stand in a row (heading 49151, x = 50 + 1.4 rand,
// z = 2 + 2 (index * +-1)); at 1080 the side's 11 players line up for the photo (six in front, five behind, as
// match_event_track_and_panels does; the others are moved away to x 100), at 360 the display record gets its
// default fields, the sparkle rows are drawn and the event mask cleared. The timer counts down; at 0 the word
// 0C2D82B0 is cleared and the step advanced.
void backdrop_camera_follow_frame(ContextPointer context) {
    constexpr uint32_t kFollowCamera = 0x0C0EA0EC;     // backdrop_follow_camera()
    constexpr uint32_t kLookAtSave = 0x0C076E9C;       // gfx_camera_look_at_obj_save(record)
    constexpr uint32_t kThirdMarkerPair = 0x0C08C7D2;  // hud_marker_third_pair()
    constexpr uint32_t kDrawUnitModel = 0x0C1145A6;    // model_draw_index_unit(id)
    constexpr uint32_t kFillAssetInfo = 0x0C0ECEE0;    // hud_fill_asset_info_fields(asset; x, y, sx, sy, z, alpha)
    constexpr uint32_t kFillAssetBand = 0x0C0ECF84;    // hud_fill_asset_info_fields_pair(...; first, last)
    constexpr uint32_t kAnimFrame = 0x0C0DA840;        // player_anim_frame(player)
    constexpr uint32_t kSetDefaultFields = 0x0C0932C6; // hud_record_set_default_fields(record)
    constexpr uint32_t kSparkleRows = 0x0C08F3F4;      // hud_draw_sprite_17866_rows()
    constexpr uint32_t kCreditSprites = 0x0C13A244;    // four u16 asset ids
    constexpr uint32_t kLineupAnims = 0x0C139FF4;      // u32 animation ids: three back-row, then three front-row
    constexpr uint32_t kWideLineup = 0x0C2855CC;
    constexpr uint32_t kCreditsWord = 0x0C2D82B0;
    constexpr uint32_t kSprites = 36, kAlphaA = 12, kAlphaB = 16;
    constexpr uint32_t kPlayerRole = 17, kPlayerTeamCode = 1228;
    const float kSpriteX = bits(0x41F00000);           // 30
    const float kSpriteScale = bits(0x3F960000);       // 1.171875
    const float kSpriteZ = bits(0x3B001F74);           // 0.001955
    const float kFadeFrames = bits(0x42200000);        // 40
    const float kTurnScale = bits(0x43360B60);         // 182.044434 (binary angle units per degree)
    const float kTurnRange = bits(0x41400000);         // 12
    const float kRowSpread = bits(0x3FB33333);         // 1.4
    const float kRowX = bits(0x42480000);              // 50
    const float kFrontOffset = bits(0xC00CCCCC);       // -2.2
    const float kLineSpacing = bits(0x3F4CCCCC);       // 0.8
    const float kBackOffset = bits(0xC0000000);        // -2
    constexpr uint32_t kHeadingAway = 49151;

    GuestFrame frame(92);   // r8..r13, fr12..fr15, pr, macl and 44 bytes of locals
    store<int8_t>(frame[4], load<int8_t>(options(context) + kOptionsSide));
    call_game(kFollowCamera);
    if (load<int32_t>(match_state(context) + kStateTimer) < 1200) {
        call_game(kLookAtSave, load<uint32_t>(context.address + kCtxMotion));
        call_game(kThirdMarkerPair);
        namespace vu = gfx::vector_unit;
        const float kModelX = bits(0x42340000);   // 45
        vu::load_identity();
        vu::translate(kModelX, 0.0f, 0.0f);
        const math::SineCosine quarter = math::fsca_sin_cos(16384);
        vu::rotate_y(quarter.sin, quarter.cos);
        const int16_t mode = load<int16_t>(match_state(context) + 8);
        if (mode == 13) {
            call_game(kDrawUnitModel, 28691u);
        } else if (mode == 14) {
            call_game(kDrawUnitModel, 28692u);
        } else {
            call_game(kDrawUnitModel, 28693u);
            vu::load_identity();
            vu::translate(kModelX, 0.0f, 0.0f);
            call_game(kDrawUnitModel, 28694u);
        }
    }

    for (uint32_t i = 0; i < 8; ++i) store<uint8_t>(frame[kSprites] + i, load<uint8_t>(kCreditSprites + i));   // slow_mvn
    const auto sprite = [&](int32_t index) { return static_cast<uint32_t>(load<uint16_t>(frame[kSprites] + 2 * static_cast<uint32_t>(index))); };
    const auto band = [&](int32_t index, float y, float alpha, float first, float last) {
        call_game(kFillAssetBand, sprite(index), kSpriteX, y, kSpriteScale, kSpriteScale, kSpriteZ, alpha, first, last);
    };
    for (int32_t index = 0; index < 4; ++index) {
        const uint32_t state = match_state(context);
        store<uint32_t>(frame[24], state);
        const int32_t timer = load<int32_t>(state + kStateTimer);
        store<float>(frame[0], static_cast<float>(static_cast<int32_t>(600 * static_cast<uint32_t>(index) + static_cast<uint32_t>(timer) - 3300)));
        bool shown = 600.0f > load<float>(frame[0]) && load<float>(frame[0]) > -600.0f;
        if (!shown && timer > 500 && index == 3) shown = true;
        if (!shown) {
            if (!(load<float>(frame[0]) > -720.0f) || index != 2) continue;
        }
        if (index == 3) {
            store<float>(frame[kAlphaA],
                         static_cast<float>(load<int32_t>(match_state(context) + kStateTimer) - 500) / kFadeFrames);
            store<float>(frame[0], load<float>(frame[0]) + bits(0x42B00000));   // + 88
            if (load<float>(frame[kAlphaA]) > 1.0f) store<float>(frame[kAlphaA], 1.0f);
            if (load<float>(frame[kAlphaB]) > 1.0f) store<float>(frame[kAlphaB], 1.0f);
            band(index, load<float>(frame[0]), 1.0f, 0.0f, bits(0x3E700000));                 // 0 .. 0.234375
            store<float>(frame[0], load<float>(frame[0]) + bits(0x43B80000));                   // + 368
            if (bits(0x43200000) > load<float>(frame[0])) store<float>(frame[0], bits(0x43200000));   // at least 160
            band(index, load<float>(frame[0]), load<float>(frame[kAlphaA]), bits(0x3E700000), bits(0x3EF00000));
            const uint32_t again = match_state(context);
            store<uint32_t>(frame[20], again);
            const int32_t now = load<int32_t>(again + kStateTimer);
            if (now >= 1150 || !(now > 900)) continue;
            if (load<int32_t>(match_state(context) + kStateTimer) > 1110) {
                store<float>(frame[kAlphaB],
                             static_cast<float>(1150 - load<int32_t>(match_state(context) + kStateTimer)) / kFadeFrames);
            } else if (load<int32_t>(match_state(context) + kStateTimer) >= 940) {
                store<float>(frame[kAlphaB], 1.0f);
            } else {
                store<float>(frame[kAlphaB],
                             static_cast<float>(load<int32_t>(match_state(context) + kStateTimer) - 900) / kFadeFrames);
            }
            band(index, bits(0x439C0000), load<float>(frame[kAlphaB]), bits(0x3F080000), bits(0x3F140000));   // y 312
        } else if (index == 2) {
            band(index, load<float>(frame[0]), 1.0f, 0.0f, bits(0x3EC80000));
            band(index, load<float>(frame[0]) + bits(0x43600000), 1.0f, bits(0x3EC80000), bits(0x3F0C0000));
            band(index, load<float>(frame[0]) + bits(0x43B00000), 1.0f, bits(0x3F0C0000), bits(0x3F340000));
            band(index, load<float>(frame[0]) + bits(0x43F00000), 1.0f, bits(0x3F340000), 1.0f);
        } else {
            call_game(kFillAssetInfo, sprite(index), kSpriteX, load<float>(frame[0]), kSpriteScale, kSpriteScale,
                      kSpriteZ, 1.0f);
        }
    }

    const int32_t first = static_cast<int16_t>(load<int8_t>(frame[4])) * static_cast<int16_t>(kTeamSize);
    if (load<int32_t>(match_state(context) + kStateTimer) == 5600) {
        for (int32_t index = first; index < first + static_cast<int32_t>(kTeamSize);) {
            const float sign = (index & 1) != 0 ? -1.0f : 1.0f;
            const uint32_t member = player(context, static_cast<uint32_t>(index));
            const float roll = call_game<float>(kRandFloatAbs) * sign;
            const float degrees = kTurnRange * roll + 0.0f;
            store<uint32_t>(member + kPlayerHeading, op_ftrc(degrees * kTurnScale) & 0xFFFF);
            if (++index >= first + static_cast<int32_t>(kTeamSize)) break;
            loop_back_edge(0x0C0C543C);
        }
    }
    const float two = 1.0f + 1.0f;
    if (load<int32_t>(match_state(context) + kStateTimer) == 4000) {
        const float direction = load<int8_t>(frame[4]) == 0 ? 1.0f : -1.0f;
        for (int32_t index = first; index < first + static_cast<int32_t>(kTeamSize);) {
            const uint32_t member = player(context, static_cast<uint32_t>(index));
            store<uint32_t>(member + kPlayerHeading, kHeadingAway);
            const float roll = call_game<float>(kRandFloatAbs);
            store<float>(member + kPlayerX, roll * kRowSpread + kRowX);
            const float z = static_cast<float>(index) * direction;
            store<float>(member + kPlayerZ, two * z + two);
            if (++index >= first + static_cast<int32_t>(kTeamSize)) break;
            loop_back_edge(0x0C0C54EE);
        }
    }

    if (load<int32_t>(match_state(context) + kStateTimer) == 1080) {
        const int32_t start = load<int8_t>(options(context) + kOptionsSide) == 0 ? 0 : static_cast<int32_t>(kTeamSize);
        store<int32_t>(frame[32], start + 11);
        store<int32_t>(frame[28], start + 6);
        store<uint32_t>(frame[8], kLineupAnims);
        for (int32_t index = 0; index < 2 * static_cast<int32_t>(kTeamSize);) {
            const uint32_t member = player(context, static_cast<uint32_t>(index));
            if (index < start || index >= load<int32_t>(frame[32])) {
                store<float>(member + kPlayerX, bits(0x42C80000));   // 100
                store<float>(member + kPlayerY, 0.0f);
                store<float>(member + kPlayerZ, 0.0f);
            } else {
                call_game(kPoseRecordInit, member);
                store<uint32_t>(member + kPlayerFlags, load<uint32_t>(member + kPlayerFlags) & 0xFFFFFE3C);
                store<uint32_t>(member + kPlayerTeamCode, static_cast<uint32_t>(-2));
                if (load<uint32_t>(kWideLineup) != 0) {
                    store<uint32_t>(member + kPlayerHeading, 8192);
                    store<uint32_t>(member + kPlayerFlags, load<uint32_t>(member + kPlayerFlags) | 0x20);
                    store<uint32_t>(member + kPlayerTeamCode, 28);
                } else {
                    store<uint32_t>(member + kPlayerHeading, kHeadingAway);
                }
                store<float>(member + kPlayerY, 0.0f);
                const uint32_t wide = load<uint32_t>(kWideLineup);
                const int32_t position = index - start;
                uint32_t anim;
                if (index < load<int32_t>(frame[28])) {
                    if (wide != 0) {
                        store<float>(member + kPlayerX, bits(0x4240CCCC));   // 48.2
                        if (load<float>(member + kPlayerX) > 0.0f) {
                            store<uint32_t>(member + kPlayerHeading, 0u - load<uint32_t>(member + kPlayerHeading));
                        }
                    } else {
                        store<float>(member + kPlayerX, bits(0x423C0000));   // 47
                    }
                    store<float>(member + kPlayerZ, (static_cast<float>(position) + kFrontOffset) * kLineSpacing);
                    if (index == start) {
                        anim = 2;
                    } else {
                        anim = load<int8_t>(member + kPlayerRole) == 2 ? 1 : 0;
                    }
                    store<uint32_t>(frame[4], anim);
                    call_game(kAnimSet, member, load<uint32_t>(load<uint32_t>(frame[8]) + 4 * load<uint32_t>(frame[4]) + 12),
                              load<uint32_t>(member + kPlayerFlags), 1.0f, 1.0f);
                } else {
                    if (wide != 0) {
                        store<float>(member + kPlayerX, bits(0x4238CCCC));   // 46.2
                        store<uint32_t>(member + kPlayerHeading, 0.0f > load<float>(member + kPlayerX) ? 14336u : 51200u);
                    } else {
                        store<float>(member + kPlayerX, bits(0x42380000));   // 46
                    }
                    store<float>(member + kPlayerZ, (static_cast<float>(position - 6) + kBackOffset) * kLineSpacing);
                    if (load<int8_t>(member + kPlayerRole) == 2) {
                        store<uint32_t>(frame[4], 0);
                    } else {
                        store<uint32_t>(frame[4], op_ftrc(call_game<float>(kRandFloatAbs) * two));
                    }
                    call_game(kAnimSet, member, load<uint32_t>(load<uint32_t>(frame[8]) + 4 * load<uint32_t>(frame[4])),
                              load<uint32_t>(member + kPlayerFlags), 1.0f, 1.0f);
                }
                call_game(kAnimFrame, member);
            }
            ++index;
            loop_back_edge(0x0C0C5578);
        }
    }

    if (load<int32_t>(match_state(context) + kStateTimer) == 360) {
        call_game(kSetDefaultFields, load<uint32_t>(context.address + kCtxDisplay));
        call_game(kSparkleRows);
        store<uint32_t>(kEventMask, 0);
    }
    const uint32_t state = match_state(context);
    const uint32_t timer = load<uint32_t>(state + kStateTimer);
    store<uint32_t>(state + kStateTimer, timer - 1);
    if (timer == 0) {
        store<uint16_t>(kCreditsWord, 0);
        next_step(context);
    }
}

// match_release_slot_table_and_randomize @0C0C5770: leaves the credits. Releases asset group 45 and the group of
// the slot kind 0C2DCEB8, the other side's slot table (block 28691), resets the banners, initialises the motion
// record from the slot record, sets 0C2DCEBC, releases the scene handles, randomises the match timer, updates asset
// slot 25 and sets phase 1; the match state's s16 +6 and the byte 0C25B764 become 6, its +24 word 1800; the fade is
// reset and the step advanced.
void release_slot_table_and_randomize(ContextPointer context) {
    {
        const GuestFrame frame(8);   // pr and a byte: the other side
        store<uint8_t>(frame[0], static_cast<uint8_t>(load<int8_t>(options(context) + kOptionsSide) ^ 1));
        call_game(kGroupReleaseAll, 45u);
        call_game(kGroupReleaseAll, load<uint32_t>(kSlotsByKind + 4 * load<uint32_t>(kSlotKind)));
        call_game(kSlotTableRelease, static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(frame[0]))), kBlock);
        call_game(kResetBanners);
        call_game(kInitFromSlotRecord, load<uint32_t>(context.address + kCtxMotion));
        store<uint32_t>(kReturnFlag, 1);
        call_game(kReleaseSceneHandles);
        call_game(kRandomizeTimer);
        call_game(kSlotUpdate, 25u);
        call_game(kSetPhase, 1u);
        store<int16_t>(match_state(context) + 6, 6);
        store<uint8_t>(0x0C25B764, 6);
        store<uint32_t>(match_state(context) + 24, 1800);
        call_game(kFadeReset);
        next_step(context);
    }
}

}  // namespace vs2::game::match

namespace vs2::game::player {

// player_reset_motion_fade_tail @0C0775E8(record): resets the motion record, sets its limits (+0 = 16, +4 = 10,
// +8 = 0; +108 / +24 / +36 = 0, +112 / +28 / +40 = 0.5, +116 / +32 / +44 = -30) and its byte +176 to 19, resets
// the screen fade and starts fade 3 over 80 frames (a tail call).
void reset_motion_fade_tail(uint32_t record) {
    {
        const GuestFrame frame(8);   // r13 and pr
        call_game(match::kResetMotion, record);
        store<float>(record, match::bits(0x41800000));
        store<float>(record + 4, match::bits(0x41200000));
        for (uint32_t offset : {8u, 108u, 24u, 36u}) store<float>(record + offset, 0.0f);
        for (uint32_t offset : {112u, 28u, 40u}) store<float>(record + offset, match::bits(0x3F000000));
        for (uint32_t offset : {116u, 32u, 44u}) store<float>(record + offset, match::bits(0xC1F00000));
        store<uint8_t>(record + 176, 19);
        call_game(match::kFadeReset);
    }
    tail_call_game(match::kFadeStart, 3u, 80u);
}

// player_reset_motion_turn_limits @0C077870(record): resets the motion record and its turn state, then sets the
// limits +108 / +24 / +36 = 0, +112 / +28 / +40 = 1.5, +116 / +32 / +44 = -40, +0 = 5, +4 = 20, +8 = 25 and the byte
// +176 to 22.
void reset_motion_turn_limits(uint32_t record) {
    const GuestFrame frame(8);   // r13 and pr
    call_game(match::kResetMotion, record);
    call_game(match::kResetTurnState, record);
    for (uint32_t offset : {108u, 24u, 36u}) store<float>(record + offset, 0.0f);
    for (uint32_t offset : {112u, 28u, 40u}) store<float>(record + offset, match::bits(0x3FC00000));
    for (uint32_t offset : {116u, 32u, 44u}) store<float>(record + offset, match::bits(0xC2200000));
    store<float>(record, match::bits(0x40A00000));
    store<float>(record + 4, match::bits(0x41A00000));
    store<float>(record + 8, match::bits(0x41C80000));
    store<uint8_t>(record + 176, 22);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0C4946, match_step_jump_field20_near_store_team, game::match::step_jump_knockout_lineup)
VS2_GAME_FUNCTION(0x0C0C4CE2, match_step_jump_field20_near_init_reset, game::match::step_jump_credits_lineup)
VS2_GAME_FUNCTION(0x0C0C4988, match_rank_and_refresh_frame, game::match::rank_and_refresh_frame)
VS2_GAME_FUNCTION(0x0C0C4C78, match_input_buttons_free_check, game::match::input_buttons_free_check)
VS2_GAME_FUNCTION(0x0C0C4CD2, match_init_state_two_param_sets_then_phase, game::match::init_two_param_sets_then_phase)
VS2_GAME_FUNCTION(0x0C0C4D30, match_release_slots_and_panels, game::match::release_slots_and_panels)
VS2_GAME_FUNCTION(0x0C0C5088, match_backdrop_camera_follow_frame, game::match::backdrop_camera_follow_frame)
VS2_GAME_FUNCTION(0x0C0C5770, match_release_slot_table_and_randomize, game::match::release_slot_table_and_randomize)
VS2_GAME_FUNCTION(0x0C0775E8, player_reset_motion_fade_tail, game::player::reset_motion_fade_tail)
VS2_GAME_FUNCTION(0x0C077870, player_reset_motion_turn_limits, game::player::reset_motion_turn_limits)
