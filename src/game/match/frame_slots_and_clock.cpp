// match_frame_slots_and_clock: the match's per-frame step (reached through match_frame_slots_and_clock_thunk). It
// shows the clock, runs the handler of the match state's mode (+16, table 0C13A030), animates the players, updates
// the player flags, the ring, the pair records, the teams and the AI (each part gated by one of the state bytes
// 0C2E4718..0C2E471D that match_set_state_bytes writes), orders each player's two slot refreshes, then runs the goal
// net, the replay recorder, the match state machine, the camera player, the backdrop and the HUD.
//
// Every loop of the original is entered at its test, whose branch back to the body is the safe point: every pass
// goes through loop_back_edge before its body.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {
namespace {

// Controller (context) fields.
constexpr uint32_t kCtxWorld = 4;        // world record (ring, replay ball words)
constexpr uint32_t kCtxPlayers = 8;      // players record: +0 split refresh flag, +4 mode, +28/+36 team indexes, +80
constexpr uint32_t kCtxIdleRecord = 16;
constexpr uint32_t kCtxSlotRecord = 20;  // its s8 +127 names a player
constexpr uint32_t kCtxCamera = 28;      // the camera / followed player record
constexpr uint32_t kCtxPairRecord = 40;
constexpr uint32_t kCtxTeamDispatch = 44, kCtxPlayerDispatch = 48;
constexpr uint32_t kCtxState = 52;       // match state: s16 +4 mode, s16 +16 sub-mode, +36 frame counter
constexpr uint32_t kCtxActionTable = 56; // per-action records, indexed by the player's s16 +68
constexpr uint32_t kCtxTeams = 76;       // the two team records
constexpr uint32_t kCtxPhaseRecords = 84;
constexpr uint32_t kCtxOwnerRecords = 100;
constexpr uint32_t kCtxObjects = 196;    // the player records by number
constexpr uint32_t kTeamBytes = 8;       // two team pointers

// Team record fields.
constexpr uint32_t kTeamCode = 0;        // s8: indexes the controller's phase records
constexpr uint32_t kTeamFirstPlayer = 4, kTeamSecondPlayer = 8, kTeamLastPlayer = 44;
constexpr uint32_t kTeamRowByte = 124, kTeamPhaseFlag = 292, kTeamHeldPlayer = 776;

// Player (object) and slot record fields.
constexpr uint32_t kObjectTeamByte = 12, kObjectPhaseCode = 14, kObjectByte19 = 19, kObjectFlags = 24;
constexpr uint32_t kObjectAction = 68, kObjectByte3774 = 3774;
constexpr uint32_t kObjectSlotRecord = 3328;
constexpr uint32_t kSlotIndex = 8, kSlotBound = 208, kSlotHeld = 236, kSlotChain = 628, kSlotKind = 964;

// The state bytes.
constexpr uint32_t kAnimateAll = 0x0C2E4718, kRing = 0x0C2E471A, kPairs = 0x0C2E471B, kTeams = 0x0C2E471C,
                   kAnimateChanged = 0x0C2E471D;

constexpr uint32_t kHudShowClock = 0x0C0E98F8;       // hud_show_clock_each_second()
constexpr uint32_t kModeHandlers = 0x0C13A030;       // handler per match sub-mode
constexpr uint32_t kPlayerAnimFrame = 0x0C0DA840;    // player_anim_frame(player)
constexpr uint32_t kRingFrame = 0x0C071308;          // match_ring_frame(world)
constexpr uint32_t kReplaySnapshot = 0x0C073110;     // match_replay_snapshot_to_ring(world)
constexpr uint32_t kClearRoundFlags = 0x0C0FF0E8;    // team_clear_round_flags(team)
constexpr uint32_t kFindContactSlot = 0x0C1025B4;    // player_find_contact_slot(team)
constexpr uint32_t kPairInit = 0x0C07A86A;           // object_pair_init(pair, first, second)
constexpr uint32_t kPairStepA = 0x0C07A904;          // ai_pair_step_a_separation_scan(pair)
constexpr uint32_t kPlayersFrameStep = 0x0C095D2E;   // ai_players_frame_step(players)
constexpr uint32_t kStateFrameRefresh = 0x0C0E5F60;  // ai_state_frame_refresh(slot record)
constexpr uint32_t kTeamFrameUpdate = 0x0C0FF0B8;    // match_team_frame_update(team)
constexpr uint32_t kResetWhenIdle = 0x0C0F8660;      // player_reset_when_idle(record)
constexpr uint32_t kPairStepEntry = 0x0C0961E6;      // ai_pair_step_entry(players)
constexpr uint32_t kFollowActiveSlot = 0x0C0FF6E6;   // team_follow_active_slot(team)
constexpr uint32_t kPairDistance = 0x0C096240;       // ai_pair_distance_to_record(players)
constexpr uint32_t kTickTimer600 = 0x0C1000B2;       // player_tick_timer_600(team)
constexpr uint32_t kRefreshChanges = 0x0C0FF846;     // team_refresh_changes(team)
constexpr uint32_t kLoadOwnerStatus = 0x0C07EFD4;    // ai_load_owner_status(record)
constexpr uint32_t kTeamDispatch = 0x0C104F60;       // team_dispatch_by_mode(record, code)
constexpr uint32_t kPlayerDispatch = 0x0C102C08;     // player_dispatch_by_mode(record, code)
constexpr uint32_t kPhaseTick = 0x0C09CBD2;          // ai_phase_tick(phase record)
constexpr uint32_t kPlayerAiTick = 0x0C0E66DC;       // player_ai_tick(slot record)
constexpr uint32_t kRefreshAiMode = 0x0C0E6856;      // player_refresh_slot_ai_mode(slot record)
constexpr uint32_t kRefreshUpdatePair = 0x0C0E688E;  // player_refresh_slot_frame_update_pair(slot record)
constexpr uint32_t kListAFirstByte = 0x0C0E51EA;     // player_list_a_first_byte(team byte)
constexpr uint32_t kListBFirstByte = 0x0C0E523E;     // player_list_b_first_byte(team byte)
constexpr uint32_t kCheckActionChain = 0x0C06FAF4;   // ai_check_action_chain(chain, player)
constexpr uint32_t kStepPlayerState = 0x0C06D564;    // ai_step_player_state(chain, player)
constexpr uint32_t kDrawPlayerInfo = 0x0C09AB54;     // hud_draw_player_info(value)
constexpr uint32_t kPairStepB = 0x0C07A918;          // ai_pair_step_b_shift_separate(pair)
constexpr uint32_t kCollectMidpoints = 0x0C07AAB2;   // ai_collect_pair_midpoints(pair)
constexpr uint32_t kGoalNetUpdate = 0x0C0CBB24;      // goal_net_update()
constexpr uint32_t kReplayRecordFrame = 0x0C0CDBAC;  // replay_record_frame()
constexpr uint32_t kStateStep = 0x0C094094;          // match_state_step(code)
constexpr uint32_t kPlayerStepFrame = 0x0C077230;    // player_step_frame(record)
constexpr uint32_t kBackdropFollow = 0x0C0EA0EC;     // backdrop_follow_camera()
constexpr uint32_t kCameraLookAt = 0x0C076E9C;       // gfx_camera_look_at_obj_save(record)
constexpr uint32_t kHudDrawMain = 0x0C08C874;        // hud_draw_main()
constexpr uint32_t kHudDrawUnitRow = 0x0C0E8DA6;     // hud_draw_unit_row(side, count)

constexpr uint32_t kPaused = 0x0C2D82B0;             // s16: non-zero skips the match step
constexpr uint32_t kPanelValue = 0x0C2E4974;
constexpr uint32_t kReplayFrames = 0x0C29E154;       // s32 counted in sub-mode 10
constexpr uint32_t kStateCode = 0x0C2E208C;

constexpr int16_t kPlayMode = 3;
constexpr uint32_t kAnimateFlag = 512, kKeepFlag = 1024, kClearedFlag = 2048, kSet256 = 256;

uint32_t ctx(ContextPointer context, uint32_t offset) { return load<uint32_t>(context.address + offset); }
uint32_t state(ContextPointer context) { return ctx(context, kCtxState); }
int16_t sub_mode(ContextPointer context) { return load<int16_t>(state(context) + 16); }
uint32_t player(ContextPointer context, int32_t number) {
    return load<uint32_t>(context.address + kCtxObjects + 4 * static_cast<uint32_t>(number));
}
uint32_t slot_record(ContextPointer context, int32_t number) { return load<uint32_t>(player(context, number) + kObjectSlotRecord); }
int32_t team_word(uint32_t team, uint32_t offset) { return load<int32_t>(team + offset); }

// The clock is shown and the unit rows drawn in play mode, except in sub-modes 11, 15 and from 20 on.
bool clock_sub_mode(ContextPointer context) {
    const uint32_t matchState = state(context);
    return load<int16_t>(matchState + 4) == kPlayMode && load<int16_t>(matchState + 16) != 11 &&
           load<int16_t>(matchState + 16) != 15 && load<int16_t>(matchState + 16) < 20;
}

// The team record of a side, chosen by the players record's word +28 (side 0) or +36 (side 1).
uint32_t side_team(ContextPointer context, int32_t side) {
    const uint32_t index = load<uint32_t>(ctx(context, kCtxPlayers) + (side == 0 ? 28 : 36));
    return load<uint32_t>(context.address + kCtxTeams + 4 * index);
}

// Calls `step` for every player number from the team's first to its last, the loop safe point at `loopHead`.
template <typename Step>
void for_team_players(uint32_t team, uint32_t firstField, uint32_t loopHead, Step step) {
    for (int32_t number = team_word(team, firstField); number <= team_word(team, kTeamLastPlayer); ++number) {
        loop_back_edge(loopHead);
        step(number);
    }
}

void animate_players(ContextPointer context, uint32_t frame) {
    if (load<int8_t>(kAnimateAll) != 0) {
        store<uint32_t>(frame, 0);
        while (load<uint32_t>(frame) < kTeamBytes) {
            loop_back_edge(0x0C0BDA84);
            const uint32_t team = load<uint32_t>(context.address + kCtxTeams + load<uint32_t>(frame));
            store<uint32_t>(frame + 4, team);
            for (int32_t number = team_word(team, kTeamFirstPlayer);
                 number <= load<int32_t>(load<uint32_t>(frame + 4) + kTeamLastPlayer); ++number) {
                loop_back_edge(0x0C0BDA96);
                call_game(kPlayerAnimFrame, player(context, number));
            }
            store<uint32_t>(frame, load<uint32_t>(frame) + 4);
        }
    } else if (load<int8_t>(kAnimateChanged) != 0) {
        store<uint32_t>(frame, 0);
        while (load<uint32_t>(frame) < kTeamBytes) {
            loop_back_edge(0x0C0BDB28);
            const uint32_t team = load<uint32_t>(context.address + kCtxTeams + load<uint32_t>(frame));
            store<uint32_t>(frame + 4, team);
            for (int32_t number = team_word(team, kTeamFirstPlayer);
                 number <= load<int32_t>(load<uint32_t>(frame + 4) + kTeamLastPlayer); ++number) {
                loop_back_edge(0x0C0BDB3A);
                const uint32_t record = player(context, number);
                if (load<int8_t>(record + kObjectByte19) != load<int8_t>(record + kObjectByte3774)) {
                    store<uint32_t>(record + kObjectFlags, load<uint32_t>(record + kObjectFlags) | kAnimateFlag);
                    call_game(kPlayerAnimFrame, record);
                }
            }
            store<uint32_t>(frame, load<uint32_t>(frame) + 4);
        }
    }
}

// For the 22 players: unless the s32 at the head of the player's action record is in 549..638 (kept in the local
// word), a player with flag 512 has it replaced by 1024 (2048 cleared) and gains 256 when the action record's byte
// +25 has bit 0x20.
void update_player_flags(ContextPointer context, uint32_t frame) {
    constexpr uint32_t kPlayerBytes = 88;
    constexpr int32_t kFirstKept = 549, kLastKept = 638;
    for (uint32_t offset = 0; offset < kPlayerBytes; offset += 4) {
        loop_back_edge(0x0C0BDB82);
        const uint32_t record = load<uint32_t>(context.address + kCtxObjects + offset);
        const uint32_t action = load<uint32_t>(ctx(context, kCtxActionTable) +
                                               4 * static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(record + kObjectAction))));
        const int32_t code = load<int32_t>(action);
        store<int32_t>(frame, code);
        if (code >= kFirstKept && load<int32_t>(frame) <= kLastKept) continue;
        if ((load<uint32_t>(record + kObjectFlags) & kAnimateFlag) != kAnimateFlag) continue;
        store<uint32_t>(record + kObjectFlags, load<uint32_t>(record + kObjectFlags) & ~kAnimateFlag);
        store<uint32_t>(record + kObjectFlags, (load<uint32_t>(record + kObjectFlags) | kKeepFlag) & ~kClearedFlag);
        if ((load<int8_t>(action + 25) & 0x20) != 0)
            store<uint32_t>(record + kObjectFlags, load<uint32_t>(record + kObjectFlags) | kSet256);
    }
}

