// AI controller upkeep around the shot-ready test (tentative name from the original analysis: ai_check_shot_ready).
// The controller record hangs off the context object (r14) at +16; it is re-read from the context at every use, as
// the original does, because the callees may replace it. Field meanings are not established beyond what the code
// shows; offsets are written out.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

// Context object (r14).
constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kContextMatch = 8;
constexpr uint32_t kContextController = 16;
constexpr uint32_t kContextCurrent = 52;

constexpr uint32_t kWorldOwner = 14504;        // word: side that owns the ball
constexpr uint32_t kWorldPending = 15504;      // byte
constexpr uint32_t kMatchSideA = 60;           // word
constexpr uint32_t kMatchSideB = 68;           // word

// Controller record.
constexpr uint32_t kControllerState = 0;       // word
constexpr uint32_t kControllerMode = 4;        // word
constexpr uint32_t kControllerSide = 16;       // word, compared with the other player's side
constexpr uint32_t kControllerTimer = 68;      // float
constexpr uint32_t kControllerCount = 100;     // word: incremented here
constexpr int32_t kCountLimit = 40;

constexpr uint32_t kPlayerProfile = 3328;
constexpr uint32_t kPlayerLink = 4;            // word: a second descriptor
constexpr uint32_t kPlayerAction = 137;        // byte
constexpr uint32_t kPlayerMotion = 138;        // byte
constexpr uint32_t kPlayerLinked = 208;        // byte
constexpr uint32_t kDescriptorRole = 19;       // byte in the descriptor
constexpr uint32_t kDescriptorType = 17;       // byte in the descriptor
constexpr uint32_t kOtherSide = 12;            // s8
constexpr uint32_t kProfileState = 28;         // word
constexpr uint32_t kProfileMode23 = 23;        // byte
constexpr uint32_t kProfileMode24 = 24;        // byte
constexpr uint32_t kProfileBlock = 104;        // byte

constexpr uint32_t kShotCheck = 0x0C0F8188;         // may_go_for_ball(other)
constexpr uint32_t kLinkCheck = 0x0C062E94;         // ai_heading_window_check(player, other)
constexpr uint32_t kLinkStart = 0x0C070378;         // ai_reset_on_state_entry(player, other, 0)
constexpr uint32_t kResetActionSlot = 0x0C0F5790;   // player_reset_action_slot_state(controller, other)
constexpr uint32_t kClearStateFlags = 0x0C0F5824;   // player_clear_state_flags(controller)
constexpr uint32_t kControllerStepA = 0x0C0F58BA;   // ai_record_set_depth(controller, other)
constexpr uint32_t kControllerStepB = 0x0C0F755C;   // player_update_timer_state(controller, other)
constexpr uint32_t kControllerFinish = 0x0C0F84AC;  // (controller, other)

enum class Tail { None, Finish, ResetAction };

uint8_t role_of(uint32_t descriptor) { return load<uint8_t>(descriptor + kDescriptorRole); }

bool motion_blocks(uint8_t motion) {
    return motion == 50 || motion == 54 || motion == 28 || motion == 27 || motion == 61 || motion == 62;
}

