// Action "submit" helpers: small routines that hand a target point (and a mode) for the player's action record to the
// target setter (0C0C869C) or the move routines (0C0C86E4, 0C0C87A4), then return the constant 7.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/context.h"
#include "player/fields.h"
#include "player/action_word.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSetTargetPos = 0x0C0C869C;
constexpr uint32_t kMoveTo = 0x0C0C86E4;
constexpr uint32_t kComputeTarget = 0x0C0C87A4;
constexpr uint32_t kTrySwitchState = 0x0C0E4A44;
constexpr uint32_t kSelectAction = 0x0C0E3622;
constexpr uint32_t kGroundPos = 0x0C0CA2DE;
constexpr uint32_t kMoveToRefined = 0x0C0C873C;
constexpr uint32_t kStepMotion = 0x0C0C97B6;                // player_step_motion(record, &x, &z)
constexpr uint32_t kAimPoint = 0x0C0CA0EA;                  // (record, &x, &z)
constexpr uint32_t kNearbyCheck = 0x0C0DF174;               // player_act_walk_if_mate_near(player, x, z): 1 = walked
constexpr uint32_t kPartnerPoint = 0x0C0DBE40;              // (player, partner, &x, &z) and a stack flag
constexpr uint32_t kEaseHeading = 0x0C0E3584;               // player_ease_heading_to_point(player, step)
// player_ai_mark_default_on_cycle(player, period, window): writes 25 into the record's marked player in the window of a
// tick cycle of `period` (staggered per player).
constexpr uint32_t kMarkDefaultOnCycle = 0x0C0E3894;
constexpr uint32_t kMarkPeriod = 90, kMarkWindow = 30;

constexpr uint32_t kActionRecordPointer = 0xD00;  // player word: the record the action routines work on
constexpr uint32_t kPlayerValue = 0x2C;  // word handed on as the "value" argument of the target setter
constexpr uint32_t kPlayerTeamByteOffset = 0x0E;  // team index byte used by the submit routines
constexpr uint32_t kMarkedPlayer = 0x108;  // word in the action record: a player number, -2 for none
constexpr int32_t kMarkDefault = 25;  // the default marked player
constexpr int32_t kSubmitted = 7;  // result of every submit routine

// Per-slot entries of the first event list (kEventListA): floats at +0x0C and +0x10 are a point.
constexpr uint32_t kSlotTable = 0x0C2C0350;
constexpr uint32_t kSlotSize = 0x14;
constexpr uint32_t kSlotX = 0x0C, kSlotZ = 0x10;

uint32_t action_record(uint32_t player) { return load<uint32_t>(player + kActionRecordPointer); }

uint32_t team_of_player(const MatchContext& ctx, uint32_t player) {
    return ctx.team(load<int8_t>(player + kPlayerTeamByteOffset));
}

void set_target(uint32_t record, uint32_t mode, uint32_t value, float x, float z) {
    call_game<void>(kSetTargetPos, record, mode, value, x, z);
}

// Sets the record's marked player to 25 and asks the state switch (0C0E4A44) for `index`; its answer 1 yields the
// record's byte at +0x3C4, any other answer yields `index` itself.
int32_t switch_state(uint32_t player, uint32_t index) {
    constexpr uint32_t kResultByte = 0x3C4;
    const uint32_t record = action_record(player);
    store<uint32_t>(record + kMarkedPlayer, kMarkDefault);
    if (call_game<int32_t>(kTrySwitchState, record, index) == 1) return load<int8_t>(record + kResultByte);
    return static_cast<int32_t>(index);
}

// The game's distance: below the epsilon the square root is skipped.
float planar_distance(float dx, float dz) {
    const float kEpsilon = float_from_bits(0x33D6BF94);  // 1e-7
    const float sumSquares = dx * dx + dz * dz;
    return kEpsilon > sumSquares ? 0.0f : std::sqrt(sumSquares);
}

}  // namespace

// Moves the player towards (x, z): the collision routine (0C0C8F74) may adjust the point in place; when it reports a
// change and the mode is not 0 and the player's byte +0x3C4 is not 2, the mode becomes 4. The point is then handed to
// the target setter.
void player_move_to(uint32_t player, uint32_t mode, uint32_t value, float x, float z) {
    constexpr uint32_t kResolveCollision = 0x0C0C8F74;
    constexpr uint32_t kSkipByte = 0x3C4;
    constexpr uint8_t kSkipValue = 2;
    constexpr uint32_t kModeAdjusted = 4;
    const GuestFrame frame(24);  // saved r12, r13 and pr, then value, z and x
    store<float>(frame[4], z);
    store<float>(frame[8], x);
    store<uint32_t>(frame[0], value);
    const int8_t changed = static_cast<int8_t>(call_game<int32_t>(kResolveCollision, player, frame[8], frame[4]));
    if (changed != 0 && static_cast<int8_t>(mode) != 0 && load<uint8_t>(player + kSkipByte) != kSkipValue) {
        mode = kModeAdjusted;
    }
    set_target(player, mode, load<uint32_t>(frame[0]), load<float>(frame[8]), load<float>(frame[4]));
}