// The slot refresh pair of one slot record: the AI mode first, or the frame-update pair first.
void refresh_slot(uint32_t record, bool modeFirst) {
    if (modeFirst) {
        call_game(kRefreshAiMode, record);
        call_game(kRefreshUpdatePair, record);
    } else {
        call_game(kRefreshUpdatePair, record);
        call_game(kRefreshAiMode, record);
    }
}

int8_t list_byte(uint32_t function, uint32_t teamByteOwner) {
    return static_cast<int8_t>(call_game<uint32_t>(function, static_cast<int32_t>(load<int8_t>(teamByteOwner + kObjectTeamByte))));
}

// Whether a player of the side refreshes its AI mode first (the word 1 the original keeps in its local table at
// frame + 16, indexed by the slot record's word +8). `first` is the side's first player record.
bool mode_first(ContextPointer context, uint32_t frame, uint32_t team, uint32_t first, int32_t number,
                uint32_t slot) {
    constexpr uint32_t kWorldFocusPlayer = 14504, kWorldFocusLock = 14680, kPlayersFocus = 80;
    if (load<uint8_t>(slot + kSlotHeld) == 1) return true;
    const uint32_t players = ctx(context, kCtxPlayers);
    if (load<uint32_t>(players + 4) == 3 && load<int32_t>(ctx(context, kCtxWorld) + kWorldFocusPlayer) == number &&
        load<int32_t>(players + kPlayersFocus) == number && load<int8_t>(ctx(context, kCtxWorld) + kWorldFocusLock) == 0)
        return false;
    if (load<uint32_t>(frame + 8) != 0 && list_byte(kListAFirstByte, first) == 2) return true;
    if (load<int32_t>(frame + 4) == 1 && list_byte(kListBFirstByte, first) == 10) return true;
    const uint8_t bound = load<uint8_t>(load<uint32_t>(frame) + kSlotBound);
    if (bound != 4 && bound != 0) return false;
    const uint8_t kind = load<uint8_t>(load<uint32_t>(frame) + kSlotKind);
    if (kind == 4) return true;
    if (kind == 2 || kind == 1 || kind == 3 || kind == 5 || kind == 7 || kind == 6) {
        if (load<uint32_t>(frame + 12) != 0) {
            if (list_byte(kListAFirstByte, first) == 9) return true;
            if (list_byte(kListAFirstByte, first) == 5) return true;
        }
        if (load<int32_t>(frame + 4) == 1) {
            if (list_byte(kListBFirstByte, first) == 9) return true;
            if (list_byte(kListBFirstByte, first) == 4) return true;
        }
        if (load<int32_t>(team + kTeamHeldPlayer) == number) return true;
        return load<int8_t>(ctx(context, kCtxSlotRecord) + 127) == number;
    }
    return load<int32_t>(team + kTeamHeldPlayer) == number;
}

