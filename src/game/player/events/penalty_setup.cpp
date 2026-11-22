// A penalty kick as a team action (the action state record of player_init_action_state 0C0F5714): its setup, and
// where it places each player - the taker behind the spot, the others outside the area or, in the shootout phase,
// in a line by kicking order.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kStorePosXy = 0x0C0F25F8;           // player_store_pos_xy(action, x, z): the spot
constexpr uint32_t kSetDefaultHeadingWindow = 0x0C0F0C4A;  // player_set_default_heading_window(action)
constexpr uint32_t kPickKicker = 0x0C0F168A;           // pk_shootout_pick_kicker(action)
constexpr uint32_t kClearSpotArea = 0x0C0F1BFC;        // set_piece_clear_spot_area(action)
constexpr uint32_t kUpdatePlayerFloatPairs = 0x0C0F518A;  // team_update_player_float_pairs(action)
constexpr uint32_t kPenaltyPlace = 0x0C0F4646;         // player_penalty_place(action, player)
constexpr uint32_t kRandFloatAbs = 0x0C10AA1C;         // rand_float_abs() -> 0..1
constexpr uint32_t kPolarOffset = 0x0C0E4EF8;          // math_polar_offset16(angle, &x, &z, x, z, radius)
constexpr uint32_t kSetStepTarget = 0x0C0F263C;        // player_set_step_target(action, player, x, z)
constexpr uint32_t kSlotMeanExtent = 0x0C0E50E2;       // player_slot_mean_extent(player) -> float
constexpr uint32_t kCountOffset = 0x0C0E5108;          // player_count_offset(player) -> float

// The action record.
constexpr uint32_t kActionTeam = 8;            // u8: the kicking team (index into MatchContext::team)
constexpr uint32_t kActionOtherTeam = 9;       // u8
constexpr uint32_t kActionKind = 10;           // u8: 6 in phase 8, else 7
constexpr uint32_t kActionSpotX = 28, kActionSpotZ = 32;  // floats (set by player_store_pos_xy)
constexpr uint32_t kActionDirection = 60, kActionDirectionCopy = 62;  // s16: heading from the spot to the goal
constexpr uint32_t kActionState = 72;          // u8
constexpr uint32_t kActionWord76 = 76;         // word: cleared
constexpr uint32_t kActionDelay = 84;          // float: frames before the kick
constexpr uint32_t kActionAimZ = 88;           // float: where the taker aims across the goal
constexpr uint32_t kActionDistance = 92;       // float: the taker's distance from the spot (negative: behind it)
constexpr uint32_t kActionKickOrder = 97;      // 2 x 11 s8: kicking order (player slots) by team byte +0
constexpr uint32_t kActionRandomAim = 336;     // word: 1 when the aim was rolled

// Player, AI and team records.
constexpr uint32_t kPlayerSlot = 12, kPlayerTeam = 14;  // s8
constexpr uint32_t kPlayerFlags = 24;          // word
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kAiKeeper = 15;             // s8: 1 for the goalkeeper
constexpr uint32_t kAiBusy = 17, kAiBusyOther = 18;  // s8
constexpr uint32_t kAiHeading = 204;           // word: the heading the player takes
constexpr uint32_t kHeldX = 456, kHeldZ = 460, kDirectX = 464, kDirectZ = 468;
constexpr uint32_t kTeamOrderRow = 0;          // s8: row of the kicking order
constexpr uint32_t kTeamPostA = 64, kTeamPostB = 68;  // floats (post z in half goal widths; +68 also the spacing)
constexpr uint32_t kTeamAttack = 72;           // float: +1 or -1
constexpr uint32_t kTeamLineX = 76;            // float: scaled by 14 for the line-up
constexpr uint32_t kTeamHeadingOwn = 88, kTeamHeadingOther = 92;  // s16
constexpr uint32_t kTeamRandomAim = 120;       // word: 1 rolls the delay and the aim
constexpr uint32_t kTeamFrontX = 744, kTeamFrontZ = 748;  // floats
constexpr uint32_t kTeamTaker = 792;           // word: slot of the taker
constexpr uint32_t kCtxPhaseRecord = 52;       // context: record whose s16 +16 is the match phase
constexpr uint32_t kPhase = 16;

constexpr int16_t kPhaseKind6 = 8, kPhaseShootout = 9;
constexpr uint8_t kKindPhase8 = 6, kKindOther = 7, kStatePenalty = 5;
constexpr uint32_t kPlacedFlags = 0x6000;
constexpr int32_t kTeamSize = 11, kPlayerCount = 22;
constexpr uint32_t kOrderRowBytes = 11;

