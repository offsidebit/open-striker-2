// AI action selection for one player per frame: primes the AI step record from the player's slot, then walks a
// fixed priority list of checks and actions; the first that applies refreshes the team's slot table with a stage
// value and stores the heading the step aims at (+8).
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

// AI step record.
constexpr uint32_t kStepPhase = 0x00;         // signed byte: phase, passed to the slot-table refresh
constexpr uint32_t kStepStage = 0x03;         // byte: 1 or 2 after the snap / clear actions, 0 after a reset
constexpr uint32_t kStepSide = 0x04;          // word: the player's side byte
constexpr uint32_t kStepHeading = 0x08;       // word: heading the step aims at
constexpr uint32_t kStepSlotHeading = 0x0C;   // word: the slot's heading
constexpr uint32_t kStepTeamHeading = 0x10;   // word: the team's heading
constexpr uint32_t kStepRestHeading = 24;     // word: heading used after a reset
constexpr uint32_t kStepHoldHeading = 28;     // word: heading used while holding
constexpr uint32_t kStepRank = 32;            // byte: rank phase of the player's slot
constexpr uint32_t kStepSubState = 33;        // byte: 1 or 2 select stage 2 or 4
constexpr uint32_t kStepForced = 40;          // word: 1 forces stage 4

// Player, slot and team records.
constexpr uint32_t kPlayerSide = 12;          // signed byte
constexpr uint32_t kPlayerSlot = 14;          // signed byte: slot index
constexpr uint32_t kPlayerTeam = 0xD00;       // word: team record
constexpr uint32_t kContextSlots = 76;        // in the context: slot records by slot index
constexpr uint32_t kSlotHeading = 100;        // u16 of a slot record
constexpr uint32_t kTeamHeading = 124;        // u16 of the team record
constexpr uint32_t kTeamTactic = 178;         // signed byte of the team record: 0..3 pick the window action

constexpr int32_t kStageForced = 4;
constexpr int32_t kStageAlternate = 2;

constexpr uint32_t kSlotRankPhase = 0x0C07EF50;   // ai_slot_rank_phase(slot index)
constexpr uint32_t kRefresh = 0x0C0E7654;         // player_refresh_slot_table(team, stage)
constexpr uint32_t kOwnerCheck = 0x0C07E5F6;      // ai_active_owner_check(step, player)
constexpr uint32_t kSlotIsActive = 0x0C07E844;    // ai_slot_is_active(player)
constexpr uint32_t kSnapHeading = 0x0C07EC1E;     // player_angle_step_to_snap(step, player)
constexpr uint32_t kCheckB = 0x0C07CFF8;          // ai_action_check_heading(step, player)
constexpr uint32_t kLateHeading = 0x0C07E7AA;     // ai_late_phase_heading_check(step, player)
constexpr uint32_t kDirection = 0x0C07EA56;       // ai_heading_direction_check(step, player)
constexpr uint32_t kSideHeading = 0x0C07EB28;     // ai_pick_side_heading(step, player): heading
constexpr uint32_t kStageThree = 0x0C07E62C;      // ai_stage_three_gate(step, player)
constexpr uint32_t kStateFive = 0x0C07E85E;       // ai_heading_may_stand(step, player)
constexpr uint32_t kStageTwo = 0x0C07E6C0;        // ai_stage_two_gate(step, player)
constexpr uint32_t kNudgedHeading = 0x0C07EE72;   // ai_nudged_step_heading(step, player): heading
constexpr uint32_t kIdle = 0x0C07D8E4;            // ai_action_check_hold(step, player)
constexpr uint32_t kTackle = 0x0C07CDA4;          // ai_check_action_start(step, player)
constexpr uint32_t kClear = 0x0C07D3C0;           // ai_setup_clear_action(step, player)
constexpr uint32_t kBandCheck = 0x0C07F390;       // ai_check_wide_option(step, player); its result is not used
constexpr uint32_t kWindowA = 0x0C07CA74;         // ai_action_window_position_windows(step, player)
constexpr uint32_t kWindowB = 0x0C07CBB4;         // ai_action_window_three_tests(step, player)
constexpr uint32_t kAfterCross = 0x0C07CD40;      // ai_action_after_cross(step, player)
constexpr uint32_t kMove = 0x0C07D618;            // ai_pick_rest_heading(step, player)

}  // namespace