// The per-side AI step: the side's dispatch and phase tick, every player's AI tick, then each player's slot refresh
// pair in the order its state asks for.
void step_side(ContextPointer context, uint32_t frame, int32_t side) {
    const uint32_t team = side_team(context, side);
    if (side == 0)
        call_game(kTeamDispatch, ctx(context, kCtxTeamDispatch), static_cast<int32_t>(load<int8_t>(team + kTeamCode)));
    else
        call_game(kPlayerDispatch, ctx(context, kCtxPlayerDispatch), static_cast<int32_t>(load<int8_t>(team + kTeamCode)));
    call_game(kPhaseTick, load<uint32_t>(context.address + kCtxPhaseRecords +
                                         4 * signed_index(load<int8_t>(team + kTeamCode))));
    for_team_players(team, kTeamSecondPlayer, 0x0C0BDDCC,
                     [&](int32_t number) { call_game(kPlayerAiTick, slot_record(context, number)); });
    if (load<uint32_t>(ctx(context, kCtxPlayers)) != 0) {
        for_team_players(team, kTeamFirstPlayer, 0x0C0BDDF4, [&](int32_t number) {
            const uint32_t slot = slot_record(context, number);
            refresh_slot(slot, false);
        });
        return;
    }
    // The first player: its order follows its phase record's byte +8 (0, 2, 3 and 4: frame-update pair first).
    const uint32_t first = player(context, team_word(team, kTeamFirstPlayer));
    const uint32_t firstSlot = load<uint32_t>(first + kObjectSlotRecord);
    const uint32_t phase = load<uint32_t>(context.address + kCtxPhaseRecords + 4 * signed_index(load<int8_t>(first + kObjectPhaseCode)));
    const uint8_t phaseState = load<uint8_t>(phase + 8);
    refresh_slot(firstSlot, !(phaseState == 0 || phaseState == 2 || phaseState == 3 || phaseState == 4));
    store<uint32_t>(frame + 8, load<uint32_t>(frame + 4) == 0 ? 1 : 0);
    store<uint32_t>(frame + 12, load<uint32_t>(frame + 4) == 0 ? 1 : 0);
    const uint32_t table = frame + 16;
    for_team_players(team, kTeamSecondPlayer, 0x0C0BDEB6, [&](int32_t number) {
        const uint32_t slot = slot_record(context, number);
        store<uint32_t>(frame, slot);
        const bool modeFirst = mode_first(context, frame, team, first, number, slot);
        store<uint32_t>(table + 4 * load<uint32_t>(load<uint32_t>(frame) + kSlotIndex), modeFirst ? 1 : 0);
    });
    for_team_players(team, kTeamSecondPlayer, 0x0C0BE024, [&](int32_t number) {
        const uint32_t slot = slot_record(context, number);
        refresh_slot(slot, load<uint32_t>(table + 4 * load<uint32_t>(slot + kSlotIndex)) == 1);
    });
}

