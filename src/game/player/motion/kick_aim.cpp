// The heading of a kick: the direction from the ball to the kick record's aim point, kept within the turn the
// player's action allows and pulled towards the goal for shots.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kHeadingWithinGoalPosts = 0x0C0F85BC;  // (player, heading, out, margin) -> 1 inside the posts
constexpr uint32_t kLerpByRatio = 0x0C0F7D22;             // util_lerp_u16_by_ratio(a, b, total, part)
constexpr uint32_t kMatchPlayerRating = 0x0C0F7D46;       // match_player_rating(player) -> -3..8
constexpr uint32_t kTurnLimits = 0x0C0F7E9A;              // player_turn_limits(player, anim, low out, high out)
constexpr uint32_t kClampTurn = 0x0C0F8110;               // player_clamp_turn(player, angle, low, high) -> angle

// The kick record (first argument).
constexpr uint32_t kKickAimX = 32, kKickAimZ = 36;  // floats: the point the kick aims at
constexpr uint32_t kKickHeading = 40;               // word: the heading of the kick (a 16-bit angle)
constexpr uint32_t kKickSpeed = 52;                 // float
constexpr uint32_t kKickPower = 68;                 // float: the weight of the kick (blend ratio, aim spread)
constexpr uint32_t kKickTargetKind = 88;            // u8: 1..3 aim at the goal
constexpr uint32_t kKickWord92 = 92;                // word: when 0, actions 50 and 54 take the control heading

// The player record (second argument).
constexpr uint32_t kPlayerTeam = 14;        // s8: index of the team in the context
constexpr uint32_t kPlayerFlags = 24;       // word: bit 1 plays the action mirrored
constexpr uint32_t kPlayerAnimation = 68;   // s16: index of the action descriptor
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;  // floats: position on the pitch
constexpr uint32_t kPlayerAi = 3328;        // word: the AI record

// The AI record.
constexpr uint32_t kAiReference = 244;      // s16: a heading the goal heading is measured against
constexpr uint32_t kAiReach = 252;          // float: a distance, compared with 30, 25 and 5
constexpr uint32_t kAiGoalHeading = 640;    // word / s16: the heading the shot prefers
constexpr uint32_t kAiBaseHeading = 660;    // s16: the heading the action's turn is added to

// The action descriptor (context object array, indexed by the player's animation).
constexpr uint32_t kDescCode = 0;           // word
constexpr uint32_t kDescClass = 17;         // u8: kind of action (27/28 shots, 50/54, 61/62 limited turns)
constexpr uint32_t kDescKind = 100;         // word
constexpr uint32_t kDescPitch = 132;        // word
constexpr uint32_t kDescTurn = 136;         // word: signed turn of the action

// Other records.
constexpr uint32_t kCtxMode = 28;           // word: a record whose byte +176 is a mode
constexpr uint32_t kWorldBall = 14488;      // word: the ball record
constexpr uint32_t kBallX = 8, kBallZ = 16;   // floats
constexpr uint32_t kControlHeading = 60;    // u16
constexpr uint32_t kModeByte = 176;         // u8: 8 leaves the aim point alone
constexpr uint32_t kTeamUpperLimit = 80, kTeamLowerLimit = 84;  // words: headings the kick is cut back to
constexpr uint32_t kTeamForward = 88;       // word: the team's forward heading

// Action classes (descriptor +17).
constexpr uint32_t kClassShotA = 27, kClassShotB = 28, kClassTurnA = 50, kClassTurnB = 54;
constexpr uint32_t kClassLimitedA = 61, kClassLimitedB = 62;
constexpr uint32_t kTurnableKind = 2;
constexpr uint32_t kModeNoSpread = 8;

// Angles (65536 = full turn).
constexpr int32_t kQuarterTurn = 16384;
constexpr int32_t kMinusQuarter = -16383, kMinusEighth = -8191;
constexpr int32_t kDeg10 = 1820, kDeg15 = 2730;
constexpr int32_t kTurn32th = 2047, kTurn16th = 4095, kTurn3_32 = 6143, kTurn8th = 8191;  // one less than the fraction
constexpr int32_t kWideGoalTurn = 24575, kGoalTurn = 16383;
constexpr uint32_t kOutsidePostMargin = static_cast<uint32_t>(-546);
constexpr uint32_t kPostMargin = 1820;