// ai_select_action: see the file comment. The order of the checks is the game's priority order.
void select_ai_action(uint32_t step, uint32_t player, ContextPointer context) {
    GuestFrame frame(24);  // four saved registers, the return address and one local byte
    const int8_t slotIndex = load<int8_t>(player + kPlayerSlot);
    store<int8_t>(frame[0], slotIndex);
    const uint32_t slot = load<uint32_t>(context.address + kContextSlots + 4 * slotIndex);
    const uint32_t team = load<uint32_t>(player + kPlayerTeam);
    store<uint8_t>(step + kStepRank, static_cast<uint8_t>(call_game<uint32_t>(kSlotRankPhase, int32_t{slotIndex})));
    store<uint32_t>(step + kStepHeading, load<uint16_t>(slot + kSlotHeading));
    store<uint32_t>(step + kStepSlotHeading, load<uint16_t>(slot + kSlotHeading));
    store<uint32_t>(step + kStepTeamHeading, load<uint16_t>(team + kTeamHeading));
    store<int32_t>(step + kStepSide, load<int8_t>(player + kPlayerSide));

    auto refresh = [&](int32_t stage) { call_game<void>(kRefresh, team, stage); };
    auto phase = [&] { return static_cast<int32_t>(load<int8_t>(step + kStepPhase)); };
    auto passes = [&](uint32_t check) { return call_game<int32_t>(check, step, player) != 0; };
    auto aim = [&](uint32_t heading) { store<uint32_t>(step + kStepHeading, heading); };
    auto aim_with = [&](uint32_t function) { aim(call_game<uint32_t>(function, step, player)); };
    auto hold = [&] { aim(load<uint32_t>(step + kStepHoldHeading)); };

    refresh(0);
    if (passes(kOwnerCheck)) {
        if (call_game<int32_t>(kSlotIsActive, player) != 0) refresh(phase());
        aim_with(kSnapHeading);
        return;
    }

    bool snap = passes(kCheckB);
    if (!snap) {
        if (passes(kLateHeading)) {
            if (passes(kDirection)) {
                refresh(phase());
                hold();
            } else {
                refresh(0);
                aim_with(kSideHeading);
            }
            return;
        }
        const bool stageThree = passes(kStageThree);
        if (stageThree || passes(kStageTwo)) {
            if (!passes(kStateFive)) {
                refresh(0);
                aim_with(kNudgedHeading);
                return;
            }
            int32_t stage;
            if (load<uint32_t>(step + kStepForced) == 1) {
                stage = kStageForced;
            } else if (stageThree) {
                stage = phase();
            } else {
                const uint8_t subState = load<uint8_t>(step + kStepSubState);
                stage = subState == 1 ? kStageAlternate : subState == 2 ? kStageForced : phase();
            }
            refresh(stage);
            hold();
            return;
        }

        bool reset = passes(kIdle);
        if (!reset) {
            snap = passes(kTackle);
            if (!snap) {
                if (passes(kClear)) {
                    if (passes(kDirection)) {
                        refresh(phase());
                        hold();
                    } else {
                        refresh(0);
                        aim_with(kSideHeading);
                    }
                    store<uint8_t>(step + kStepStage, 2);
                    return;
                }
                call_game<int32_t>(kBandCheck, step, player);
                switch (load<int8_t>(team + kTeamTactic)) {
                    case 0:
                        if (passes(kWindowA)) return;
                        break;
                    case 1:
                    case 2:
                        if (passes(kWindowB)) return;
                        break;
                    case 3:
                        if (passes(kAfterCross)) return;
                        break;
                    default: break;
                }
                if (!passes(kMove)) return;
                reset = true;
            }
        }
        if (reset) {
            store<uint8_t>(step + kStepPhase, 0);
            refresh(phase());
            aim(load<uint32_t>(step + kStepRestHeading));
            store<uint8_t>(step + kStepStage, 0);
            return;
        }
    }
    // Snap: the step turns towards the snapped heading and enters stage 1.
    refresh(phase());
    aim_with(kSnapHeading);
    store<uint8_t>(step + kStepStage, 1);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C07C804, ai_select_action, game::player::select_ai_action)
