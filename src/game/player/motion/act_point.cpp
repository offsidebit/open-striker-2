// The action step that walks a player to the point his AI picked (player_ai_pick_target_point, kept in the AI record
// at +0x240/+0x244 with a kind byte at +0x24C). The step first lets the ball owner's AI claim the player as a target,
// then asks for a state switch; only when no switch happens is the player walked, normally (mode 4) or, when the
// point lies in the ball's direction of travel and in his own facing, with mode 0.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSetTargetIfFree = 0x0C0E4C18;  // player_set_target_if_free(ai, slot)
constexpr uint32_t kPickTargetPoint = 0x0C0E447E;  // player_ai_pick_target_point(player)
constexpr uint32_t kPairCheck = 0x0C0E3D12;        // (player, owner) -> 1 = state 5
constexpr uint32_t kTrySwitchState = 0x0C0E4A44;   // player_try_switch_state(ai, state) -> 1 = switched
constexpr uint32_t kEaseHeading = 0x0C0E3584;      // player_ease_heading_to_point(player, step) -> value
constexpr uint32_t kMoveTo = 0x0C0C86E4;           // player_move_to(ai, mode, value, boundsKind, x, z)

// Player record.
constexpr uint32_t kSlot = 12;                     // s8
constexpr uint32_t kPositionX = 1136, kPositionZ = 1144;
constexpr uint32_t kAiRecord = 3328;

// AI record.
constexpr uint32_t kHeading = 132;                 // s16
constexpr uint32_t kKindCopy = 168;                // byte: copy of kPointKind
constexpr uint32_t kPointWordCopy = 172;           // word: copy of kPointWord
constexpr uint32_t kHeldPoint = 236;               // u8: 1 = walk with mode 0 directly
constexpr uint32_t kMarkedPlayer = 264;             // word: a player number, -2 for none
constexpr uint32_t kPointX = 576, kPointZ = 580;   // floats
constexpr uint32_t kPointWord = 584;               // word copied along with the kind
constexpr uint32_t kPointKind = 588;               // byte: what the point is for
constexpr uint32_t kSwitchResult = 964;            // s8: returned after a switch

constexpr uint32_t kMarkDefault = 25;
// Match state words, the world byte that disables the far kinds, and the ball's current sample.
constexpr uint32_t kStatePhase = 4, kStateOwner = 80;
constexpr uint32_t kPhasePlay = 7;
constexpr uint32_t kWorldNoFarKinds = 14680;
constexpr uint32_t kWorldBallNow = 0x3898;
constexpr uint32_t kSampleHeading = 6;             // s16

constexpr uint32_t kQuarterTurn = 16383;

uint32_t turn_between(uint32_t a, uint32_t b) {
    const int32_t difference = static_cast<int16_t>(a - b);
    return static_cast<uint32_t>(difference >= 0 ? difference : -difference) & 0xFFFF;
}

uint32_t s16_at(uint32_t address) { return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(address))); }

}  // namespace