// Floats (exact bits of the game's constants).
constexpr float kWideX = 0x1.208f5cp+5f;            // 36.07 (0x421047AE)
constexpr float kNearPower = 28.0f;
constexpr float kSpreadNarrow = 4.0f, kSpreadWide = 6.0f;
constexpr float kSpreadScale = 0x1.d3458cp-4f;      // 0.11408 (0x3DE9A2C6)
constexpr float kPowerDivisor = 32.0f;
constexpr float kWideTurnSlowdown = 0x1.b33332p-1f;  // 0.85 (0x3F599999)
constexpr float kTurnSlowdown = 0x1.e66666p-1f;     // 0.95 (0x3F733333)
constexpr float kShotReach = 30.0f, kTurnReach = 25.0f, kCloseReach = 5.0f;
constexpr float kHalfGoalWidth = 0x1.d47aep+1f;     // 3.66 (0x406A3D70)
constexpr float kPowerOffset = -16.0f, kPowerToAngle = 4096.0f, kAngleBase = 8192.0f;
constexpr float kTurnBlend = 100.0f;
constexpr float kFarX = 0x1.787aep+5f;              // 47.06 (0x423C3D70)
constexpr float kFarZ = 0x1.723d7p+2f;              // 5.785 (0x40B91EB8)
constexpr float kRatingToAngle = 0x1.6c16cp+7f;     // 182.04443 = 65536 / 360 (0x43360B60)
constexpr float kGoalAreaX = 0x1.a19998p+5f;        // 52.2 (0x4250CCCC)

// Frame of the original (r8..r13, fr15, pr and 28 bytes of locals).
constexpr uint32_t kFrameBytes = 60;
constexpr uint32_t kLocalPostHeading = 0;    // out word of the first goal-post check (later the team heading)
constexpr uint32_t kLocalAim = 4;            // the ball record, then the aim heading, then the class byte
constexpr uint32_t kLocalRatedHeading = 8;   // out word of the rated goal-post check
constexpr uint32_t kLocalLow = 12, kLocalHigh = 16;  // turn limits of a limited action
constexpr uint32_t kLocalGoalCheck = 20;     // out word of the goal-heading check
constexpr uint32_t kLocalWorld = 24;

bool targets_goal(uint32_t kick) {
    const uint32_t kind = load<uint8_t>(kick + kKickTargetKind);
    return kind == 1 || kind == 2 || kind == 3;
}

uint32_t abs16(int32_t value) { return static_cast<uint16_t>(value < 0 ? -value : value); }

uint32_t within_goal_posts(uint32_t player, uint32_t heading, uint32_t out, uint32_t margin) {
    return call_game<uint32_t>(kHeadingWithinGoalPosts, player, heading, out, margin);
}

uint32_t lerp_heading(uint32_t from, uint32_t to, float total, float part) {
    return call_game<uint32_t>(kLerpByRatio, static_cast<int32_t>(from), static_cast<int32_t>(to), total, part);
}

// Cuts the kick heading's offset from `base` to the turn [-low, high] of the action (player_clamp_turn takes the
// mirror flag as a stack word) and stores base + the clamped offset.
void clamp_kick_heading(uint32_t kick, uint32_t player, uint32_t base, uint32_t mirrored, int32_t low, int32_t high) {
    const uint32_t offset = static_cast<uint32_t>(static_cast<int16_t>(load<uint32_t>(kick + kKickHeading) - base));
    int32_t clamped;
    {
        PushedWords side{mirrored};
        clamped = call_game<int32_t>(kClampTurn, player, offset, low, high);
    }
    store<uint32_t>(kick + kKickHeading, base + static_cast<uint32_t>(clamped));
}