// The same walk with the point refinement (0C0C87A4) instead of the plain target setter. `boundsKind` selects the field
// limits the collision routine applies (it reads it as a byte; 2 allows the wider limits), the fifth argument, a byte
// on the stack, is the refinement kind.
void player_move_to_refined(uint32_t player, uint32_t mode, uint32_t value, uint32_t boundsKind, float x, float z) {
    constexpr uint32_t kResolveCollision = 0x0C0C8F74;
    constexpr uint32_t kSkipByte = 0x3C4;
    constexpr uint8_t kSkipValue = 2;
    constexpr uint32_t kModeAdjusted = 4;
    constexpr uint32_t kSavedBytes = 12;  // two registers and the return address
    constexpr uint32_t kLocalBytes = 12;  // value, z, x
    constexpr uint32_t kLocalValue = 0, kLocalZ = 4, kLocalX = 8;
    const int32_t refineKind = stack_argument<int8_t>(0);
    const GuestFrame frame(kSavedBytes + kLocalBytes);
    store<float>(frame[kLocalX], x);
    store<float>(frame[kLocalZ], z);
    store<uint32_t>(frame[kLocalValue], value);
    const int8_t changed =
        static_cast<int8_t>(call_game<int32_t>(kResolveCollision, player, frame[kLocalX], frame[kLocalZ], boundsKind));
    if (changed != 0 && static_cast<int8_t>(mode) != 0 && load<uint8_t>(player + kSkipByte) != kSkipValue) {
        mode = kModeAdjusted;
    }
    // The result in r0 is the refinement's, passed through untouched.
    call_game<void>(kComputeTarget, player, mode, load<uint32_t>(frame[kLocalValue]), refineKind,
                    load<float>(frame[kLocalX]), load<float>(frame[kLocalZ]));
}

int32_t player_check_action_3(uint32_t player) { return switch_state(player, 3); }

int32_t player_check_action_4(uint32_t player) { return switch_state(player, 4); }

int32_t player_check_action_5(uint32_t player) { return switch_state(player, 5); }

// The switch index depends on the record's byte +0x7B: 5 when it is 1, else 2.
int32_t player_check_slot(uint32_t player) {
    constexpr uint32_t kSelector = 0x7B;
    constexpr uint32_t kIndexSelected = 5, kIndexDefault = 2;
    const uint32_t record = action_record(player);
    const uint32_t index = load<int8_t>(record + kSelector) == 1 ? kIndexSelected : kIndexDefault;
    return switch_state(player, index);
}

// Submits the point (0, 0) with mode 1.
int32_t player_action_submit_zero(uint32_t player) {
    set_target(action_record(player), 1, load<uint32_t>(player + kPlayerValue), 0.0f, 0.0f);
    return kSubmitted;
}

// Submits the team's stored point (+0x2E8, +0x2EC) with mode 1.
int32_t player_action_submit_target(uint32_t player, ContextPointer context) {
    constexpr uint32_t kTeamPointX = 0x2E8, kTeamPointZ = 0x2EC;
    const MatchContext ctx(context);
    const uint32_t team = team_of_player(ctx, player);
    set_target(action_record(player), 1, load<uint32_t>(player + kPlayerValue), load<float>(team + kTeamPointX),
               load<float>(team + kTeamPointZ));
    return kSubmitted;
}

// Submits the point that the ground-position routine (0C0CA2DE) gives for the action record, mode 1.
int32_t player_action_submit_ground(uint32_t player) {
    const uint32_t record = action_record(player);
    const GuestFrame frame(20);  // saved r12, r13 and pr; the point is the first two of the eight bytes of locals
    call_game<void>(kGroundPos, record, frame[0], frame[4]);
    const float x = load<float>(frame[0]);
    const float z = load<float>(frame[4]);
    set_target(record, 1, load<uint32_t>(player + kPlayerValue), x, z);
    return kSubmitted;
}

// Submits the ball's x (plus the team's float at +0x4C) and z with mode 4.
int32_t player_action_submit_pos(uint32_t player, ContextPointer context) {
    constexpr uint32_t kBallRecord = 0x3898;
    constexpr uint32_t kBallX = 0x08, kBallZ = 0x10;
    constexpr uint32_t kTeamOffsetX = 0x4C;
    constexpr uint32_t kModeFour = 4;
    const MatchContext ctx(context);
    const uint32_t team = team_of_player(ctx, player);
    const uint32_t record = action_record(player);
    const uint32_t ball = load<uint32_t>(ctx.world() + kBallRecord);
    const float z = load<float>(ball + kBallZ);
    const float x = 1.0f * load<float>(team + kTeamOffsetX) + load<float>(ball + kBallX);
    set_target(record, kModeFour, load<uint32_t>(player + kPlayerValue), x, z);
    return kSubmitted;
}

// Submits the record's own point (+0x200, +0x204). The mode comes from the record's flag word (+0x1E0): 2 for two
// special animation ids (0x262, 0x225), else 3 when flag 4 is set, 4 when flag 0x20 is set, 1 otherwise. The value is
// the record's +0x208 when flag 2 is set, else the player's word.
int32_t player_action_submit_flags(uint32_t player) {
    constexpr uint32_t kAnimId = 0x44;
    constexpr uint32_t kFlagWord = 0x1E0, kValueFromRecord = 0x208;
    constexpr uint32_t kPointX = 0x200, kPointZ = 0x204;
    constexpr uint32_t kIdA = 610, kIdB = 549;
    constexpr uint32_t kFlagA = 4, kFlagB = 0x20, kFlagValue = 2;
    const uint32_t record = action_record(player);
    const uint32_t id = load<uint16_t>(player + kAnimId);
    uint32_t mode;
    if (id == kIdA || id == kIdB) {
        mode = 2;
    } else if ((load<uint32_t>(record + kFlagWord) & kFlagA) != 0) {
        mode = 3;
    } else if ((load<uint32_t>(record + kFlagWord) & kFlagB) != 0) {
        mode = 4;
    } else {
        mode = 1;
    }
    const uint32_t value = (load<uint32_t>(record + kFlagWord) & kFlagValue) != 0
                               ? load<uint32_t>(record + kValueFromRecord)
                               : load<uint32_t>(player + kPlayerValue);
    set_target(record, mode, value, load<float>(record + kPointX), load<float>(record + kPointZ));
    return kSubmitted;
}