// Returns the state switch's byte when a switch happened, else the state that was asked for (7, 5 or 3).
int32_t player_act_walk_to_ai_point(uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 36;  // six registers, fr14, fr15 and the return address
    constexpr int32_t kStateFarKind = 7, kStatePaired = 5, kStateDefault = 3;
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t ai = load<uint32_t>(player + kAiRecord);
    const uint32_t owner = ctx.player(static_cast<int32_t>(load<uint32_t>(ctx.state() + kStateOwner)));
    call_game<void>(kSetTargetIfFree, load<uint32_t>(owner + kAiRecord),
                    static_cast<int32_t>(load<int8_t>(player + kSlot)));
    call_game<void>(kPickTargetPoint, player);

    const float x = load<float>(ai + kPointX);
    const float z = load<float>(ai + kPointZ);
    const uint8_t kind = load<uint8_t>(ai + kPointKind);
    store<uint32_t>(ai + kMarkedPlayer, kMarkDefault);
    const auto far_kinds_off = [&ctx]() { return load<int8_t>(ctx.world() + kWorldNoFarKinds) == 1; };

    int32_t state;
    if (!(kind > 5) && far_kinds_off()) {
        state = kStateFarKind;
    } else {
        state = call_game<int32_t>(kPairCheck, player, owner) == 1 ? kStatePaired : kStateDefault;
    }
    if (call_game<int32_t>(kTrySwitchState, ai, state) == 1) return load<int8_t>(ai + kSwitchResult);

    const uint32_t value = call_game<uint32_t>(kEaseHeading, player, 0u);
    uint32_t mode = 0;
    if (load<uint8_t>(ai + kHeldPoint) != 1) {
        const uint32_t routine = load<uint32_t>(context.address);  // the context's direction routine (dx, dz)
        const float dz = z - load<float>(player + kPositionZ);
        const float dx = x - load<float>(player + kPositionX);
        const uint32_t direction = static_cast<uint16_t>(call_game<int32_t>(routine, dx, dz));
        store<uint8_t>(ai + kKindCopy, kind);
        store<uint32_t>(ai + kPointWordCopy, load<uint32_t>(ai + kPointWord));
        // Kinds 6 and 7 count only while the world allows them; kinds up to 5 never do.
        bool aligned = kind >= 8 || (kind > 5 && !far_kinds_off());
        aligned = aligned && load<uint32_t>(ctx.state() + kStatePhase) == kPhasePlay;
        aligned = aligned && turn_between(direction, s16_at(load<uint32_t>(ctx.world() + kWorldBallNow) +
                                                            kSampleHeading)) < kQuarterTurn;
        aligned = aligned && turn_between(direction, s16_at(ai + kHeading)) < kQuarterTurn;
        mode = aligned ? 0 : 4;
    }
    call_game<void>(kMoveTo, ai, mode, value, 1u, x, z);
    return state;
}