// Shots (classes 27/28) at the goal: slows the kick for a wide turn, clamps it, then, near enough, aims between the
// posts - straight at the preferred heading when the player is in front of the goal and close, else a blend.
void aim_shot(const GuestFrame& frame, uint32_t kick, uint32_t player, uint32_t desc, uint32_t ai, uint32_t base,
              uint32_t mirrored) {
    const int32_t goalTurn =
        static_cast<int16_t>(load<int16_t>(ai + kAiGoalHeading) - load<int16_t>(ai + kAiReference));
    const uint32_t code = load<uint32_t>(desc + kDescCode);
    const int32_t turn = static_cast<int32_t>(load<uint32_t>(desc + kDescTurn));
    int32_t low, high;
    if (code == 167 || code == 168 || code == 169 || code == 170) {
        low = 0;
        high = (turn <= kMinusEighth && turn > kMinusQuarter) ? kTurn32th : 0;
    } else if (turn > kMinusQuarter) {
        low = kTurn16th;
        high = kTurn3_32;
    } else {
        low = 0;
        high = kTurn16th;
    }
    if (static_cast<int32_t>(abs16(goalTurn)) > kWideGoalTurn) {
        store<float>(kick + kKickSpeed, load<float>(kick + kKickSpeed) * kWideTurnSlowdown);
    } else if (static_cast<int32_t>(abs16(goalTurn)) > kGoalTurn) {
        store<float>(kick + kKickSpeed, load<float>(kick + kKickSpeed) * kTurnSlowdown);
    }
    clamp_kick_heading(kick, player, base, mirrored, low, high);

    if (!(kShotReach > load<float>(ai + kAiReach))) return;
    if (within_goal_posts(player, load<uint32_t>(kick + kKickHeading), frame[kLocalPostHeading], 0) != 0) return;
    const uint32_t goalHeading = load<uint32_t>(ai + kAiGoalHeading);
    if (within_goal_posts(player, goalHeading, frame[kLocalGoalCheck], kPostMargin) == 1) {
        if (kHalfGoalWidth > std::fabs(load<float>(player + kPlayerZ)) && kCloseReach > load<float>(ai + kAiReach)) {
            store<uint32_t>(kick + kKickHeading, load<uint32_t>(ai + kAiGoalHeading));
            return;
        }
        const uint32_t blended = lerp_heading(load<uint32_t>(ai + kAiGoalHeading),
                                              load<uint32_t>(frame[kLocalPostHeading]), kPowerDivisor,
                                              load<float>(kick + kKickPower));
        store<uint32_t>(kick + kKickHeading, blended);
        return;
    }
    // The preferred heading is outside the posts: blend from the aim towards the reference heading only when the
    // two differ by less than an angle that shrinks with the kick's power.
    const float power = load<float>(kick + kKickPower);
    const int32_t limit =
        static_cast<int32_t>(op_ftrc(kAngleBase + -((power + kPowerOffset) * kPowerToAngle / kPowerDivisor)));
    const int32_t spread =
        static_cast<int16_t>(load<int16_t>(ai + kAiReference) - load<int16_t>(ai + kAiGoalHeading));
    if (static_cast<int32_t>(abs16(spread)) >= limit) return;
    const uint32_t blended = lerp_heading(load<uint32_t>(frame[kLocalAim]), load<uint32_t>(ai + kAiReference),
                                          kPowerDivisor, load<float>(kick + kKickPower));
    store<uint32_t>(kick + kKickHeading, blended);
}

