// The two per-player action dispatchers by event list: player_act_submit_vel_dispatch (list a, 0C2C034C) and
// player_action_submit_dispatch (list b, 0C2C042C). Each finds the player's entry in its list and runs the handler
// of the entry's action byte (+4 of the 20-byte entry), whose result becomes the AI record's state byte +964.
// The dispatch bodies are also entered directly (the "entry_plus" addresses 0C0DE95C and 0C0DB000).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSetTargetPos = 0x0C0C869C;   // player_set_target_pos(record, mode, heading, x, z)
constexpr uint32_t kPlayerNumber = 12, kPlayerX = 1136, kPlayerZ = 1144, kPlayerAi = 3328;
constexpr uint32_t kAiInList = 216, kAiHeading = 204, kAiState = 964;
constexpr uint32_t kCtxState = 8, kCtxClock = 52, kClockPhase = 16, kClockFrames = 36;
constexpr uint32_t kEntryBytes = 20;

// Handlers of list a by action byte 1..33 (the original's jump table at 0C0DE998).
constexpr uint32_t kListAHandlers[] = {
    0x0C0DEAFC,  //  1 player_act_table_submit
    0x0C0DF114,  //  2 player_act_timed_submit_list_a_steering
    0x0C0DF09E,  //  3 player_move_to_default_cycle
    0x0C0DEBB4,  //  4 player_act_aim_submit
    0x0C0DEC92,  //  5 player_act_timer_check
    0x0C0DECCC,  //  6 player_action_always_one
    0x0C0DED7C,  //  7 ai_state6_or_chase_ball
    0x0C0DECD0,  //  8 player_act_slot_submit_after_delay
    0x0C0DEEB0,  //  9 player_act_walk_to_ai_point_against
    0x0C0DEB48,  // 10 player_act_slot_submit_refined
    0x0C0DEC24,  // 11 player_act_slot_submit_checked
    0x0C0DF808,  // 12 player_request_team_target
    0x0C0DFA54,  // 13 player_act_submit_vel
    0x0C0DF600,  // 14 player_target_step_small
    0x0C0DFA8A,  // 15 player_target_pose_nudge_alt
    0x0C0DF55C,  // 16 ai_random_side_step
    0x0C0DF374,  // 17 player_act_submit_slot_point_then_mark
    0x0C0DEC92,  // 18 player_act_timer_check
    0x0C0DED7C,  // 19 ai_state6_or_chase_ball
    0x0C0DECD0,  // 20 player_act_slot_submit_after_delay
    0x0C0DF3C8,  // 21 player_act_submit_ctx14_point58_then_mark
    0x0C0DF410,  // 22 player_act_submit_ctx18_point10_then_mark
    0x0C0DFA54,  // 23 player_act_submit_vel
    0x0C0DF458,  // 24 ai_apply_action_target
    0x0C0DF8A4,  // 25 player_request_target_position
    0x0C0DF808,  // 26 player_request_team_target
    0x0C0DF646,  // 27 player_action_submit_target_for_replay
    0x0C0DF600,  // 28 player_target_step_small
    0x0C0DF9D0,  // 29 player_act_submit_scaled
    0x0C0DF67A,  // 30 player_act_shadow_opponent
    0x0C0DFA0A,  // 31 player_target_pose_nudge
    0x0C0DF920,  // 32 player_target_step_medium
    0x0C0DFACC,  // 33 player_target_step_tail
};

// Handlers of list b by action byte 1..25 (the original's jump table at 0C0DB03C).
constexpr uint32_t kListBHandlers[] = {
    0x0C0DB174,  //  1 player_move_slot
    0x0C0DB280,  //  2 player_act_approach_partner
    0x0C0DB46A,  //  3 player_act_aim_submit_then_mark
    0x0C0DB21C,  //  4 player_check_action_5
    0x0C0DB1C4,  //  5 player_check_action_3
    0x0C0DB1C0,  //  6 player_check_slot_thunk
    0x0C0DB1F0,  //  7 player_check_action_4
    0x0C0DB776,  //  8 player_act_press_holder
    0x0C0DBBB6,  //  9 player_act_walk_to_ai_point_thunk
    0x0C0DB248,  // 10 player_run_event_slot
    0x0C0DBB50,  // 11 player_act_submit_partner_point
    0x0C0DB4DC,  // 12 player_hold_line_step
    0x0C0DB6C4,  // 13 player_act_apply_preset_and_hold
    0x0C0DC426,  // 14 player_action_submit_flags
    0x0C0DC39A,  // 15 player_action_submit_ground
    0x0C0DC3E4,  // 16 player_set_target_pos_nudge
    0x0C0DB174,  // 17 player_move_slot
    0x0C0DB248,  // 18 player_run_event_slot
    0x0C0DC504,  // 19 player_move_or_random_step
    0x0C0DC492,  // 20 player_action_submit_speed
    0x0C0DC426,  // 21 player_action_submit_flags
    0x0C0DC6FE,  // 22 player_action_submit_target
    0x0C0DC632,  // 23 player_action_submit_zero
    0x0C0DC680,  // 24 player_set_target_pos_checked
    0x0C0DC5E8,  // 25 player_action_submit_pos
};

