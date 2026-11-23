// Per-player state steps run every frame by the match loop (0C0BE0D8 calls ai_step_player_state for each player with the
// AI record at +628 of the player's +0xD00 block and the player record itself).
//
// `ai` (r4) is that AI record: its +0 word points to a descriptor whose fields (+20 sound id, +24 class byte, +100,
// +116, +128..+136) parametrise the current move. `player` (r5) is the player record: +12 side byte, +13 human-
// controlled flag, +14 team index, +24 flags, +1184 animation time, +0xD00 the block holding `ai`. The match
// context (r14) supplies the records named below by offset. Meanings beyond what the code shows are not
// established.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kBlock = 0xD00;  // word of `player`: the block holding the AI record

uint32_t context_word(ContextPointer context, uint32_t offset) { return load<uint32_t>(context.address + offset); }

uint32_t sign_extended_byte(uint32_t address) {
    return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(address)));
}

// The move's target position: the AI record's +32 word plus its s16 +172 offset, then plus or minus (with the
// player's flag bit 1 set) the descriptor's +136 word, kept to 16 bits as the original does at each step.
uint32_t move_target(uint32_t ai, uint32_t player) {
    constexpr uint32_t kBase = 32, kOffset = 172, kDescriptorStep = 136, kFlags = 24;
    const uint32_t base =
        static_cast<uint16_t>(load<uint32_t>(ai + kBase) + static_cast<uint32_t>(load<int16_t>(ai + kOffset)));
    const uint32_t step = load<uint32_t>(load<uint32_t>(ai) + kDescriptorStep);
    const bool mirrored = ((load<uint32_t>(player + kFlags) >> 1) & 1) != 0;
    return static_cast<uint16_t>((mirrored ? 0 - step : step) + base);
}

}  // namespace