// Submits the record's velocity pair (+0x1D0, +0x1D4): mode 4 when both components are below 9.15 in magnitude,
// else mode 1. The value is the record's +0x208.
int32_t player_action_submit_speed(uint32_t player) {
    constexpr uint32_t kVelocityX = 0x1D0, kVelocityZ = 0x1D4, kValue = 0x208;
    const float kLimit = float_from_bits(0x41126666);
    const uint32_t record = action_record(player);
    const float x = load<float>(record + kVelocityX);
    const float z = load<float>(record + kVelocityZ);
    const float magnitudeX = 0.0f > x ? -x : x;
    uint32_t mode = 1;
    if (kLimit > magnitudeX) {
        const float magnitudeZ = 0.0f > z ? -z : z;
        if (kLimit > magnitudeZ) mode = 4;
    }
    set_target(record, mode, load<uint32_t>(record + kValue), x, z);
    return kSubmitted;
}

// Submits the team's float at +0x34 scaled by two of the record's floats (+0x17C, +0x1A8), mode 1.
int32_t player_act_submit_scaled(uint32_t player, ContextPointer context) {
    constexpr uint32_t kTeamScale = 0x34;
    constexpr uint32_t kScaleX = 0x17C, kScaleZ = 0x1A8;
    const MatchContext ctx(context);
    const uint32_t team = team_of_player(ctx, player);
    const uint32_t record = action_record(player);
    const float scale = load<float>(team + kTeamScale);
    float x = scale;
    float z = scale;
    x *= load<float>(record + kScaleX);
    z *= load<float>(record + kScaleZ);
    set_target(record, 1, load<uint32_t>(player + kPlayerValue), x, z);
    return kSubmitted;
}

// Same as player_action_submit_ground (the original has a second copy of it).
int32_t player_act_submit_vel(uint32_t player) { return player_action_submit_ground(player); }

// Moves the record towards slot `slot`'s point of the first event list, with the action chosen by the AI (0C0E3622, 0).
int32_t player_act_table_submit(uint32_t player, uint32_t slot) {
    GuestFrame frame(20);  // saved fr14, fr15 and pr, two locals
    const uint32_t entry = kSlotTable + (slot & 0xFF) * kSlotSize;
    const float x = load<float>(entry + kSlotX);
    const float z = load<float>(entry + kSlotZ);
    const uint32_t record = action_record(player);
    const uint32_t action = call_game<uint32_t>(kSelectAction, player, 0u);
    call_game<void>(kMoveTo, record, 4u, action, 0u, x, z);
    return kSubmitted;
}

// The same, and the record's marked player is set to 25 afterwards.
int32_t player_act_submit_slot_point_then_mark(uint32_t player, uint32_t slot) {
    GuestFrame frame(20);  // saved r13, fr14, fr15 and pr, one local
    const uint32_t record = action_record(player);
    const uint32_t entry = kSlotTable + (slot & 0xFF) * kSlotSize;
    const float x = load<float>(entry + kSlotX);
    const float z = load<float>(entry + kSlotZ);
    const uint32_t action = call_game<uint32_t>(kSelectAction, player, 0u);
    call_game<void>(kMoveTo, record, 4u, action, 0u, x, z);
    store<uint32_t>(record + kMarkedPlayer, kMarkDefault);
    return kSubmitted;
}

// Computes a target (0C0C87A4, mode 2) for the point at +0x58 of the table the context holds at +0x14, with the action
// chosen by the AI for index 3, and sets the record's marked player to 25.
int32_t player_act_submit_ctx14_point58_then_mark(uint32_t player, ContextPointer context) {
    GuestFrame frame(20);  // saved r13, fr14, fr15 and pr, one local
    constexpr uint32_t kTable = 0x14, kTableOffset = 0x58;
    const uint32_t table = load<uint32_t>(context.address + kTable) + kTableOffset;
    const uint32_t record = action_record(player);
    const float x = load<float>(table);
    const float z = load<float>(table + 4);
    const uint32_t action = call_game<uint32_t>(kSelectAction, player, 3u);
    call_game<void>(kComputeTarget, record, 4u, action, 2u, x, z);
    store<uint32_t>(record + kMarkedPlayer, kMarkDefault);
    return kSubmitted;
}

