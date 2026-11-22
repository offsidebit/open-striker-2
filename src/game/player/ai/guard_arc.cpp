// The point an AI actor guards for its reference point (+128 x, +136 z): by its constants a goalkeeper's position
// on an arc in front of his goal. The reference x is first clamped to +-52. A line is drawn from the reference
// point through the middle between it and a point derived from the near post (x = side * 52.375, z = +-3.785 by
// the reference's z sign) turned toward the reference; where that line meets the arc (radius from sub_0c0a3120,
// centre offset side * 54.879) is the answer - the root nearer to x = 0 - or the goal-line point when it misses.
// The result is cached (+172/+176 the reference it was computed for, +180/+184 the point). The context (r14) is the
// match context. The formula is mirrored operation by operation; its geometric reading is a guess.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kArcRadius = 0x0C0A3120;   // ai_scaled_reach_distance(actor, reference x) -> radius (float)

constexpr uint32_t kContextAngle = 0;         // word: the angle function, (dx, dz) -> binary angle
constexpr uint32_t kContextControls = 76;     // control record per side; float +76 is the side's sign
constexpr uint32_t kControlSign = 76;

constexpr uint32_t kActorPlayer = 0;
constexpr uint32_t kActorX = 128, kActorZ = 136;               // floats: the reference point
constexpr uint32_t kActorCachedX = 172, kActorCachedZ = 176;   // floats: reference of the cached result
constexpr uint32_t kActorPointX = 180, kActorPointZ = 184;     // floats: the cached result
constexpr uint32_t kPlayerSide = 14;          // s8

constexpr float kClampX = 52.0f;
constexpr float kCacheTolerance = 0.5f;
constexpr float kLineX = 52.375f;
constexpr float kArcCentre = 0x1.B7083p+5f;   // 54.8789978 (0x425B8418)
constexpr float kPostZ = 0x1.E47AE0p+1f;      // 3.78499985 (0x40723D70)
constexpr float kMinSquare = 0x1.AD7F28p-24f; // 9.99999941e-08 (0x33D6BF94)

float root_or_zero(float square) { return kMinSquare > square ? 0.0f : std::sqrt(square); }

}  // namespace

// ai_guard_arc_point @0C0A2ED6: writes the guarded point to *outX, *outZ.
void ai_guard_arc_point(uint32_t actor, uint32_t outX, uint32_t outZ, ContextPointer context) {
    const uint32_t ctx = context.address;
    // Three saved registers, four saved floats, the return address and 20 bytes of locals: the distance (+0), the
    // turned offset (+4, +8), its angle (+12) and the post offset (+16).
    GuestFrame frame(52);
    const uint32_t distanceSlot = frame[0], offsetX = frame[4], offsetZ = frame[8], angleSlot = frame[12];
    const uint32_t postSlot = frame[16];

    const uint32_t player = load<uint32_t>(actor + kActorPlayer);
    const int32_t side = load<int8_t>(player + kPlayerSide);
    const uint32_t control = load<uint32_t>(ctx + kContextControls + 4 * static_cast<uint32_t>(side));
    if (load<float>(actor + kActorX) > kClampX) {
        store<float>(actor + kActorX, kClampX);
    } else if (-kClampX > load<float>(actor + kActorX)) {
        store<float>(actor + kActorX, -kClampX);
    }

    const float half = kCacheTolerance;
    if (half > std::fabs(load<float>(actor + kActorCachedX) - load<float>(actor + kActorX)) &&
        half > std::fabs(load<float>(actor + kActorCachedZ) - load<float>(actor + kActorZ))) {
        store<float>(outX, load<float>(actor + kActorPointX));
        store<float>(outZ, load<float>(actor + kActorPointZ));
        return;
    }
    store<float>(actor + kActorCachedX, load<float>(actor + kActorX));
    store<float>(actor + kActorCachedZ, load<float>(actor + kActorZ));

    const float sign = load<float>(control + kControlSign);
    const float lineX = sign * kLineX;
    const float centre = sign * kArcCentre;
    const float z = load<float>(actor + kActorZ);
    const float post = z > 0.0f ? kPostZ : -kPostZ;
    const float postOffset = -(post * 1.0f);
    const float fromPostZ = z - postOffset;
    store<float>(postSlot, postOffset);
    const float fromLineX = load<float>(actor + kActorX) - lineX;
    const float zz = fromLineX * fromLineX;
    const float distance = root_or_zero(fromPostZ * fromPostZ + zz);
    store<float>(distanceSlot, distance);

    const float dz = post - load<float>(actor + kActorZ);
    const float dx = lineX - load<float>(actor + kActorX);
    const int16_t angle = static_cast<int16_t>(context_angle(ctx, dx, dz));
    store<uint32_t>(angleSlot, static_cast<uint16_t>(angle));
    const math::SineCosine unit = math::fsca_sin_cos(static_cast<uint16_t>(angle));
    store<float>(offsetX, unit.sin);
    store<float>(offsetZ, unit.cos);
    store<float>(offsetX, load<float>(offsetX) * load<float>(distanceSlot));
    store<float>(offsetZ, load<float>(offsetZ) * load<float>(distanceSlot));

    const float midX = ((lineX + load<float>(actor + kActorX)) + load<float>(offsetX)) * half;
    const float midZ = ((load<float>(postSlot) + load<float>(actor + kActorZ)) + load<float>(offsetZ)) * half;
    const float radius = call_game<float>(kArcRadius, actor, load<float>(actor + kActorX));

    // The line z = slope * x + intercept through the reference point and the middle point (flat when they share x).
    float slope = 0.0f, intercept = 0.0f;
    if (!(load<float>(actor + kActorX) == midX)) {
        const float refZ = load<float>(actor + kActorZ);
        const float refX = load<float>(actor + kActorX);
        const float run = midX - refX;
        slope = (midZ - refZ) / run;
        intercept = (midX * refZ - refX * midZ) / run;
    }
    const float slopeIntercept = slope * intercept;
    const float quadratic = slope * slope + 1.0f;
    const float linear = slopeIntercept - centre;
    const float cc = centre * centre;
    const float rr = radius * radius;
    const float constant = (intercept * intercept + cc) - rr;
    const float discriminant = linear * linear - quadratic * constant;

    float x, resultZ;
    if (!(discriminant > 0.0f)) {
        x = lineX;
        resultZ = 0.0f;
    } else if (quadratic == 0.0f) {
        x = 0.0f;
        resultZ = intercept;
    } else {
        const float root = root_or_zero(discriminant);
        const float first = (root - linear) / quadratic;
        const float second = (-linear - root) / quadratic;
        x = std::fabs(first) > std::fabs(second) ? second : first;
        resultZ = x * slope + intercept;
    }
    store<float>(outX, x);
    store<float>(outZ, resultZ);
    store<float>(actor + kActorPointX, load<float>(outX));
    store<float>(actor + kActorPointZ, load<float>(outZ));
}