// Classes 50/54 (and shots not aimed at the goal): with no kick word +92, 50 and 54 take the control record's
// heading; otherwise the turn is clamped, 54 is kept just outside the posts and the others, near enough, blend
// towards the preferred heading when both it and the kick point outside the posts.
void aim_turn(const GuestFrame& frame, ContextPointer context, uint32_t kick, uint32_t player, uint32_t desc,
              uint32_t ai, uint32_t base, uint32_t mirrored) {
    store<int8_t>(frame[kLocalAim], load<int8_t>(desc + kDescClass));
    if (load<uint32_t>(kick + kKickWord92) == 0) {
        const uint32_t saved = load<uint8_t>(frame[kLocalAim]);
        if (saved == kClassTurnA || saved == kClassTurnB) {
            const uint32_t control = context_word(context, kCtxControlRecord);
            store<uint32_t>(kick + kKickHeading, load<uint16_t>(control + kControlHeading));
            return;
        }
    }
    const uint32_t actionClass = load<uint8_t>(desc + kDescClass);
    int32_t high;
    if (actionClass == kClassTurnA) {
        high = kTurn16th;
    } else if (actionClass == kClassTurnB) {
        high = kTurn8th;
    } else {
        high = targets_goal(kick) ? kDeg15 : kDeg10;
    }
    clamp_kick_heading(kick, player, base, mirrored, kTurn8th, high);

    const uint32_t saved = load<uint8_t>(frame[kLocalAim]);
    if (saved == kClassTurnA || saved == kClassTurnB) {
        if (load<uint8_t>(desc + kDescClass) != kClassTurnB) return;
        const uint32_t heading = load<uint32_t>(kick + kKickHeading);
        if (within_goal_posts(player, heading, frame[kLocalPostHeading], kOutsidePostMargin) != 0) return;
        store<uint32_t>(kick + kKickHeading, load<uint32_t>(frame[kLocalPostHeading]));
        return;
    }
    if (!(kTurnReach > load<float>(ai + kAiReach))) return;
    if (within_goal_posts(player, load<uint32_t>(kick + kKickHeading), frame[kLocalPostHeading], 0) != 0) return;
    if (within_goal_posts(player, load<uint32_t>(ai + kAiGoalHeading), frame[kLocalGoalCheck], kPostMargin) != 1) {
        return;
    }
    const uint32_t blended = lerp_heading(load<uint32_t>(ai + kAiGoalHeading),
                                          load<uint32_t>(frame[kLocalPostHeading]), kTurnBlend,
                                          load<float>(kick + kKickPower));
    store<uint32_t>(kick + kKickHeading, blended);
}

// Classes 61/62: the turn limits come from the animation (variant 1); far up the pitch and wide, or for a turnable
// action pitched down by a quarter turn or more, that is all. Otherwise the kick is kept outside the posts by a
// margin of the player's rating in degrees.
void aim_limited(const GuestFrame& frame, uint32_t kick, uint32_t player, uint32_t desc, uint32_t base,
                 uint32_t mirrored) {
    {
        PushedWords limitArguments{1, mirrored};   // the variant, then the side at @(0,r15)
        call_game<void>(kTurnLimits, player, desc, frame[kLocalLow], frame[kLocalHigh]);
        // The words stay pushed while the turn is clamped.
        clamp_kick_heading(kick, player, base, mirrored, static_cast<int32_t>(load<uint32_t>(frame[kLocalLow])),
                           static_cast<int32_t>(load<uint32_t>(frame[kLocalHigh])));
    }
    if (load<uint32_t>(desc + kDescKind) == kTurnableKind && load<uint32_t>(desc + kDescPitch) != 0) {
        if (!(static_cast<int32_t>(load<uint32_t>(desc + kDescTurn)) > kMinusQuarter)) return;
        if (std::fabs(load<float>(player + kPlayerX)) > kFarX && std::fabs(load<float>(player + kPlayerZ)) > kFarZ) {
            return;
        }
    }
    const int32_t rating = static_cast<int16_t>(call_game<int32_t>(kMatchPlayerRating, player));
    const uint32_t heading = load<uint32_t>(kick + kKickHeading);
    const uint32_t margin = op_ftrc(static_cast<float>(rating) * kRatingToAngle);
    if (within_goal_posts(player, heading, frame[kLocalRatedHeading], margin) == 0) {
        store<uint32_t>(kick + kKickHeading, load<uint32_t>(frame[kLocalRatedHeading]));
    }
}

uint32_t player_team(ContextPointer context, uint32_t player) {
    return MatchContext(context).team(load<int8_t>(player + kPlayerTeam));
}

}  // namespace