// The same for the point at +0x10 of the table at +0x18 of the context.
int32_t player_act_submit_ctx18_point10_then_mark(uint32_t player, ContextPointer context) {
    GuestFrame frame(20);  // saved r13, fr14, fr15 and pr, one local
    constexpr uint32_t kTable = 0x18;
    constexpr uint32_t kTableX = 0x10, kTableZ = 0x14;
    const uint32_t table = load<uint32_t>(context.address + kTable);
    const uint32_t record = action_record(player);
    const float x = load<float>(table + kTableX);
    const float z = load<float>(table + kTableZ);
    const uint32_t action = call_game<uint32_t>(kSelectAction, player, 3u);
    call_game<void>(kComputeTarget, record, 4u, action, 2u, x, z);
    store<uint32_t>(record + kMarkedPlayer, kMarkDefault);
    return kSubmitted;
}

// Walks the action record to a point of its own. With the event state (byte +10 of the event record) set, the point at
// +0x1D0/+0x1D4 goes straight to the refinement (mode 1, kind 0). Otherwise the point is +0x1C8/+0x1CC when the
// record's byte +0xB9 is 1, or the match state's word +0x98 is 1 and its byte +0x9C is 6; else the next motion step
// (player_step_motion) supplies it. That point is walked to with player_move_to_refined, mode 1.
void player_act_submit_record_point(uint32_t player, ContextPointer context) {
    constexpr uint32_t kEventState = 10;  // byte of the event record (context word +0x18)
    constexpr uint32_t kDirectX = 0x1D0, kDirectZ = 0x1D4;  // record floats
    constexpr uint32_t kHeldFlag = 0xB9;  // record byte; 1 = use the held point
    constexpr uint32_t kHeldX = 0x1C8, kHeldZ = 0x1CC;  // record floats
    constexpr uint32_t kStatePhase = 0x98, kStateKind = 0x9C;  // match state word and byte
    constexpr uint32_t kPhaseHeld = 1;
    constexpr uint8_t kKindHeld = 6;
    constexpr uint32_t kModeOne = 1;
    constexpr uint32_t kSavedBytes = 12, kLocalBytes = 8;  // two registers, the return address; the point
    constexpr uint32_t kLocalX = 0, kLocalZ = 4;
    const GuestFrame frame(kSavedBytes + kLocalBytes);
    const MatchContext ctx(context);
    const uint32_t record = action_record(player);

    if (load<int8_t>(context_word(context, kCtxControlRecord) + kEventState) != 0) {
        store<float>(frame[kLocalZ], load<float>(record + kDirectZ));
        store<float>(frame[kLocalX], load<float>(record + kDirectX));
        const uint32_t action = call_game<uint32_t>(kSelectAction, player, 0u);
        call_game<void>(kComputeTarget, record, kModeOne, action, 0u, load<float>(frame[kLocalX]),
                        load<float>(frame[kLocalZ]));
        return;
    }

    const bool held =
        load<int8_t>(record + kHeldFlag) == 1 || (load<uint32_t>(ctx.state() + kStatePhase) == kPhaseHeld &&
                                                  load<uint8_t>(ctx.state() + kStateKind) == kKindHeld);
    if (held) {
        store<float>(frame[kLocalZ], load<float>(record + kHeldZ));
        store<float>(frame[kLocalX], load<float>(record + kHeldX));
    } else {
        call_game<void>(kStepMotion, record, frame[kLocalX], frame[kLocalZ]);
    }
    // Two zero words are pushed before the action is chosen; the lower one is popped as the bounds kind, the upper
    // one stays as the refinement kind.
    const PushedWords refineKind{0};
    uint32_t action;
    {
        const PushedWords boundsKind{0};
        action = call_game<uint32_t>(kSelectAction, player, 0u);
    }
    call_game<void>(kMoveToRefined, record, kModeOne, action, 0u, load<float>(frame[kLocalX]),
                    load<float>(frame[kLocalZ]));
}

// In the window of the 90-tick cycle the record's marked player is set to 25; the record is then walked, mode 4, to the
// aim point 0C0CA0EA gives, with the action the AI chooses for index 1 and refinement kind 2.
int32_t player_act_aim_submit(uint32_t player) {
    constexpr uint32_t kSavedBytes = 12, kLocalBytes = 8;  // two registers, the return address; the aim point
    constexpr uint32_t kLocalX = 0, kLocalZ = 4;
    constexpr uint32_t kRefineKind = 2;
    const GuestFrame frame(kSavedBytes + kLocalBytes);
    const uint32_t record = action_record(player);
    call_game<void>(kMarkDefaultOnCycle, player, kMarkPeriod, kMarkWindow);
    call_game<void>(kAimPoint, record, frame[kLocalX], frame[kLocalZ]);
    const PushedWords refineKind{kRefineKind};
    const uint32_t action = call_game<uint32_t>(kSelectAction, player, 1u);
    call_game<void>(kMoveToRefined, record, 4u, action, 0u, load<float>(frame[kLocalX]), load<float>(frame[kLocalZ]));
    return kSubmitted;
}