constexpr float kTakerDistance = -2.5f;
constexpr float kSpotX = 41.5f, kGoalLineX = 52.5f;
constexpr float kLongDelayChance = 0x1.333332p-2f;  // 0.3 (0x3E999999)
constexpr float kLongDelaySteps = 21.0f, kShortDelaySteps = 19.0f;
constexpr int32_t kDelayStep = 4, kDelayBase = 10;
constexpr float kFixedDelay = 4.0f;
constexpr float kAimChoices = 9.0f;
constexpr float kAimInside = 0x1.3851eap+1f;   // 2.44 (0x401C28F5)
constexpr float kAimWide = 0x1.a8ac5ap+1f;     // 3.3177598 (0x4054562D)
constexpr float kQuarter = 0.25f;
constexpr float kHeldDistance = 2.0f;
constexpr float kAreaEdgeX = 0x1.208f5cp+5f;   // 36.07 (0x421047AE)
constexpr float kLineSpacingX = 14.0f, kLineOffsetZ = 3.0f;

int16_t match_phase(ContextPointer context) { return load<int16_t>(context_word(context, kCtxPhaseRecord) + kPhase); }

}  // namespace

// player_penalty_setup @0C0F441E: sets up a penalty for the action's team: kind 6 or 7 by phase, the spot 41.5 out
// on the team's side (team 1 at -41.5), the direction from the spot to the goal centre, the taker 2.5 behind it.
// A team with flag +120 rolls the delay (10 + 4 * 0..20 frames) and the aim (one of 9: wide or inside of either
// post, or the centre); otherwise the delay is 4 and the aim is left. Then the default heading window, the kicker,
// every player's place, the area clearance and, as a tail call, the players' float pairs.
void penalty_setup(uint32_t action, ContextPointer context) {
    {
        const GuestFrame frame(40);   // r8..r13, fr13..fr15 and pr
        const MatchContext ctx(context);
        const uint32_t team = ctx.team(load<uint8_t>(action + kActionTeam));
        store<uint8_t>(action + kActionKind, match_phase(context) == kPhaseKind6 ? kKindPhase8 : kKindOther);
        store<uint32_t>(action + kActionWord76, 0);
        store<float>(action + kActionDistance, kTakerDistance);
        call_game<void>(kStorePosXy, action, load<uint8_t>(action + kActionTeam) == 1 ? -kSpotX : kSpotX, 0.0f);
        // The original adds 0 to -z (bit-exact except for the sign of a zero).
        const float goalX = load<uint8_t>(action + kActionTeam) == 1 ? -kGoalLineX : kGoalLineX;
        const float toGoalX = -load<float>(action + kActionSpotX) + goalX;
        const float toGoalZ = -load<float>(action + kActionSpotZ) + 0.0f;
        const int16_t direction = static_cast<int16_t>(context_angle(context, toGoalX, toGoalZ));
        store<int16_t>(action + kActionDirectionCopy, direction);
        store<int16_t>(action + kActionDirection, direction);

        if (load<uint32_t>(team + kTeamRandomAim) == 1) {
            const float steps = call_game<float>(kRandFloatAbs) > kLongDelayChance ? kLongDelaySteps : kShortDelaySteps;
            const uint32_t step = op_ftrc(call_game<float>(kRandFloatAbs) * steps);
            const int32_t delay = static_cast<int32_t>(step * kDelayStep + kDelayBase);
            store<float>(action + kActionDelay, static_cast<float>(delay));
            store<uint8_t>(action + kActionState, kStatePenalty);
            store<uint32_t>(action + kActionRandomAim, 1);
            float aim;
            switch (op_ftrc(call_game<float>(kRandFloatAbs) * kAimChoices)) {
                case 0:
                case 1: aim = load<float>(team + kTeamPostA) * kAimWide; break;
                case 2:
                case 3: aim = load<float>(team + kTeamPostA) * kAimInside; break;
                case 4: aim = 0.0f; break;
                case 5:
                case 6: aim = load<float>(team + kTeamPostB) * kAimInside; break;
                default: aim = load<float>(team + kTeamPostB) * kAimWide; break;
            }
            store<float>(action + kActionAimZ, aim);
        } else {
            store<uint8_t>(action + kActionState, kStatePenalty);
            store<float>(action + kActionDelay, kFixedDelay);
            store<uint32_t>(action + kActionRandomAim, 0);
        }

        call_game<void>(kSetDefaultHeadingWindow, action);
        call_game<void>(kPickKicker, action);
        for (int32_t index = 0; index < kPlayerCount; ++index) {
            call_game<void>(kPenaltyPlace, action, ctx.player(index));
        }
        call_game<void>(kClearSpotArea, action);
    }
    tail_call_game<void>(kUpdatePlayerFloatPairs, action);
}