// player_kick_aim_heading @0C0F77C0: sets the kick record's heading for the player's current action.
// 1. Unless the target kind is above 3, the action is of class 61/62 or the mode byte is 8, the aim point's z is
//    pushed away from the centre line by an amount proportional to the kick's power (more when the player is wide
//    and the power at least 28).
// 2. The heading is the direction from the ball to the aim point; depending on the action class it is then clamped
//    to the action's turn around the player's base heading (descriptor turn, negated when mirrored, plus the AI
//    record's base heading) and steered relative to the goal (see aim_shot / aim_turn / aim_limited).
// 3. Close to the goal line and between the posts' z, the kick takes the AI's preferred heading; finally a kick more
//    than a quarter turn off the team's forward heading is cut back to one of the team's two limit headings.
void kick_aim_heading(uint32_t kick, uint32_t player, ContextPointer context) {
    GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t desc =
        load<uint32_t>(ctx.object_array() + 4 * static_cast<uint32_t>(load<int16_t>(player + kPlayerAnimation)));
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t mirrored = (load<uint32_t>(player + kPlayerFlags) >> 1) & 1;
    const uint32_t actionClass = load<uint8_t>(desc + kDescClass);
    const uint32_t descTurn = load<uint32_t>(desc + kDescTurn);
    const uint32_t turn = mirrored != 0 ? 0u - descTurn : descTurn;
    const uint32_t base = static_cast<uint16_t>(turn + static_cast<uint32_t>(load<int16_t>(ai + kAiBaseHeading)));

    if (load<uint8_t>(kick + kKickTargetKind) <= 3 && actionClass != kClassLimitedA && actionClass != kClassLimitedB &&
        load<uint8_t>(context_word(context, kCtxMode) + kModeByte) != kModeNoSpread) {
        float spread = kSpreadNarrow;
        if (std::fabs(load<float>(player + kPlayerX)) > kWideX && !(kNearPower > load<float>(kick + kKickPower))) {
            spread = kSpreadWide;
        }
        const float offset = spread * load<float>(kick + kKickPower) * kSpreadScale / kPowerDivisor;
        const float z = load<float>(kick + kKickAimZ);
        store<float>(kick + kKickAimZ, 0.0f > z ? z - offset : z + offset);
    }

    const uint32_t world = ctx.world();
    store<uint32_t>(frame[kLocalWorld], world);
    const uint32_t ball = load<uint32_t>(world + kWorldBall);
    store<uint32_t>(frame[kLocalAim], ball);
    const float dz = load<float>(kick + kKickAimZ) - load<float>(ball + kBallZ);
    const float dx = load<float>(kick + kKickAimX) - load<float>(ball + kBallX);
    const uint32_t aim = static_cast<uint16_t>(context_angle(context, dx, dz));
    store<uint32_t>(kick + kKickHeading, aim);
    store<uint32_t>(frame[kLocalAim], aim);

    switch (load<uint8_t>(desc + kDescClass)) {
    case kClassShotA:
    case kClassShotB:
        if (targets_goal(kick)) {
            aim_shot(frame, kick, player, desc, ai, base, mirrored);
        } else {
            aim_turn(frame, context, kick, player, desc, ai, base, mirrored);
        }
        break;
    case kClassTurnA:
    case kClassTurnB:
        aim_turn(frame, context, kick, player, desc, ai, base, mirrored);
        break;
    case kClassLimitedA:
    case kClassLimitedB:
        aim_limited(frame, kick, player, desc, base, mirrored);
        break;
    default:
        break;
    }

    if (!(kGoalAreaX > std::fabs(load<float>(player + kPlayerX))) &&
        !(std::fabs(load<float>(player + kPlayerZ)) > kHalfGoalWidth)) {
        store<uint32_t>(kick + kKickHeading, load<uint32_t>(ai + kAiGoalHeading));
    }

    const uint32_t forward = load<uint32_t>(player_team(context, player) + kTeamForward);
    store<uint32_t>(frame[kLocalPostHeading], forward);
    const int32_t offset = static_cast<int16_t>(load<uint32_t>(kick + kKickHeading) - forward);
    const int32_t goalOffset =
        static_cast<int16_t>(static_cast<uint32_t>(load<int16_t>(ai + kAiGoalHeading)) - forward);
    if (static_cast<int32_t>(abs16(offset)) > kQuarterTurn) {
        const uint32_t limit = goalOffset >= 0 ? kTeamUpperLimit : kTeamLowerLimit;
        store<uint32_t>(kick + kKickHeading, load<uint32_t>(player_team(context, player) + limit));
    }
}