// The same cycle mark, then, unless player_act_walk_if_mate_near (0C0DF174) already walked to the slot's
// point of the first event list, the record is walked there (mode 4) with the action the AI chooses for index 1.
int32_t player_act_slot_submit_checked(uint32_t player, uint32_t slot) {
    constexpr uint32_t kSavedBytes = 16, kLocalBytes = 4;  // a register, fr14, fr15, the return address; the record
    constexpr uint32_t kLocalRecord = 0;
    const GuestFrame frame(kSavedBytes + kLocalBytes);
    store<uint32_t>(frame[kLocalRecord], action_record(player));
    const uint32_t entry = kSlotTable + (slot & 0xFF) * kSlotSize;
    const float x = load<float>(entry + kSlotX);
    const float z = load<float>(entry + kSlotZ);
    call_game<void>(kMarkDefaultOnCycle, player, kMarkPeriod, kMarkWindow);
    if (static_cast<int8_t>(call_game<int32_t>(kNearbyCheck, player, x, z)) == 0) {
        // As in player_act_submit_record_point: the lower of two pushed zeros is popped as the bounds kind.
        const PushedWords refineKind{0};
        uint32_t action;
        {
            const PushedWords boundsKind{0};
            action = call_game<uint32_t>(kSelectAction, player, 1u);
        }
        call_game<void>(kMoveToRefined, load<uint32_t>(frame[kLocalRecord]), 4u, action, 0u, x, z);
    }
    return kSubmitted;
}

// Walks the record (mode 4, bounds kind 1) to the point 0C0DBE40 works out for the player and the partner named by the
// slot's entry of the second event list (its word +8, a player index). The value handed on is what easing the heading
// (player_ease_heading_to_point, 1) returns; the record's action state then takes the match state's word +0x50.
int32_t player_act_submit_partner_point(uint32_t player, uint32_t slot, ContextPointer context) {
    constexpr uint32_t kListBEntries = 0x0C2C0430;  // first entry of the second event list
    constexpr uint32_t kEntryPartner = 8;  // word: a player index
    constexpr uint32_t kStateActionState = 0x50;  // match state word copied to the record
    constexpr uint32_t kBoundsKind = 1;
    constexpr uint32_t kSavedBytes = 12, kLocalBytes = 8;  // two registers, the return address; the point
    constexpr uint32_t kLocalX = 0, kLocalZ = 4;
    const MatchContext ctx(context);
    const GuestFrame frame(kSavedBytes + kLocalBytes);
    const uint32_t record = action_record(player);
    const uint32_t entry = kListBEntries + (slot & 0xFF) * kSlotSize;
    const uint32_t partner = ctx.player(load<int32_t>(entry + kEntryPartner));
    // 0C0DBE40 takes a fifth argument, a byte flag on the stack; it stays pushed until the function returns.
    const PushedWords partnerFlag{1};
    call_game<void>(kPartnerPoint, player, partner, frame[kLocalX], frame[kLocalZ]);
    const uint32_t value = call_game<uint32_t>(kEaseHeading, player, 1u);
    call_game<void>(kMoveTo, record, 4u, value, kBoundsKind, load<float>(frame[kLocalX]), load<float>(frame[kLocalZ]));
    store<uint32_t>(record + kMarkedPlayer, load<uint32_t>(ctx.state() + kStateActionState));
    return kSubmitted;
}

// The check an action step makes before walking to (x, z) itself: when the team-mate the AI marks as nearest
// (+0xDC) is within 3 units, rated higher (AI float +148) and his AI float +248 is below this AI's +252, the player
// walks there instead - with player_move_to (mode 4) when the team-mate is farther from the point than he is, else with
// player_move_to_refined (mode 0, refinement kind 3). Returns 1 when it walked, 0 otherwise.
int32_t player_act_walk_if_mate_near(uint32_t player, float x, float z, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 24;  // two registers, fr12, fr14, fr15 and the return address
    constexpr uint32_t kAiNearest = 220;  // word: index of the nearest team-mate; -2 = none
    constexpr uint32_t kAiRating = 148;  // float
    constexpr uint32_t kAiReachOther = 248, kAiReach = 252;  // floats
    constexpr uint32_t kStatePhase = 4;
    constexpr uint32_t kPhaseNoWalk = 8;
    constexpr float kNearDistance = 3.0f;
    constexpr uint32_t kRefineKind = 3;
    constexpr uint32_t kPositionX = 1136, kPositionZ = 1144;

    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t ai = action_record(player);
    const int32_t nearest = load<int32_t>(ai + kAiNearest);
    if (nearest == -2) return 0;
    if (load<uint32_t>(ctx.state() + kStatePhase) == kPhaseNoWalk) return 0;
    const uint32_t mate = ctx.player(nearest);
    const float mateDistance = planar_distance(load<float>(mate + kPositionX) - load<float>(player + kPositionX),
                                               load<float>(mate + kPositionZ) - load<float>(player + kPositionZ));
    if (!(kNearDistance > mateDistance)) return 0;
    const uint32_t mateAi = action_record(mate);
    if (!(load<float>(mateAi + kAiRating) > load<float>(ai + kAiRating))) return 0;
    if (!(load<float>(ai + kAiReach) > load<float>(action_record(mate) + kAiReachOther))) return 0;

    const float ownToPoint =
        planar_distance(load<float>(player + kPositionX) - x, load<float>(player + kPositionZ) - z);
    const float mateToPoint = planar_distance(load<float>(mate + kPositionX) - x, load<float>(mate + kPositionZ) - z);
    if (mateToPoint > ownToPoint) {
        const uint32_t action = call_game<uint32_t>(kSelectAction, player, 1u);
        call_game<void>(kMoveTo, ai, 4u, action, 1u, x, z);
    } else {
        const PushedWords refineKind{kRefineKind};
        const uint32_t action = call_game<uint32_t>(kSelectAction, player, 1u);
        call_game<void>(kMoveToRefined, ai, 0u, action, 0u, x, z);
    }
    return 1;
}