// The action step that keeps a player beside the opponent the match state names (its word +176): the point is the
// opponent's position moved a quarter turn off the direction to him, by -0.4, 0 or +0.4 depending on the player's
// controller byte (+13, taken mod 3), and, with match option 2, half a unit further on behind him. The player stays
// on his own spot (mode 4) while the opponent plays one of four animations, and during clock phase 9 until a time
// that depends on the controller byte. Returns 7.
int32_t player_act_shadow_opponent(uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 28;  // four registers, the return address and the point
    constexpr uint32_t kLocalZ = 0, kLocalX = 4;
    constexpr uint32_t kSetTargetPos = 0x0C0C869C;  // player_set_target_pos(ai, mode, value, x, z)
    constexpr uint32_t kPolarOffset = 0x0C0E4EF8;   // math_polar_offset16(angle, &x, &z, x, z, radius)
    constexpr uint32_t kStateOpponent = 176;        // match state word: a player index
    constexpr uint32_t kController = 13;            // player s8
    constexpr uint32_t kTargetValue = 44;           // player word handed to the target setter
    constexpr uint32_t kAnimId = 68;                // s16
    constexpr uint32_t kOptionsSide = 9;            // u8 of the match options; 2 = also step behind
    constexpr uint32_t kClockPhase = 16, kClockMinor = 20;  // s16 of the clock record
    constexpr uint32_t kClockMajor = 32;            // word of the clock record
    constexpr uint32_t kModeOwnSpot = 4, kModeBeside = 3;
    constexpr uint32_t kQuarterTurnAngle = 16383, kHalfTurnAngle = 32768;
    const float kSideStep = float_from_bits(0x3ECCCCCC);  // 0.4, one ulp below 0.4f
    constexpr float kBehindStep = 0.5f;
    constexpr int32_t kSubmitted = 7;

    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t ai = load<uint32_t>(player + kAiRecord);
    const uint32_t opponent = ctx.player(static_cast<int32_t>(load<uint32_t>(ctx.state() + kStateOpponent)));
    const uint32_t routine = load<uint32_t>(context.address);  // the context's direction routine (dx, dz)
    const float dz = load<float>(opponent + kPositionZ) - load<float>(player + kPositionZ);
    const float dx = load<float>(opponent + kPositionX) - load<float>(player + kPositionX);
    const int32_t direction = static_cast<int16_t>(call_game<int32_t>(routine, dx, dz));
    store<float>(frame[kLocalX], load<float>(opponent + kPositionX));
    store<float>(frame[kLocalZ], load<float>(opponent + kPositionZ));
    const int32_t side = game_mod(load<int8_t>(player + kController), 3);
    const float radius = (static_cast<float>(side) + -1.0f) * kSideStep;
    call_game<void>(kPolarOffset, (static_cast<uint32_t>(direction) + kQuarterTurnAngle) & 0xFFFF, frame[kLocalX],
                    frame[kLocalZ], load<float>(frame[kLocalX]), load<float>(frame[kLocalZ]), radius);
    if (load<uint8_t>(context_word(context, kCtxOptions) + kOptionsSide) == 2) {
        call_game<void>(kPolarOffset, (static_cast<uint32_t>(direction) + kHalfTurnAngle) & 0xFFFF, frame[kLocalX],
                        frame[kLocalZ], load<float>(frame[kLocalX]), load<float>(frame[kLocalZ]), kBehindStep);
    }

    const auto stay = [&]() {
        call_game<void>(kSetTargetPos, ai, kModeOwnSpot, load<uint32_t>(player + kTargetValue),
                        load<float>(player + kPositionX), load<float>(player + kPositionZ));
    };
    const int32_t anim = load<int16_t>(opponent + kAnimId);
    if (anim == 490 || anim == 483 || anim == 491 || anim == 487) {
        stay();
    } else {
        call_game<void>(kSetTargetPos, ai, kModeBeside, load<uint32_t>(player + kTargetValue),
                        load<float>(frame[kLocalX]), load<float>(frame[kLocalZ]));
    }

    const uint32_t clock = context_word(context, kCtxClock);
    if (load<int16_t>(clock + kClockPhase) != 9) return kSubmitted;
    // The time limit: 50 - 3c for controllers 7, 9 and 10, 50 - 8c for 3, 4 and 6 (minor limit 5), else 89 - c
    // (minor limit 6).
    const int32_t controller = load<int8_t>(player + kController);
    int32_t minorLimit = 5;
    int32_t majorLimit;
    if (controller == 7 || controller == 9 || controller == 10) {
        majorLimit = 50 - 3 * controller;
    } else if (controller == 4 || controller == 3 || controller == 6) {
        majorLimit = 50 - 8 * controller;
    } else {
        minorLimit = 6;
        majorLimit = 89 - controller;
    }
    const int32_t minor = load<int16_t>(context_word(context, kCtxClock) + kClockMinor);
    if (minor >= minorLimit) {
        if (load<int16_t>(context_word(context, kCtxClock) + kClockMinor) != minorLimit) return kSubmitted;
        if (!(load<int32_t>(context_word(context, kCtxClock) + kClockMajor) > majorLimit)) return kSubmitted;
    }
    stay();
    return kSubmitted;
}