namespace {

constexpr uint32_t kPickTargetPoint = 0x0C0E447E;   // player_ai_pick_target_point(player)
constexpr uint32_t kGuardArcPoint = 0x0C0A2ED6;     // ai_guard_arc_point(actor, &x, &z), above
constexpr uint32_t kChaseHeading = 0x0C0A45D4;      // ai_chase_world_point(actor) -> passed on
constexpr uint32_t kSetTargetPos = 0x0C0C869C;      // player_set_target_pos(record, mode, heading, x, z)
constexpr uint32_t kSteerToPoint = 0x0C0A408E;      // ai_steer_to_point(actor, mode, heading, x, z)
constexpr uint32_t kSteerStep = 0x0C0A0EE4;         // ai_update_follow(actor) -> passed on

constexpr uint32_t kContextWorld = 4;               // word: world record, the ball record at +14488
constexpr uint32_t kContextFocus = 24;              // word: focus record (x +28, z +32)
constexpr uint32_t kContextPlayers = 196;           // player record per player index
constexpr uint32_t kWorldBall = 14488;
constexpr uint32_t kBallX = 8, kBallZ = 16;
constexpr uint32_t kFocusX = 28, kFocusZ = 32;
constexpr uint32_t kControlOpponent = 776;          // control: word, a player index

constexpr uint32_t kActorMovement = 4;
constexpr uint32_t kActorLatch = 14;                // byte
constexpr uint32_t kActorChase = 20;                // s8: with a far reference the chase step takes over
constexpr uint32_t kMoveTimer = 264;                // movement: word, set to 25
constexpr uint32_t kPlayerOtherSide = 15;           // s8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kAiPointX = 576, kAiPointZ = 580;

constexpr float kFieldHalfLength = 52.5f;
constexpr float kInsideMargin = 1.0f;
constexpr float kPointHalfWidth = 34.0f;
constexpr float kReferenceZLimit = 12.0f;
constexpr uint32_t kMoveTimerValue = 25, kSteerMode = 4;

uint32_t opponent_of(uint32_t ctx, uint32_t player, uint32_t sideField) {
    const int32_t side = load<int8_t>(player + sideField);
    const uint32_t control = load<uint32_t>(ctx + kContextControls + 4 * static_cast<uint32_t>(side));
    return load<uint32_t>(ctx + kContextPlayers + 4 * load<uint32_t>(control + kControlOpponent));
}

}  // namespace