namespace {

constexpr uint32_t kRandFloatAbs = 0x0C10AA1C;   // rand_float_abs() -> 0..1

// More of the kick record.
constexpr uint32_t kKickPitch = 44;            // word: the kick's pitch (a signed 16-bit angle)
constexpr uint32_t kKickDirection = 48;        // word: a heading compared with the team's forward heading
constexpr uint32_t kKickCurve = 60;            // float: sideways curve of the ball (sign opposite to the turn)
constexpr uint32_t kKickAlternatePower = 72;   // float: the power used when the third argument is non-zero
constexpr uint32_t kKickCurveSide = 89;        // u8: 0 straight, 1 or 2 the side the kick curves to

// More of the player, AI, team and world records.
constexpr uint32_t kPlayerId = 12;             // s8
constexpr uint32_t kAiHeading52 = 52;          // word: a heading of the AI record
constexpr uint32_t kWorldBallOwner = 14504;    // word: id of the player owning the ball
constexpr uint32_t kClockPhase = 16;           // s16 of the context's +0x34 record: curves only while it is 2
constexpr int32_t kCurvePhase = 2;

// Target kinds (kick +88).
constexpr uint32_t kKindCross = 10;

// The flight rows: six floats each (curve and speed gain, pitch scale; once for a kick turned towards the target
// side, once for the other), one set for kind 10 at +24, one for the other kinds.
constexpr uint32_t kFlightRows = 0x0C16E7B0;
constexpr uint32_t kFlightRowsCross = 24;
constexpr uint32_t kRowOutward = 12;           // second row of a set
constexpr uint32_t kRowCurve = 0, kRowSpeed = 4, kRowPitch = 8;

constexpr int32_t kCurveTurn = 5461;           // 30 degrees
constexpr int32_t kAnimationNoAdjust = 159;    // animation id that keeps a weak kick unchanged
constexpr int32_t kTenthsOffset = 10;
constexpr int32_t kInwardLimit = 2730, kOutwardLimit = 3640;  // 15 and 20 degrees
constexpr uint32_t kCurveHeadingStep = 910;    // 5 degrees
constexpr uint32_t kCurveHeadingStepBack = 64626;  // -5 degrees as a 16-bit angle

constexpr float kWeakPower = 32.0f;
constexpr float kPowerNeutral = 70.0f, kPowerRange = 30.0f, kStrongPower = 90.0f;
constexpr float kPowerJitter = 30.0f, kPowerJitterHalf = 15.0f;
constexpr float kRatioToTenths = 10.0f;
constexpr float kInwardDivisor = 3640.0f, kOutwardDivisor = 4551.0f;
constexpr float kInwardCrossTurn = 364.0f, kOutwardCrossTurn = 910.0f;
constexpr float kCurveFullPower = 100.0f, kCurveScale = 8.0f, kCurveDivisor = 68.0f;
constexpr float kDegreesToAngle = 0x1.6c16cp+7f;   // 182.04443 = 65536 / 360 (0x43360B60)

uint32_t is_mirrored(uint32_t player) { return (load<uint32_t>(player + kPlayerFlags) >> 1) & 1; }

// The heading step and curve of the chosen curve side: side 1 turns the kick 5 degrees one way and curves it back.
void apply_curve_side(uint32_t kick) {
    if (load<uint8_t>(kick + kKickCurveSide) == 1) {
        store<uint32_t>(kick + kKickHeading,
                        static_cast<uint16_t>(load<uint32_t>(kick + kKickHeading) + kCurveHeadingStep));
        const float curve = -((kCurveFullPower - load<float>(kick + kKickPower)) * kCurveScale) / kCurveDivisor;
        store<float>(kick + kKickCurve, curve);
    }
    if (load<uint8_t>(kick + kKickCurveSide) == 2) {
        store<uint32_t>(kick + kKickHeading,
                        static_cast<uint16_t>(load<uint32_t>(kick + kKickHeading) + kCurveHeadingStepBack));
        const float curve = ((kCurveFullPower - load<float>(kick + kKickPower)) * kCurveScale) / kCurveDivisor;
        store<float>(kick + kKickCurve, curve);
    }
}

// Kicks at a team-mate or into space (target kinds 4, 5, 6 and 10): the power, jittered when very strong, sets how
// far the kick's heading may stay off the player's base heading; the difference adds curve and speed and changes
// the pitch (kind 10: the heading) through the flight rows.
void adjust_flight(uint32_t kick, uint32_t player, uint32_t alternatePower) {
    GuestFrame frame(36);   // r10..r13, fr12..fr15 and pr
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t baseHeading = load<uint32_t>(ai + kAiBaseHeading);
    if (kWeakPower > load<float>(kick + kKickPower) && load<int16_t>(player + kPlayerAnimation) == kAnimationNoAdjust) {
        return;
    }
    const bool alternate = (alternatePower & 0xFF) != 0;
    float power = load<float>(kick + (alternate ? kKickAlternatePower : kKickPower));
    float ratio = (power - kPowerNeutral) / kPowerRange;
    if (!(kStrongPower > power) && !alternate) {
        const float random = call_game<float>(kRandFloatAbs);
        power = power + (random * kPowerJitter - kPowerJitterHalf);
        ratio = (power - kPowerNeutral) / kPowerRange;
    }

    const uint32_t kind = load<uint8_t>(kick + kKickTargetKind);
    const bool mirrored = is_mirrored(player) != 0;
    const int32_t tenths = kind == kKindCross ? 10 : static_cast<int32_t>(op_ftrc(ratio * kRatioToTenths));
    const int32_t shortTenths = static_cast<int16_t>(tenths);
    const int32_t degrees = mirrored ? shortTenths + kTenthsOffset : -kTenthsOffset - shortTenths;
    const uint32_t wanted = op_ftrc(static_cast<float>(degrees) * kDegreesToAngle) + baseHeading;
    const int32_t offset = static_cast<int16_t>(load<uint32_t>(kick + kKickHeading) - wanted);
    // The sign that decides the row: flipped for a mirrored player, and the other way round for kind 10.
    const bool flip = kind == kKindCross ? !mirrored : mirrored;
    const int32_t sideOffset = flip ? -offset : offset;
    const uint32_t rows = kFlightRows + (kind == kKindCross ? kFlightRowsCross : 0);

    if (0.0f > ratio && kind != kKindCross && !alternate) {
        if (sideOffset >= 0) return;
        apply_curve_side(kick);
        return;
    }
    const bool inward = sideOffset > 0;
    const int32_t limit = inward ? kInwardLimit : kOutwardLimit;
    const int32_t clamped = offset < -limit ? -limit : (offset > limit ? limit : offset);
    const uint32_t row = rows + (inward ? 0 : kRowOutward);
    const float share = static_cast<float>(clamped) / (inward ? kInwardDivisor : kOutwardDivisor) * ratio;
    store<float>(kick + kKickCurve, load<float>(row + kRowCurve) * share + load<float>(kick + kKickCurve));
    store<float>(kick + kKickSpeed, load<float>(row + kRowSpeed) * std::fabs(share) + load<float>(kick + kKickSpeed));
    if (kind == kKindCross) {
        const float turn = -(share * (inward ? kInwardCrossTurn : kOutwardCrossTurn));
        const uint32_t heading = op_ftrc(turn) + load<uint32_t>(kick + kKickHeading);
        store<uint32_t>(kick + kKickHeading, static_cast<uint16_t>(heading));
        return;
    }
    const float pitchDegrees = std::fabs(share) * load<float>(row + kRowPitch);
    const uint32_t pitch = op_ftrc(pitchDegrees * kDegreesToAngle) + load<uint32_t>(kick + kKickPitch);
    store<uint32_t>(kick + kKickPitch, static_cast<uint32_t>(static_cast<int16_t>(pitch)));
    // Only the outward row goes on to the curve side (the original returns straight after the inward one).
    if (!inward) apply_curve_side(kick);
}

struct ShotCurve {
    uint32_t turn;   // 16-bit angle added (side 1) or taken off (side 2)
    float curve;     // stored negated for side 1
};

// The curve of a shot by animation code; false for codes that do not curve.
bool shot_curve(uint32_t code, ShotCurve& out) {
    switch (code) {
    case 160: case 161: case 162: out = {910, 18.75f}; return true;
    case 163: out = {910, 22.5f}; return true;
    case 165: out = {1092, 11.25f}; return true;
    case 164: out = {1092, 22.5f}; return true;
    case 166: out = {910, 7.5f}; return true;
    case 871: out = {1274, 22.5f}; return true;
    case 872: out = {728, 3.75f}; return true;
    case 167: case 168: out = {182, 15.0f}; return true;
    case 169: case 170: out = {546, 15.0f}; return true;
    default: return false;
    }
}

// Shots (target kinds 1..3): a curving shot animation turns the kick by its angle and curves it back - side 1 only
// for a player that is not mirrored, side 2 only for a mirrored one.
void curve_shot(ContextPointer context, uint32_t kick, uint32_t player) {
    const uint32_t desc = load<uint32_t>(MatchContext(context).object_array() +
                                         4 * static_cast<uint32_t>(load<int16_t>(player + kPlayerAnimation)));
    const uint32_t mirrored = is_mirrored(player);
    ShotCurve curve;
    if (!shot_curve(load<uint32_t>(desc + kDescCode), curve)) return;
    if (load<uint8_t>(kick + kKickCurveSide) == 1 && mirrored == 0) {
        store<uint32_t>(kick + kKickHeading, static_cast<uint16_t>(load<uint32_t>(kick + kKickHeading) + curve.turn));
        store<float>(kick + kKickCurve, -curve.curve);
    }
    if (load<uint8_t>(kick + kKickCurveSide) == 2 && mirrored == 1) {
        store<uint32_t>(kick + kKickHeading, static_cast<uint16_t>(load<uint32_t>(kick + kKickHeading) - curve.turn));
        store<float>(kick + kKickCurve, curve.curve);
    }
}

}  // namespace