// Both sides' players through one AI routine (chain record +628 of the slot record, player record).
void chain_sides(ContextPointer context, uint32_t frame, uint32_t function, uint32_t sideHead, uint32_t playerHead) {
    store<uint32_t>(frame + 4, 0);
    while (load<int32_t>(frame + 4) < 2) {
        loop_back_edge(sideHead);
        const uint32_t team = side_team(context, load<int32_t>(frame + 4));
        for_team_players(team, kTeamFirstPlayer, playerHead, [&](int32_t number) {
            const uint32_t record = player(context, number);
            store<uint32_t>(frame, record);
            call_game(function, load<uint32_t>(record + kObjectSlotRecord) + kSlotChain, record);
        });
        store<uint32_t>(frame + 4, load<uint32_t>(frame + 4) + 1);
    }
}

void step_teams(ContextPointer context, uint32_t frame) {
    if (load<int8_t>(kTeams) != 0) {
        for (uint32_t offset = 0; offset < kTeamBytes; offset += 4) {
            loop_back_edge(0x0C0BDC78);
            const uint32_t team = load<uint32_t>(context.address + kCtxTeams + offset);
            store<uint32_t>(frame, team);
            for (int32_t number = team_word(team, kTeamFirstPlayer);
                 number <= load<int32_t>(load<uint32_t>(frame) + kTeamLastPlayer); ++number) {
                loop_back_edge(0x0C0BDC88);
                call_game(kStateFrameRefresh, slot_record(context, number));
            }
        }
        for (uint32_t offset = 0; offset < kTeamBytes; offset += 4) {
            loop_back_edge(0x0C0BDCB2);
            call_game(kTeamFrameUpdate, load<uint32_t>(context.address + kCtxTeams + offset));
        }
        call_game(kResetWhenIdle, ctx(context, kCtxIdleRecord));
        call_game(kPairStepEntry, ctx(context, kCtxPlayers));
        for (uint32_t offset = 0; offset < kTeamBytes; offset += 4) {
            loop_back_edge(0x0C0BDCD4);
            call_game(kFollowActiveSlot, load<uint32_t>(context.address + kCtxTeams + offset));
        }
        call_game(kPairDistance, ctx(context, kCtxPlayers));
    }
    for (uint32_t offset = 0; offset < kTeamBytes; offset += 4) {
        loop_back_edge(0x0C0BDD24);
        const uint32_t team = load<uint32_t>(context.address + kCtxTeams + offset);
        if (load<int8_t>(kTeams) == 0 && sub_mode(context) != 11 &&
            (sub_mode(context) != 1 || load<uint32_t>(team + kTeamPhaseFlag) != 1))
            continue;
        call_game(kTickTimer600, team);
        call_game(kRefreshChanges, team);
    }
    if (load<int8_t>(kTeams) == 0) return;
    for (uint32_t offset = 0; offset < kTeamBytes; offset += 4) {
        loop_back_edge(0x0C0BDD70);
        call_game(kLoadOwnerStatus, load<uint32_t>(context.address + kCtxOwnerRecords + offset));
    }
    store<uint32_t>(frame + 4, 0);
    while (load<int32_t>(frame + 4) < 2) {
        loop_back_edge(0x0C0BDD84);
        step_side(context, frame, load<int32_t>(frame + 4));
        store<uint32_t>(frame + 4, load<uint32_t>(frame + 4) + 1);
    }
    chain_sides(context, frame, kCheckActionChain, 0x0C0BE074, 0x0C0BE0A2);
    chain_sides(context, frame, kStepPlayerState, 0x0C0BE0D8, 0x0C0BE100);
}

}  // namespace