// Walks the record (mode 4) to the aim point 0C0CA0EA gives, with the action the AI chooses for index 1 and refinement
// kind 2; the record's marked player is set to 25 in the window of the 90-tick cycle afterwards.
int32_t player_act_aim_submit_then_mark(uint32_t player) {
    constexpr uint32_t kSavedBytes = 12, kLocalBytes = 8;  // two registers, the return address; the aim point
    constexpr uint32_t kLocalX = 0, kLocalZ = 4;
    constexpr uint32_t kRefineKind = 2;
    const GuestFrame frame(kSavedBytes + kLocalBytes);
    const uint32_t record = action_record(player);
    call_game<void>(kAimPoint, record, frame[kLocalX], frame[kLocalZ]);
    // The refinement kind stays pushed until the function returns, so the cycle mark runs with it on the stack too.
    const PushedWords refineKind{kRefineKind};
    const uint32_t action = call_game<uint32_t>(kSelectAction, player, 1u);
    call_game<void>(kMoveToRefined, record, 4u, action, 0u, load<float>(frame[kLocalX]), load<float>(frame[kLocalZ]));
    call_game<void>(kMarkDefaultOnCycle, player, kMarkPeriod, kMarkWindow);
    return kSubmitted;
}

// The preset action word at 0C138994 is copied (index, mode and side fields) and applied through 0C061078 with the
// preset record 0C12BE14 - but only when the player's object is not of type 16, its id is not 590 and the match
// record's word +0x24 lies strictly between 60 and 90; the player's flag word +0x18 gains 0x50 then. Either way the
// record's target becomes the player's own position (mode 1, with the player's word +0x2C as the value).
int32_t player_act_apply_preset_and_hold(uint32_t player, ContextPointer context) {
    constexpr uint32_t kSavedBytes = 12, kLocalBytes = 4;  // two registers, the return address; the action word
    constexpr uint32_t kLocalAction = 0;
    constexpr uint32_t kPlayerObjectId = 0x44;  // s16: index into the context's object array
    constexpr uint32_t kObjectType = 17;  // u8
    constexpr uint8_t kExcludedType = 16;
    constexpr int16_t kExcludedId = 590;
    constexpr uint32_t kCtxMatchRecord = 0x34, kMatchTimer = 0x24;  // word of the match record
    constexpr int32_t kTimerAbove = 60, kTimerBelow = 90;
    constexpr uint32_t kPlayerFlags = 0x18;
    constexpr uint32_t kHoldFlags = 0x50;
    constexpr uint32_t kRecordApplyTarget = 0x274;  // record + 0x274 is the first argument of the apply step
    constexpr uint32_t kPresetActionWord = 0x0C138994;
    constexpr uint32_t kPresetRecord = 0x0C12BE14;
    constexpr uint32_t kApplyAction =
        0x0C061078;  // ai_pipeline_apply_action(target, player, preset, action) + four pushed words
    constexpr uint32_t kHoldMode = 1;
    constexpr uint32_t kPositionX = 0x470, kPositionZ = 0x478;
    const MatchContext ctx(context);
    const GuestFrame frame(kSavedBytes + kLocalBytes);
    const uint32_t record = action_record(player);
    const int16_t id = load<int16_t>(player + kPlayerObjectId);
    const uint32_t object = load<uint32_t>(ctx.object_array() + 4 * static_cast<uint32_t>(static_cast<int32_t>(id)));
    auto match_timer = [&] { return load<int32_t>(load<uint32_t>(context.address + kCtxMatchRecord) + kMatchTimer); };
    if (load<uint8_t>(object + kObjectType) != kExcludedType && id != kExcludedId && match_timer() > kTimerAbove &&
        !(match_timer() >= kTimerBelow)) {
        store<uint32_t>(player + kPlayerFlags, load<uint32_t>(player + kPlayerFlags) | kHoldFlags);
        copy_action_word(frame[kLocalAction], kPresetActionWord);
        const PushedWords applyWords{1, 0, 0, 1};
        call_game<void>(kApplyAction, record + kRecordApplyTarget, player, kPresetRecord, frame[kLocalAction]);
    }
    set_target(record, kHoldMode, load<uint32_t>(player + kPlayerValue), load<float>(player + kPositionX),
               load<float>(player + kPositionZ));
    return kSubmitted;
}

// Like player_act_slot_submit_checked, with mode 3 and refinement kind 2: after the cycle mark, unless
// player_act_walk_if_mate_near (0C0DF174) already walked to the slot's point of the first event list, the record is
// walked there with the action the AI chooses for index 1.
int32_t player_act_slot_submit_refined(uint32_t player, uint32_t slot) {
    constexpr uint32_t kSavedBytes = 16, kLocalBytes = 4;  // a register, fr15, fr14, the return address; the record
    constexpr uint32_t kLocalRecord = 0;
    constexpr uint32_t kMoveMode = 3, kRefineKind = 2;
    const GuestFrame frame(kSavedBytes + kLocalBytes);
    store<uint32_t>(frame[kLocalRecord], action_record(player));
    const uint32_t entry = kSlotTable + (slot & 0xFF) * kSlotSize;
    const float x = load<float>(entry + kSlotX);
    const float z = load<float>(entry + kSlotZ);
    call_game<void>(kMarkDefaultOnCycle, player, kMarkPeriod, kMarkWindow);
    if (static_cast<int8_t>(call_game<int32_t>(kNearbyCheck, player, x, z)) == 0) {
        const PushedWords refineKind{kRefineKind};
        const uint32_t action = call_game<uint32_t>(kSelectAction, player, 1u);
        call_game<void>(kMoveToRefined, load<uint32_t>(frame[kLocalRecord]), kMoveMode, action, 0u, x, z);
    }
    return kSubmitted;
}