// ai_guard_step @0C0A0C7C: sets the actor's reference point by `kind` and steers toward its guarded point.
//   kind 0: the ball (far = beyond x 52.5);   kind 1: the focus point, moving the movement record directly;
//   kind 3: the AI point of the opponent named by the own side's control;
//   other: the AI point of the opponent named by the other side's control, or failing that (point beyond the
//          player's |x| - 1 or |z| > 34) the own side's one, or failing that the first opponent's position (far);
//          z clamped to +-12.
// Kinds 0 and 1 set the movement timer to 25. With the chase flag (+20) and a far reference sub_0c0a45d4 takes over.
// The result is the original's r0: the chase step's or sub_0c0a0ee4's result, or 1 after a direct move.
int32_t ai_guard_step(uint32_t actor, uint32_t kind, ContextPointer context) {
    const uint32_t ctx = context.address;
    // Six saved registers, a saved float, the return address and 16 bytes of locals: the guarded point (+0, +4), an
    // AI record (+8) and the direct-move flag (+12).
    GuestFrame frame(48);
    const uint32_t guardX = frame[0], guardZ = frame[4], aiSlot = frame[8], directSlot = frame[12];
    const uint32_t movement = load<uint32_t>(actor + kActorMovement);
    const uint32_t player = load<uint32_t>(actor + kActorPlayer);
    store<uint32_t>(directSlot, 0);
    bool far = false;

    if (kind == 0 || kind == 1) {
        if (kind == 0) {
            // The ball record is looked up afresh for each coordinate, as the original does.
            const auto ball = [&]() { return load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldBall); };
            store<float>(actor + kActorX, load<float>(ball() + kBallX));
            store<float>(actor + kActorZ, load<float>(ball() + kBallZ));
            far = std::fabs(load<float>(actor + kActorX)) > kFieldHalfLength;
        } else {
            store<float>(actor + kActorX, load<float>(load<uint32_t>(ctx + kContextFocus) + kFocusX));
            store<float>(actor + kActorZ, load<float>(load<uint32_t>(ctx + kContextFocus) + kFocusZ));
            store<uint32_t>(directSlot, 1);
        }
        store<uint32_t>(movement + kMoveTimer, kMoveTimerValue);
    } else if (kind == 3) {
        const uint32_t opponent = opponent_of(ctx, player, kPlayerSide);
        const uint32_t ai = load<uint32_t>(opponent + kPlayerAi);
        call_game<void>(kPickTargetPoint, opponent);
        store<float>(actor + kActorX, load<float>(ai + kAiPointX));
        store<float>(actor + kActorZ, load<float>(ai + kAiPointZ));
    } else {
        // An AI point is usable unless it lies beyond the player's |x| - 1 or beyond |z| 34.
        const auto usable = [&](float x, float z) {
            const float limit = std::fabs(load<float>(player + kPlayerX)) + -kInsideMargin;
            if (std::fabs(x) > limit) return false;
            return !(std::fabs(z) > kPointHalfWidth);
        };
        const uint32_t first = opponent_of(ctx, player, kPlayerOtherSide);
        store<uint32_t>(aiSlot, load<uint32_t>(first + kPlayerAi));
        call_game<void>(kPickTargetPoint, first);
        float x = load<float>(load<uint32_t>(aiSlot) + kAiPointX);
        float z = load<float>(load<uint32_t>(aiSlot) + kAiPointZ);
        if (!usable(x, z)) {
            const uint32_t second = opponent_of(ctx, player, kPlayerSide);
            store<uint32_t>(aiSlot, load<uint32_t>(second + kPlayerAi));
            call_game<void>(kPickTargetPoint, second);
            x = load<float>(load<uint32_t>(aiSlot) + kAiPointX);
            z = load<float>(load<uint32_t>(aiSlot) + kAiPointZ);
            if (!usable(x, z)) {
                far = true;
                x = load<float>(first + kPlayerX);
                z = load<float>(first + kPlayerZ);
            }
        }
        store<float>(actor + kActorX, x);
        if (kReferenceZLimit > std::fabs(z))
            store<float>(actor + kActorZ, z);
        else
            store<float>(actor + kActorZ, 0.0f > z ? -kReferenceZLimit : kReferenceZLimit);
    }

    if (load<int8_t>(actor + kActorChase) != 0 && far) return call_game<int32_t>(kChaseHeading, actor);

    call_game<void>(kGuardArcPoint, actor, guardX, guardZ);
    const uint32_t angleFunction = load<uint32_t>(ctx + kContextAngle);
    const float dz = load<float>(actor + kActorZ) - load<float>(guardZ);
    const float dx = load<float>(actor + kActorX) - load<float>(guardX);
    const uint32_t heading = static_cast<uint16_t>(static_cast<int16_t>(call_game<int32_t>(angleFunction, dx, dz)));
    if (load<uint32_t>(directSlot) != 0) {
        store<uint32_t>(movement + kMoveTimer, kMoveTimerValue);
        call_game<void>(kSetTargetPos, movement, kSteerMode, heading, load<float>(guardX), load<float>(guardZ));
        store<uint8_t>(actor + kActorLatch, 1);
        return 1;
    }
    call_game<void>(kSteerToPoint, actor, kSteerMode, heading, load<float>(guardX), load<float>(guardZ));
    return call_game<int32_t>(kSteerStep, actor);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A2ED6, ai_guard_arc_point, game::player::ai_guard_arc_point)
VS2_GAME_FUNCTION(0x0C0A0C7C, ai_guard_step, game::player::ai_guard_step)