void frame_slots_and_clock(ContextPointer context) {
    GuestFrame frame(88);   // r8..r13, pr and 60 bytes of locals
    const uint32_t locals = frame[0];
    if (load<int16_t>(kPaused) != 0) {
        call_game(kCameraLookAt, ctx(context, kCtxCamera));
    } else {
        if (clock_sub_mode(context)) call_game(kHudShowClock);
        call_game(load<uint32_t>(kModeHandlers + 4 * static_cast<uint32_t>(static_cast<int32_t>(sub_mode(context)))));
        animate_players(context, locals);
        if (load<int8_t>(kAnimateAll) != 0) update_player_flags(context, locals);
        if (load<int8_t>(kRing) != 0) {
            call_game(kRingFrame, ctx(context, kCtxWorld));
            call_game(kReplaySnapshot, ctx(context, kCtxWorld));
        }
        for (uint32_t offset = 0; offset < kTeamBytes; offset += 4) {
            loop_back_edge(0x0C0BDC28);
            call_game(kClearRoundFlags, load<uint32_t>(context.address + kCtxTeams + offset));
        }
        if (load<int8_t>(kPairs) != 0) {
            const uint32_t second = call_game<uint32_t>(kFindContactSlot, ctx(context, kCtxTeams + 4));
            uint32_t first;
            {
                PushedWords pushed{second};
                first = call_game<uint32_t>(kFindContactSlot, ctx(context, kCtxTeams));
            }
            call_game(kPairInit, ctx(context, kCtxPairRecord), first, second);
            call_game(kPairStepA, ctx(context, kCtxPairRecord));
        }
        call_game(kPlayersFrameStep, ctx(context, kCtxPlayers));
        step_teams(context, locals);
        if (sub_mode(context) < 20) call_game(kDrawPlayerInfo, load<uint32_t>(kPanelValue));
        if (load<int8_t>(kPairs) != 0) {
            call_game(kPairStepB, ctx(context, kCtxPairRecord));
            call_game(kCollectMidpoints, ctx(context, kCtxPairRecord));
        }
        call_game(kGoalNetUpdate);
        if (load<int16_t>(state(context) + 4) == kPlayMode) {
            if (sub_mode(context) == 10) store<int32_t>(kReplayFrames, load<int32_t>(kReplayFrames) + 1);
            if (load<int32_t>(kReplayFrames) <= 60) call_game(kReplayRecordFrame);
        }
        call_game(kStateStep, load<uint32_t>(kStateCode));
        call_game(kPlayerStepFrame, ctx(context, kCtxCamera));
        call_game(kBackdropFollow);
    }
    call_game(kHudDrawMain);
    if (clock_sub_mode(context)) {
        call_game(kHudDrawUnitRow, 0, static_cast<int32_t>(load<int8_t>(ctx(context, kCtxTeams) + kTeamRowByte)));
        call_game(kHudDrawUnitRow, 1, static_cast<int32_t>(load<int8_t>(ctx(context, kCtxTeams + 4) + kTeamRowByte)));
    }
    const uint32_t frames = state(context) + 36;
    store<uint32_t>(frames, load<uint32_t>(frames) + 1);
}

// match_frame_slots_and_clock_thunk: a jump to match_frame_slots_and_clock with the registers as they are.
void frame_slots_and_clock_thunk() {
    constexpr uint32_t kFrameSlotsAndClock = 0x0C0BDA22;
    tail_call_game(kFrameSlotsAndClock);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0BDA22, match_frame_slots_and_clock, game::match::frame_slots_and_clock)
VS2_GAME_FUNCTION(0x0C0981CA, match_frame_slots_and_clock_thunk, game::match::frame_slots_and_clock_thunk)