// Sets the record's marked player to 25. Before the match state's word +0xB8 reaches 240 the record is walked (mode 4)
// to the player's own position with the record's word +0x84 as the value; afterwards, unless
// player_act_walk_if_mate_near (0C0DF174) already walked to the slot's point of the first event list, it is walked
// there with the action the AI chooses for index 2.
int32_t player_act_slot_submit_after_delay(uint32_t player, uint32_t slot, ContextPointer context) {
    constexpr uint32_t kSavedBytes = 20;  // two registers, fr15, fr14, the return address
    constexpr uint32_t kStateCounter = 0xB8;  // word of the match state record
    constexpr int32_t kCounterReady = 240;
    constexpr uint32_t kRecordValue = 0x84;
    constexpr uint32_t kPositionX = 0x470, kPositionZ = 0x478;
    const MatchContext ctx(context);
    const GuestFrame frame(kSavedBytes);
    const uint32_t entry = kSlotTable + (slot & 0xFF) * kSlotSize;
    const uint32_t record = action_record(player);
    const float x = load<float>(entry + kSlotX);
    const float z = load<float>(entry + kSlotZ);
    store<int32_t>(record + kMarkedPlayer, kMarkDefault);
    if (load<int32_t>(ctx.state() + kStateCounter) < kCounterReady) {
        call_game<void>(kMoveTo, record, 4u, load<uint32_t>(record + kRecordValue), 0u,
                        load<float>(player + kPositionX), load<float>(player + kPositionZ));
    } else if (static_cast<int8_t>(call_game<int32_t>(kNearbyCheck, player, x, z)) == 0) {
        const uint32_t action = call_game<uint32_t>(kSelectAction, player, 2u);
        call_game<void>(kMoveTo, record, 4u, action, 0u, x, z);
    }
    return kSubmitted;
}

// Walks the record towards the partner named by the slot's entry of the second event list (its word +8, a player
// number): the target is the point player_step_motion (0C0C97B6) gives for the partner's record - or, when the two
// records' kinds (+17) fit together, the midpoint of that point and the one it gives for the player's own record. While
// the team's word +872 holds the partner record's word +4 and the partner's byte +120 is 0, the team word is -2 during
// the partner's step. The move (bounds kind 1) uses mode 1 when both of the record's floats +164 and +148 exceed 6,
// mode 4 otherwise, with the value easing the heading (player_ease_heading_to_point, 0) returns.
int32_t player_act_approach_partner(uint32_t player, uint32_t slot, ContextPointer context) {
    constexpr uint32_t kSavedBytes = 28, kLocalBytes = 16;  // six registers, the return address; two points
    constexpr uint32_t kLocalX = 0, kLocalZ = 4, kLocalOwnX = 8, kLocalOwnZ = 12;
    constexpr uint32_t kListBPartners = 0x0C2C0438;  // word +8 of the second event list's first entry
    constexpr uint32_t kRecordKind = 17;  // s8
    constexpr uint32_t kRecordTag = 4;  // word
    constexpr uint32_t kRecordBusy = 120;  // s8
    constexpr uint32_t kTeamTracked = 872;  // word: a record tag, -2 for none
    constexpr int32_t kNoTag = -2;
    constexpr uint32_t kRecordReachA = 164, kRecordReachB = 148;  // floats
    constexpr uint32_t kBoundsKind = 1;
    const float kReachLimit = 6.0f;
    const MatchContext ctx(context);
    const GuestFrame frame(kSavedBytes + kLocalBytes);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeamByteOffset));
    const uint32_t record = action_record(player);
    const uint32_t partnerNumber = load<uint32_t>(kListBPartners + (slot & 0xFF) * kSlotSize);
    const uint32_t partner = action_record(ctx.player(static_cast<int32_t>(partnerNumber)));
    const int8_t ownKind = load<int8_t>(record + kRecordKind);
    const int8_t partnerKind = load<int8_t>(partner + kRecordKind);
    const uint32_t partnerTag = load<uint32_t>(partner + kRecordTag);
    bool fit = false;
    switch (partnerKind) {
        case 15: fit = ownKind == 14 || ownKind == 16; break;
        case 16: fit = ownKind == 14 || ownKind == 15; break;
        case 1: fit = ownKind == 2 || ownKind == 3; break;
        case 2: fit = ownKind == 1 || ownKind == 4; break;
        case 3: fit = ownKind == 1; break;
        case 4: fit = ownKind == 2; break;
        case 19: fit = ownKind == 5 || ownKind == 12; break;
        case 20: fit = ownKind == 5 || ownKind == 13; break;
        case 12: fit = ownKind == 19 || ownKind == 7 || ownKind == 13; break;
        case 13: fit = ownKind == 20 || ownKind == 6 || ownKind == 12; break;
        case 5: fit = ownKind == 19 || ownKind == 20 || ownKind == 7 || ownKind == 6; break;
        default: break;
    }
    if (load<uint32_t>(team + kTeamTracked) == partnerTag && load<int8_t>(partner + kRecordBusy) == 0) {
        store<int32_t>(team + kTeamTracked, kNoTag);
        call_game<void>(kStepMotion, partner, frame[kLocalX], frame[kLocalZ]);
        store<uint32_t>(team + kTeamTracked, partnerTag);
    } else {
        call_game<void>(kStepMotion, partner, frame[kLocalX], frame[kLocalZ]);
    }
    if (fit) {
        call_game<void>(kStepMotion, record, frame[kLocalOwnX], frame[kLocalOwnZ]);
        const float kTwo = 1.0f + 1.0f;
        store<float>(frame[kLocalX], (load<float>(frame[kLocalX]) + load<float>(frame[kLocalOwnX])) / kTwo);
        store<float>(frame[kLocalZ], (load<float>(frame[kLocalZ]) + load<float>(frame[kLocalOwnZ])) / kTwo);
    }
    const uint32_t mode =
        load<float>(record + kRecordReachA) > kReachLimit && load<float>(record + kRecordReachB) > kReachLimit ? 1 : 4;
    const uint32_t value = call_game<uint32_t>(kEaseHeading, player, 0u);
    call_game<void>(kMoveTo, record, mode, value, kBoundsKind, load<float>(frame[kLocalX]),
                    load<float>(frame[kLocalZ]));
    return kSubmitted;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DB1C4, player_check_action_3, game::player::player_check_action_3)