// player_penalty_place @0C0F4646: the player's place for the penalty (direct and held point of its AI record).
// The taker (the kicking team's +792) stands at the action's distance along the direction from the spot, its held
// point 2 along it. Outside the shootout phase (9) a busy player gets a step target; an idle one stands at its
// team's front point, or a quarter towards the attack and a quarter post out for the defending side. In the
// shootout, an idle player of the action's second team gets that quarter point, the keeper its slot extent and count
// offset, and the others a line from the area edge by their place in the kicking order, facing their team's heading.
// Every placed player except the shootout keeper and the line-up gets flags 0x6000.
void penalty_place(uint32_t action, uint32_t player, ContextPointer context) {
    // The original saves MACL on entry and restores it on exit, hiding its callees' and its own products.
    const SavedMacl savedMacl;
    const GuestFrame frame(32);   // r10..r13, pr, macl and the out point
    constexpr uint32_t kLocalX = 0, kLocalZ = 4;
    const MatchContext ctx(context);
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeam));

    const auto own_team = [&]() {
        return static_cast<int32_t>(load<uint8_t>(action + kActionTeam)) == load<int8_t>(player + kPlayerTeam);
    };
    const auto is_taker = [&]() {
        return own_team() && load<uint32_t>(ctx.team(load<uint8_t>(action + kActionTeam)) + kTeamTaker) ==
                                 static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSlot)));
    };
    const auto set_flags = [&]() {
        store<uint32_t>(player + kPlayerFlags, load<uint32_t>(player + kPlayerFlags) | kPlacedFlags);
    };
    const auto copy_held = [&]() {
        store<float>(ai + kHeldX, load<float>(ai + kDirectX));
        store<float>(ai + kHeldZ, load<float>(ai + kDirectZ));
    };
    const auto place_quarter = [&]() {
        store<float>(ai + kDirectX, kQuarter * load<float>(team + kTeamAttack) + load<float>(team + kTeamFrontX));
        store<float>(ai + kDirectZ, load<float>(team + kTeamPostA) * kQuarter);
    };
    const auto place_taker = [&]() {
        const auto along = [&](float radius) {
            call_game<void>(kPolarOffset, static_cast<uint32_t>(load<uint16_t>(action + kActionDirection)),
                            frame[kLocalX], frame[kLocalZ], load<float>(action + kActionSpotX),
                            load<float>(action + kActionSpotZ), radius);
        };
        along(load<float>(action + kActionDistance));
        store<float>(ai + kDirectX, load<float>(frame[kLocalX]));
        store<float>(ai + kDirectZ, load<float>(frame[kLocalZ]));
        along(kHeldDistance);
        store<float>(ai + kHeldX, load<float>(frame[kLocalX]));
        store<float>(ai + kHeldZ, load<float>(frame[kLocalZ]));
        set_flags();
    };

    if (match_phase(context) != kPhaseShootout) {
        if (is_taker()) {
            place_taker();
            return;
        }
        if (load<int8_t>(ai + kAiBusy) != 0) {
            call_game<void>(kSetStepTarget, action, player, load<float>(action + kActionSpotX),
                            load<float>(action + kActionSpotZ));
            return;
        }
        if (own_team()) {
            store<float>(ai + kDirectX, load<float>(team + kTeamFrontX));
            store<float>(ai + kDirectZ, load<float>(team + kTeamFrontZ));
        } else {
            place_quarter();
        }
        copy_held();
        set_flags();
        return;
    }

    if (is_taker()) {
        place_taker();
        return;
    }
    if (static_cast<int32_t>(load<uint8_t>(action + kActionOtherTeam)) == load<int8_t>(player + kPlayerTeam) &&
        load<int8_t>(ai + kAiBusyOther) == 0) {
        place_quarter();
        copy_held();
        set_flags();
        return;
    }
    if (load<int8_t>(ai + kAiKeeper) == 1) {
        store<float>(frame[kLocalX], call_game<float>(kSlotMeanExtent, player));
        store<float>(frame[kLocalZ], call_game<float>(kCountOffset, player));
    } else {
        const uint32_t kickingTeam = ctx.team(load<uint8_t>(action + kActionTeam));
        const int32_t orderRow = load<int8_t>(team + kTeamOrderRow);
        const uint32_t row = action + kActionKickOrder + kOrderRowBytes * static_cast<uint32_t>(orderRow);
        const auto slot = [&]() { return load<int8_t>(player + kPlayerSlot); };
        int32_t place = 0;
        while (place < kTeamSize && load<int8_t>(row + static_cast<uint32_t>(place)) != slot()) ++place;
        const float lineX =
            kAreaEdgeX * load<float>(kickingTeam + kTeamAttack) + load<float>(kickingTeam + kTeamLineX) * kLineSpacingX;
        store<float>(frame[kLocalX], lineX);
        const float spacing = load<float>(team + kTeamPostB);
        store<float>(frame[kLocalZ], spacing * kLineOffsetZ + static_cast<float>(place) * spacing);
    }
    store<float>(ai + kDirectX, load<float>(frame[kLocalX]));
    store<float>(ai + kDirectZ, load<float>(frame[kLocalZ]));
    store<float>(ai + kHeldX, load<float>(frame[kLocalX]));
    store<float>(ai + kHeldZ, load<float>(frame[kLocalZ]));
    const uint32_t heading = own_team() ? kTeamHeadingOwn : kTeamHeadingOther;
    store<uint32_t>(ai + kAiHeading, load<uint16_t>(team + heading));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F441E, player_penalty_setup, game::player::penalty_setup)
VS2_GAME_FUNCTION(0x0C0F4646, player_penalty_place, game::player::penalty_place)