constexpr uint32_t kListAEntries = 0x0C2C0350, kListBEntries = 0x0C2C0430;   // action byte of entry 0

// The shared dispatch body: the handler of the action byte of entry `index` (one of `count` handlers, byte - 1 as
// an unsigned index) runs with (player, index) and its result is stored as the AI state byte. Returns what the
// original leaves in r0: the handler's result, or byte - 1 when there is no handler.
template <size_t count>
int32_t dispatch_entry(uint32_t player, int32_t index, uint32_t actionBytes, const uint32_t (&handlers)[count]) {
    const GuestFrame frame(12);   // r13, r12 and pr
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t slot = load<uint8_t>(actionBytes + kEntryBytes * static_cast<uint32_t>(index)) - 1u;
    if (slot >= count) return static_cast<int32_t>(slot);
    const int32_t result = call_game<int32_t>(handlers[slot], player, index);
    store<uint8_t>(ai + kAiState, static_cast<uint8_t>(result));
    return result;
}

// The common head: the AI record's +216 marks whether the player is in the list (`index` not -1). In clock phase 6
// past frame 30 (and with `phaseApplies`) the player's target becomes his own position (mode 1, the AI heading
// +204) and the state byte 7; else a listed player is dispatched, and an unlisted one gets state 7 at his own
// position too when the match state's first word is set, else state 8.
template <size_t count>
int32_t dispatch_listed(uint32_t player, int32_t index, ContextPointer context, bool phaseApplies,
                        uint32_t actionBytes, const uint32_t (&handlers)[count]) {
    constexpr int32_t kNotListed = -1;
    bool placeAtOwn;
    {
        const GuestFrame frame(12);   // r13, r12 and pr
        const uint32_t ai = load<uint32_t>(player + kPlayerAi);
        store<uint8_t>(ai + kAiInList, index == kNotListed ? 0 : 1);
        const uint32_t clock = load<uint32_t>(context.address + kCtxClock);
        placeAtOwn = load<int16_t>(clock + kClockPhase) == 6 && phaseApplies &&
                     load<int32_t>(clock + kClockFrames) > 30;
        if (!placeAtOwn && index == kNotListed) {
            if (load<uint32_t>(load<uint32_t>(context.address + kCtxState)) == 0) {
                store<uint8_t>(ai + kAiState, 8);
                return static_cast<int32_t>(kAiState);
            }
            placeAtOwn = true;
        }
        if (placeAtOwn) {
            call_game(kSetTargetPos, ai, 1u, load<uint32_t>(ai + kAiHeading), load<float>(player + kPlayerX),
                      load<float>(player + kPlayerZ));
            store<uint8_t>(ai + kAiState, 7);
            return static_cast<int32_t>(kAiState);
        }
    }
    return dispatch_entry(player, index, actionBytes, handlers);
}

}  // namespace

// List a (player_list_a_index_of_player).
int32_t act_submit_vel_dispatch(uint32_t player, ContextPointer context) {
    constexpr uint32_t kListIndex = 0x0C0E511E;   // player_list_a_index_of_player(number) -> index or -1
    int32_t index;
    {
        const GuestFrame frame(12);   // r13, r12 and pr
        index = call_game<int32_t>(kListIndex, static_cast<int32_t>(load<int8_t>(player + kPlayerNumber)));
    }
    return dispatch_listed(player, index, context, true, kListAEntries, kListAHandlers);
}
int32_t act_submit_vel_dispatch_entry(uint32_t player, int32_t index) {
    return dispatch_entry(player, index, kListAEntries, kListAHandlers);
}

// List b (player_list_b_index_of_player); the phase-6 placement also needs the player's number to differ from the
// match state's word +124.
int32_t action_submit_dispatch(uint32_t player, ContextPointer context) {
    constexpr uint32_t kListIndex = 0x0C0E5198;   // player_list_b_index_of_player(number) -> index or -1
    constexpr uint32_t kStateNumber = 124;
    int32_t index;
    {
        const GuestFrame frame(12);   // r13, r12 and pr
        index = call_game<int32_t>(kListIndex, static_cast<int32_t>(load<int8_t>(player + kPlayerNumber)));
    }
    const int32_t number = load<int8_t>(player + kPlayerNumber);
    const bool otherPlayer =
        number != load<int32_t>(load<uint32_t>(context.address + kCtxState) + kStateNumber);
    return dispatch_listed(player, index, context, otherPlayer, kListBEntries, kListBHandlers);
}
int32_t action_submit_dispatch_entry(uint32_t player, int32_t index) {
    return dispatch_entry(player, index, kListBEntries, kListBHandlers);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DE800, player_act_submit_vel_dispatch, game::player::act_submit_vel_dispatch)
VS2_GAME_FUNCTION(0x0C0DE95C, player_act_submit_vel_dispatch_entry_plus_348_bytes, game::player::act_submit_vel_dispatch_entry)
VS2_GAME_FUNCTION(0x0C0DAE5C, player_action_submit_dispatch, game::player::action_submit_dispatch)
VS2_GAME_FUNCTION(0x0C0DB000, player_action_submit_dispatch_entry_plus_420_bytes, game::player::action_submit_dispatch_entry)