VS2_GAME_FUNCTION(0x0C0DB1F0, player_check_action_4, game::player::player_check_action_4)
VS2_GAME_FUNCTION(0x0C0DB21C, player_check_action_5, game::player::player_check_action_5)
VS2_GAME_FUNCTION(0x0C0DBBBA, player_check_slot, game::player::player_check_slot)
VS2_GAME_FUNCTION(0x0C0DC632, player_action_submit_zero, game::player::player_action_submit_zero)
VS2_GAME_FUNCTION(0x0C0DC6FE, player_action_submit_target, game::player::player_action_submit_target)
VS2_GAME_FUNCTION(0x0C0DF646, player_action_submit_target_for_replay, game::player::player_action_submit_target)
VS2_GAME_FUNCTION(0x0C0DC39A, player_action_submit_ground, game::player::player_action_submit_ground)
VS2_GAME_FUNCTION(0x0C0DC5E8, player_action_submit_pos, game::player::player_action_submit_pos)
VS2_GAME_FUNCTION(0x0C0DC426, player_action_submit_flags, game::player::player_action_submit_flags)
VS2_GAME_FUNCTION(0x0C0DC492, player_action_submit_speed, game::player::player_action_submit_speed)
VS2_GAME_FUNCTION(0x0C0DF9D0, player_act_submit_scaled, game::player::player_act_submit_scaled)
VS2_GAME_FUNCTION(0x0C0DFA54, player_act_submit_vel, game::player::player_act_submit_vel)
VS2_GAME_FUNCTION(0x0C0DEC92, player_act_timer_check, game::player::player_check_slot)
VS2_GAME_FUNCTION(0x0C0DEAFC, player_act_table_submit, game::player::player_act_table_submit)
VS2_GAME_FUNCTION(0x0C0DF374, player_act_submit_slot_point_then_mark, game::player::player_act_submit_slot_point_then_mark)
VS2_GAME_FUNCTION(0x0C0DF3C8, player_act_submit_ctx14_point58_then_mark, game::player::player_act_submit_ctx14_point58_then_mark)
VS2_GAME_FUNCTION(0x0C0DF410, player_act_submit_ctx18_point10_then_mark, game::player::player_act_submit_ctx18_point10_then_mark)
VS2_GAME_FUNCTION(0x0C0C86E4, player_move_to, game::player::player_move_to)
VS2_GAME_FUNCTION(0x0C0C873C, player_move_to_refined, game::player::player_move_to_refined)
VS2_GAME_FUNCTION(0x0C0DE87A, player_act_submit_record_point, game::player::player_act_submit_record_point)
VS2_GAME_FUNCTION(0x0C0DEBB4, player_act_aim_submit, game::player::player_act_aim_submit)
VS2_GAME_FUNCTION(0x0C0DEC24, player_act_slot_submit_checked, game::player::player_act_slot_submit_checked)
VS2_GAME_FUNCTION(0x0C0DBB50, player_act_submit_partner_point, game::player::player_act_submit_partner_point)
VS2_GAME_FUNCTION(0x0C0DF174, player_act_walk_if_mate_near, game::player::player_act_walk_if_mate_near)
VS2_GAME_FUNCTION(0x0C0DB46A, player_act_aim_submit_then_mark, game::player::player_act_aim_submit_then_mark)
VS2_GAME_FUNCTION(0x0C0DB6C4, player_act_apply_preset_and_hold, game::player::player_act_apply_preset_and_hold)
VS2_GAME_FUNCTION(0x0C0DEB48, player_act_slot_submit_refined, game::player::player_act_slot_submit_refined)
VS2_GAME_FUNCTION(0x0C0DECD0, player_act_slot_submit_after_delay, game::player::player_act_slot_submit_after_delay)
VS2_GAME_FUNCTION(0x0C0DB280, player_act_approach_partner, game::player::player_act_approach_partner)