// The same walk to the AI's point for a player measured against the other team's player named by its word +776
// (instead of the ball owner, and without the target claim), moving with the action the AI chooses for index 0. A
// held point walks with mode 0; in match phase 8 the walk uses mode 4 without bounds; kinds up to 5 (and 6 and 7
// while the world disallows them) walk refined with mode 4; other kinds walk refined with mode 0 when, in phase 7,
// the point lies within a quarter turn of both the ball's heading and the AI's heading, and plainly with mode 4
// otherwise. The refined walks use refinement kind 2. Returns the state byte after a switch, else 7, 5 or 3.
int32_t player_act_walk_to_ai_point_against(uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 40;  // six registers, fr15, fr14, the return address and one local word
    constexpr uint32_t kLocalOther = 0;
    constexpr int32_t kStateFarKind = 7, kStatePaired = 5, kStateDefault = 3;
    constexpr uint32_t kOtherTeamIndex = 15;  // player s8
    constexpr uint32_t kTeamNamedPlayer = 776;  // team word: a player number
    constexpr uint32_t kSelectAction = 0x0C0E3622;   // ai_turn_heading(player, index) -> action
    constexpr uint32_t kMoveToRefined = 0x0C0C873C;  // player_move_to_refined(ai, mode, value, bounds, x, z) + kind
    constexpr uint32_t kPhaseUnbounded = 8;
    constexpr uint32_t kRefineKind = 2;
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t ai = load<uint32_t>(player + kAiRecord);
    const uint32_t otherTeam = ctx.team(load<int8_t>(player + kOtherTeamIndex));
    store<uint32_t>(frame[kLocalOther], ctx.player(static_cast<int32_t>(load<uint32_t>(otherTeam + kTeamNamedPlayer))));
    call_game<void>(kPickTargetPoint, player);

    const float x = load<float>(ai + kPointX);
    const float z = load<float>(ai + kPointZ);
    const uint8_t kind = load<uint8_t>(ai + kPointKind);
    store<uint32_t>(ai + kMarkedPlayer, kMarkDefault);
    const auto far_kinds_off = [&ctx]() { return load<int8_t>(ctx.world() + kWorldNoFarKinds) == 1; };

    int32_t state;
    if (!(kind > 5) && far_kinds_off()) {
        state = kStateFarKind;
    } else {
        const uint32_t other = load<uint32_t>(frame[kLocalOther]);
        state = call_game<int32_t>(kPairCheck, player, other) == 1 ? kStatePaired : kStateDefault;
    }
    if (call_game<int32_t>(kTrySwitchState, ai, state) == 1) return load<int8_t>(ai + kSwitchResult);

    const uint32_t action = call_game<uint32_t>(kSelectAction, player, 0u);
    if (load<uint8_t>(ai + kHeldPoint) == 1) {
        call_game<void>(kMoveTo, ai, 0u, action, 1u, x, z);
        return state;
    }
    const uint32_t routine = load<uint32_t>(context.address);  // the context's direction routine (dx, dz)
    const float dz = z - load<float>(player + kPositionZ);
    const float dx = x - load<float>(player + kPositionX);
    const uint32_t direction = static_cast<uint16_t>(call_game<int32_t>(routine, dx, dz));
    store<uint8_t>(ai + kKindCopy, kind);
    store<uint32_t>(ai + kPointWordCopy, load<uint32_t>(ai + kPointWord));
    if (load<uint32_t>(ctx.state() + kStatePhase) == kPhaseUnbounded) {
        call_game<void>(kMoveTo, ai, 4u, action, 0u, x, z);
        return state;
    }
    if (kind < 8 && (!(kind > 5) || far_kinds_off())) {
        const PushedWords refineKind{kRefineKind};
        call_game<void>(kMoveToRefined, ai, 4u, action, 1u, x, z);
        return state;
    }
    if (load<uint32_t>(ctx.state() + kStatePhase) == kPhasePlay &&
        turn_between(direction, s16_at(load<uint32_t>(ctx.world() + kWorldBallNow) + kSampleHeading)) < kQuarterTurn &&
        turn_between(direction, s16_at(ai + kHeading)) < kQuarterTurn) {
        const PushedWords refineKind{kRefineKind};
        call_game<void>(kMoveToRefined, ai, 0u, action, 1u, x, z);
        return state;
    }
    call_game<void>(kMoveTo, ai, 4u, action, 1u, x, z);
    return state;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DBC1E, player_act_walk_to_ai_point, game::player::player_act_walk_to_ai_point)
VS2_GAME_FUNCTION(0x0C0DF67A, player_act_shadow_opponent, game::player::player_act_shadow_opponent)
VS2_GAME_FUNCTION(0x0C0DEEB0, player_act_walk_to_ai_point_against, game::player::player_act_walk_to_ai_point_against)