// ai_step_player_state: the per-frame state step. While the side's +496 slot is set and the block's +118 byte clear, an
// idle AI (byte +45 clear) either finishes a class-1 move flagged at +113 (ai_finish_class1_move sets +45) or, for a human
// player with +135 set, or after ai_should_reposition with the block's +480 word clear, runs ai_scan_pairs. Otherwise a class-1
// move flagged at +113 ends once the animation time passes the AI's +328 time plus 3 (the state block at +276 and the
// block's +32 word are reset and ai_release_mode_flag restarts the player). For computer players, states 82/83 (when the
// timer owner is this side and the team's +36 word is set) and 77/79 (when the team's +47 count is non-zero, the
// owner is another side and the count is not above the animation time) start a move toward move_target: they set
// +45, call ai_start_move_probe_target and ai_mark_pass_candidates, hand match_ring_launch the move's parameters (from the +20 controller record,
// or the descriptor's +128/+132 and the event ring's two head values) and play the descriptor's sound.
void step_player_state(uint32_t ai, uint32_t player, ContextPointer context) {
    constexpr uint32_t kFinish = 0x0C06DA14;  // ai_finish_class1_move(ai, player): non-zero when the move finished
    constexpr uint32_t kResume = 0x0C06D860;  // ai_should_reposition(ai, player)
    constexpr uint32_t kIdleStep = 0x0C06E7D4;  // ai_scan_pairs(ai, player)
    constexpr uint32_t kClearBlock = 0x0C0657DC;  // player_clear_state_block(block)
    constexpr uint32_t kRestart = 0x0C0702D4;  // ai_release_mode_flag(player, flag)
    constexpr uint32_t kControllerReset = 0x0C0AD7DE;  // ai_record_reset_entries(controller)
    constexpr uint32_t kControllerSet = 0x0C0AD808;  // ball_start_action_generic(controller, player, mode)
    constexpr uint32_t kStartMove = 0x0C066FB2;  // ai_start_move_probe_target(player, descriptor)
    constexpr uint32_t kMoveAnimation = 0x0C0A48AE;  // ai_mark_pass_candidates(player, value, flag)
    constexpr uint32_t kMoveTarget = 0x0C070FA8;  // match_ring_launch(events, side, a, b, x, y, z)
    constexpr uint32_t kQueueHead1 = 0x0C07122A;  // match_queue_a_head_value1(events)
    constexpr uint32_t kQueueHead2 = 0x0C07124C;  // match_queue_a_head_value2(events)
    constexpr uint32_t kPlaySound = 0x0C11603E;  // snd_play_se_command_2(id)
    constexpr uint32_t kCameraState = 0x0C2E208C;  // word: record whose +12/+16 words are set by a 77/79 move

    // Fields of `ai`, its descriptor and the block.
    constexpr uint32_t kState = 138, kBusy = 45, kMoveFlag = 113, kHumanReady = 135, kTarget = 24, kStartTime = 328;
    constexpr uint32_t kStateBlock = 276;
    constexpr uint32_t kDescriptorClass = 24, kDescriptorSound = 20, kDescriptorAnimation = 100;
    constexpr uint32_t kDescriptorTime = 116, kDescriptorX = 128, kDescriptorB = 132;
    constexpr uint32_t kBlockHold = 118, kBlockWait = 480, kBlockTarget = 32;
    // Fields of `player`.
    constexpr uint32_t kSide = 12, kHuman = 13, kTeamIndex = 14, kAnimationTime = 1184;
    // Context records.
    constexpr uint32_t kContextEvents = 4, kTimerOwner = 14504;
    constexpr uint32_t kContextController = 20, kControllerX = 140, kControllerB = 144, kControllerA = 148;
    constexpr uint32_t kControllerZ = 152, kControllerY = 156, kControllerDone = 168;
    constexpr uint32_t kContextSlots = 40, kSideSlots = 496;
    constexpr uint32_t kContextTeams = 84, kTeamPending = 36, kTeamCount = 47;
    constexpr float kEndDelay = 3.0f;

    GuestFrame frame(32);  // r8..r13, pr and one local word
    const uint32_t block = load<uint32_t>(player + kBlock);
    auto descriptor = [&] { return load<uint32_t>(ai); };
    auto team = [&] {
        return load<uint32_t>(context.address + kContextTeams + 4 * sign_extended_byte(player + kTeamIndex));
    };
    auto class1_move = [&] {
        return load<uint8_t>(descriptor() + kDescriptorClass) == 1 && load<int8_t>(ai + kMoveFlag) == 1;
    };

    const uint32_t slot =
        load<uint32_t>(context_word(context, kContextSlots) + kSideSlots + 4 * sign_extended_byte(player + kSide));
    if (slot != 0 && load<int8_t>(block + kBlockHold) == 0) {
        if (load<int8_t>(ai + kBusy) == 0) {
            bool idleStep = false;
            if (class1_move()) {
                if (call_game<int32_t>(kFinish, ai, player) != 0) {
                    store<uint8_t>(ai + kBusy, 1);
                } else if (load<int8_t>(player + kHuman) != 0 && load<int8_t>(ai + kHumanReady) == 1) {
                    idleStep = true;
                }
            } else if (call_game<int32_t>(kResume, ai, player) == 1 && load<uint32_t>(block + kBlockWait) == 0) {
                idleStep = true;
            }
            if (idleStep) call_game<void>(kIdleStep, ai, player);
        }
    } else if (class1_move()) {
        if (!(load<float>(ai + kStartTime) + kEndDelay > load<float>(player + kAnimationTime))) {
            store<uint8_t>(ai + kMoveFlag, 0);
            call_game<void>(kClearBlock, ai + kStateBlock);
            store<int32_t>(block + kBlockTarget, -1);
            call_game<void>(kRestart, player, 1u);
        }
    }

    if (load<int8_t>(player + kHuman) != 0) return;
    const uint8_t state = load<uint8_t>(ai + kState);
    auto timer_owner = [&] { return load<uint32_t>(context_word(context, kContextEvents) + kTimerOwner); };
    if ((state == 82 || state == 83) && timer_owner() == sign_extended_byte(player + kSide) &&
        load<uint32_t>(team() + kTeamPending) != 0 &&
        !(load<float>(descriptor() + kDescriptorTime) > load<float>(player + kAnimationTime))) {
        const uint32_t target = move_target(ai, player);
        call_game<void>(kControllerReset, context_word(context, kContextController));
        call_game<void>(kControllerSet, context_word(context, kContextController), player, 2u);
        call_game<void>(kStartMove, player, descriptor());
        call_game<void>(kMoveAnimation, player, load<uint32_t>(descriptor() + kDescriptorAnimation), 1u);
        const uint32_t controller = context_word(context, kContextController);
        call_game<void>(kMoveTarget, context_word(context, kContextEvents), sign_extended_byte(player + kSide),
                        load<uint32_t>(controller + kControllerA), load<uint32_t>(controller + kControllerB),
                        load<float>(controller + kControllerX), load<float>(controller + kControllerY),
                        load<float>(controller + kControllerZ));
        store<int32_t>(context_word(context, kContextController) + kControllerDone, 1);
        call_game<void>(kPlaySound, load<uint32_t>(descriptor() + kDescriptorSound));
        store<uint32_t>(ai + kTarget, target);
        store<uint8_t>(ai + kBusy, 1);
        store<uint32_t>(team() + kTeamPending, 0);
    }
    if (state != 79 && state != 77) return;
    const uint8_t count = load<uint8_t>(team() + kTeamCount);
    if (count == 0) return;
    if (timer_owner() == sign_extended_byte(player + kSide)) return;
    if (static_cast<float>(static_cast<int32_t>(count)) > load<float>(player + kAnimationTime)) return;
    const uint32_t target = move_target(ai, player);
    store<uint8_t>(ai + kBusy, 1);
    call_game<void>(kStartMove, player, descriptor());
    call_game<void>(kMoveAnimation, player, load<uint32_t>(descriptor() + kDescriptorAnimation), 1u);
    const float head1 = call_game<float>(kQueueHead1, context_word(context, kContextEvents));
    float head2;
    {
        GuestFrame pushed(4);  // the first head value stays pushed during the second call
        store<float>(pushed[0], head1);
        head2 = call_game<float>(kQueueHead2, context_word(context, kContextEvents));
        store<uint32_t>(frame[0], descriptor());
    }
    const uint32_t moveDescriptor = load<uint32_t>(frame[0]);
    call_game<void>(kMoveTarget, context_word(context, kContextEvents), sign_extended_byte(player + kSide), target,
                    load<uint32_t>(moveDescriptor + kDescriptorB), load<float>(moveDescriptor + kDescriptorX), head2,
                    head1);
    call_game<void>(kPlaySound, load<uint32_t>(descriptor() + kDescriptorSound));
    store<int32_t>(load<uint32_t>(kCameraState) + 12, 2);
    store<int32_t>(load<uint32_t>(kCameraState) + 16, 15);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06D564, ai_step_player_state, game::player::step_player_state)