// Everything up to the original's tail jumps, inside its stack frame.
Tail shot_ready_body(uint32_t player, uint32_t other, uint32_t ctx) {
    GuestFrame frame(24);  // four saved registers, the return address and one local word
    const auto controller = [ctx] { return load<uint32_t>(ctx + kContextController); };
    const uint32_t profile = load<uint32_t>(other + kPlayerProfile);
    const uint8_t role = role_of(load<uint32_t>(player));

    // Roles 0 and 7: start the linked action or reset the action slot when the profile is ready for it.
    if ((role == 0 || role == 7) && load<uint32_t>(controller() + kControllerState) == 0 &&
        call_game<int32_t>(kShotCheck, other) == 1 && load<int32_t>(profile + kProfileState) == 3) {
        const bool currentReady = load<int8_t>(load<uint32_t>(ctx + kContextCurrent)) == 0 ||
                                  load<int8_t>(load<uint32_t>(ctx + kContextCurrent) + 1) == 1;
        if (currentReady && load<int8_t>(profile + kProfileBlock) == 0 &&
            (load<uint8_t>(profile + kProfileMode23) == 1 || load<uint8_t>(profile + kProfileMode23) == 2) &&
            !motion_blocks(load<uint8_t>(player + kPlayerMotion))) {
            bool reset = true;
            if (load<uint8_t>(player + kPlayerLinked) == 1 &&
                load<uint8_t>(load<uint32_t>(player + kPlayerLink) + kDescriptorType) == 7) {
                if (call_game<int32_t>(kLinkCheck, player, other) == 1) {
                    call_game<void>(kLinkStart, player, other, 0);
                } else {
                    reset = false;
                }
            }
            if (reset) call_game<void>(kResetActionSlot, controller(), other);
        }
    }

    if (load<int32_t>(controller() + kControllerSide) != load<int8_t>(other + kOtherSide)) return Tail::None;

    // Unless the player (or its linked descriptor) has role 3, clear the controller flags when its timer runs and the
    // count reached the limit, or when it is idle in state 1 with the ball owned by the other player's side.
    bool roleThree = role_of(load<uint32_t>(player)) == 3;
    if (!roleThree && load<int8_t>(player + kPlayerLinked) != 0) {
        roleThree = role_of(load<uint32_t>(player + kPlayerLink)) == 3;
    }
    if (!roleThree) {
        bool clear;
        if (load<float>(controller() + kControllerTimer) > 0.0f) {
            clear = load<int32_t>(controller() + kControllerCount) >= kCountLimit;
        } else {
            const uint32_t ctl = controller();
            const uint32_t world = load<uint32_t>(ctx + kContextWorld);
            clear = load<int32_t>(ctl + kControllerState) == 1 && load<uint32_t>(ctl + kControllerMode) == 0 &&
                    load<int8_t>(world + kWorldPending) == 1 &&
                    load<int32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldOwner) ==
                        load<int8_t>(other + kOtherSide) &&
                    load<uint8_t>(player + kPlayerAction) == 2;
        }
        if (clear) call_game<void>(kClearStateFlags, controller());
    }

    if (call_game<int32_t>(kShotCheck, other) == 1 && load<int32_t>(controller() + kControllerState) == 1) {
        const uint8_t action = load<uint8_t>(player + kPlayerAction);
        const uint32_t matchPointer = ctx + kContextMatch;  // the match record is re-read at each use
        if (action == 13 || action == 14 || action == 15 || action == 16) {
            call_game<void>(kControllerStepA, controller(), other);
            if (load<int32_t>(controller() + kControllerMode) == 1) {
                call_game<void>(kControllerStepB, controller(), other);
                return Tail::Finish;
            }
            const uint32_t ctl = controller();
            store<int32_t>(ctl + kControllerCount, load<int32_t>(ctl + kControllerCount) + 1);
            if (load<uint8_t>(profile + kProfileMode24) == 3) {
                // Here the side is compared sign-extended.
                if (role_of(load<uint32_t>(player)) == 3) return Tail::None;
                if (load<int32_t>(load<uint32_t>(matchPointer) + kMatchSideB) != load<int8_t>(other + kOtherSide)) {
                    return Tail::None;
                }
                if (load<int32_t>(load<uint32_t>(matchPointer) + kMatchSideA) == load<int8_t>(other + kOtherSide)) {
                    return Tail::None;
                }
            }
        } else if (load<int32_t>(controller() + kControllerMode) == 1) {
            call_game<void>(kControllerStepB, controller(), other);
            call_game<void>(kControllerStepA, controller(), other);
            return Tail::Finish;
        } else {
            // Here the side is compared zero-extended.
            const uint32_t side = load<uint8_t>(other + kOtherSide);
            const uint32_t ctl = controller();
            store<int32_t>(ctl + kControllerCount, load<int32_t>(ctl + kControllerCount) + 1);
            if (load<uint32_t>(load<uint32_t>(matchPointer) + kMatchSideA) == side &&
                load<float>(controller() + kControllerTimer) == 0.0f) {
                call_game<void>(kClearStateFlags, controller());
                return Tail::ResetAction;
            }
            if (load<uint8_t>(profile + kProfileMode24) == 3) {
                if (role_of(load<uint32_t>(player)) == 3) return Tail::None;
                if (load<uint32_t>(load<uint32_t>(matchPointer) + kMatchSideB) != side) return Tail::None;
                if (load<uint32_t>(load<uint32_t>(matchPointer) + kMatchSideA) == side) return Tail::None;
                if (load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldOwner) == side) return Tail::None;
            }
        }
    }
    call_game<void>(kClearStateFlags, controller());
    return Tail::None;
}

}  // namespace

// ai_shot_ready_update @0C06CC44: per-frame controller upkeep for `player` against `other` (see the file comment).
void shot_ready_update(uint32_t player, uint32_t other, ContextPointer context) {
    const uint32_t ctx = context.address;
    switch (shot_ready_body(player, other, ctx)) {
    case Tail::None:
        return;
    case Tail::Finish:
        tail_call_game<void>(kControllerFinish, load<uint32_t>(ctx + kContextController), other);
        return;
    case Tail::ResetAction:
        tail_call_game<void>(kResetActionSlot, load<uint32_t>(ctx + kContextController), other);
        return;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06CC44, ai_shot_ready_update, game::player::shot_ready_update)