// player_kick_adjust_flight @0C0F86FC: shapes the flight of the kick the player is making. First it chooses the curve
// side (+89): 0, unless the context's phase is 2, the kick's direction is more than 30 degrees off the team's
// forward heading and the player owns the ball - then 2 or 1 when the AI heading +52 is at least 30 degrees to one
// side or the other of that direction. Kicks of kinds 4/5/6/10 then go through adjust_flight, shots (kinds 1..3)
// through curve_shot; other kinds keep only the side. The third argument selects the alternate power (+72) and
// turns off the jitter of very strong kicks and the shortcut for a power below 70 (which otherwise skips the rows).
void kick_adjust_flight(uint32_t kick, uint32_t player, uint32_t alternatePower, ContextPointer context) {
    {
        GuestFrame frame(8);   // r13 and the AI record
        const uint32_t ai = load<uint32_t>(player + kPlayerAi);
        store<uint32_t>(frame[0], ai);
        const uint32_t team = player_team(context, player);
        const uint32_t teamForward = static_cast<uint32_t>(load<int16_t>(team + kTeamForward));
        const int32_t offForward = static_cast<int16_t>(load<uint32_t>(kick + kKickDirection) - teamForward);
        store<uint8_t>(kick + kKickCurveSide, 0);
        const int32_t aiSide = static_cast<int16_t>(load<uint32_t>(ai + kAiHeading52) -
                                                    load<uint32_t>(kick + kKickDirection));
        const MatchContext ctx(context);
        if (load<int16_t>(context_word(context, kCtxClock) + kClockPhase) == kCurvePhase &&
            static_cast<int32_t>(abs16(offForward)) > kCurveTurn &&
            load<uint32_t>(ctx.world() + kWorldBallOwner) ==
                static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerId)))) {
            if (aiSide >= kCurveTurn) store<uint8_t>(kick + kKickCurveSide, 2);
            if (!(aiSide > -kCurveTurn)) store<uint8_t>(kick + kKickCurveSide, 1);
        }
    }
    switch (load<uint8_t>(kick + kKickTargetKind)) {
    case 4: case 5: case 6: case kKindCross:
        adjust_flight(kick, player, alternatePower);
        break;
    case 1: case 2: case 3:
        curve_shot(context, kick, player);
        break;
    default:
        break;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F77C0, player_kick_aim_heading, game::player::kick_aim_heading)
VS2_GAME_FUNCTION(0x0C0F86FC, player_kick_adjust_flight, game::player::kick_adjust_flight)
