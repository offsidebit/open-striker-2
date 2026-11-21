// An action step of a player against the match state's owner (+80, presumably the ball holder; called the holder
// below): it either hands over to the event action, walks to the AI point, or sets a target point around the holder
// - behind it when the holder faces away from the team's direction, else on the flank chosen by the team's distances.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/fields.h"
#include "player/zones/planar.h"

namespace vs2::game::player {
namespace {

// Game routines called through the game's calling convention.
constexpr uint32_t kCheckIdleFlag = 0x0C0E4B4E;     // player_check_idle_flag(ai) -> 1 when idle
constexpr uint32_t kCheckSlot = 0x0C0DBBBA;         // player_check_slot(player) -> action result
constexpr uint32_t kCheckMatchOwner = 0x0C0E4BD8;   // player_check_match_owner() -> non-zero in owner states
constexpr uint32_t kPolarOffset16 = 0x0C0E4EF8;     // math_polar_offset16(angle, &a, &b, baseA, baseB, radius)
constexpr uint32_t kOwnerActionSpecial = 0x0C0E4C42;  // player_owner_action_is_special(player) -> 1 / 0
constexpr uint32_t kProbeCell = 0x0C100360;         // player_probe_cell(team, slot, x, z) -> 4 on a hit
constexpr uint32_t kDistanceToPoint = 0x0C100308;   // player_distance_to_point(team, slot, x, z) -> float
constexpr uint32_t kPolarPointExtended = 0x0C0E4F38;  // player_polar_point_extended(player, angle, &x, &z, x, z, r)
constexpr uint32_t kEaseHeading = 0x0C0E3584;       // player_ease_heading_to_point(player, 0) -> heading
constexpr uint32_t kSetTargetPos = 0x0C0C869C;      // player_set_target_pos(ai, mode, heading, x, z)
constexpr uint32_t kMarkOnCycle = 0x0C0E3828;       // player_ai_mark_player_on_cycle(player, number, 90, 30)
constexpr uint32_t kKindFlagTest = 0x0C10A056;      // player_kind_flag_test(kind, flags)
constexpr uint32_t kOwnerValue = 0x0C0E45E4;        // player_owner_value(player) -> float
constexpr uint32_t kRunEventAction = 0x0C0DBDC4;    // player_run_event_action(player, number) -> action result
constexpr uint32_t kWalkToAiPoint = 0x0C0DBC1E;     // player_act_walk_to_ai_point(player) -> action result

// Player record.
constexpr uint32_t kPlayerNumber = 12;  // s8
constexpr uint32_t kPlayerTeam = 14;    // s8: index into MatchContext::team
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerAi = 0xD00;

// AI record (the player's and the holder's).
constexpr uint32_t kAiEvaluation = 122;  // s8: 1 sends the player to the event action
constexpr uint32_t kAiFacing = 124;      // word: 16-bit angle
constexpr uint32_t kAiKind = 176;        // s8, for player_kind_flag_test
constexpr uint32_t kAiFlags = 180;       // word
constexpr uint32_t kAiAimAngle = 244;    // word: 16-bit angle
constexpr uint32_t kAiReach = 248;       // float (the player's)
constexpr uint32_t kAiHolderReach = 252;  // float (the holder's)
constexpr uint32_t kAiPointX = 524, kAiPointZ = 528;  // floats (the holder's)

constexpr uint32_t kTeamDirectionAngle = 92;  // word: 16-bit angle of the team's direction
constexpr uint32_t kStateHolder = 80;         // word of the match state: player number
constexpr uint32_t kWorldFlag = 14680;        // s8

constexpr uint32_t kProbeSlot = 3;
constexpr int32_t kProbeHit = 4;
constexpr uint32_t kFlagsMarkable = 0x82, kKindFlags = 12;
constexpr int32_t kModeDirect = 0, kModeEased = 4;
constexpr int32_t kTargetSet = 7;                 // the action result after a target point was set
constexpr uint32_t kWideTurn = 20479;             // about 112.5 degrees
constexpr uint32_t kQuarterTurn = 16383, kMinusQuarterTurn = 49153;
constexpr uint32_t kMarkCycle = 90, kMarkPhase = 30;
constexpr float kEventReach = 2.5f;
constexpr float kFlankRadius = 0.75f;
constexpr float kBehindRadius = 0.5f;

// |a - b| of two 16-bit angles, as the 16-bit difference's magnitude.
uint32_t angle_gap(int32_t a, int32_t b) {
    const int16_t difference = static_cast<int16_t>(a - b);
    return static_cast<uint16_t>(difference >= 0 ? difference : -difference);
}

}  // namespace

// The step, in order:
//  * with the world flag set: the event action when the AI's evaluation byte (+122) is 1, else the walk to the AI
//    point; an idle holder (player_check_idle_flag) gives player_check_slot;
//  * when the player's reach beats the holder's and it is more than 2.5 from the holder: the event action; with a
//    clear evaluation byte outside the owner states (player_check_match_owner): the walk;
//  * when the holder's facing is more than 112.5 degrees from the team's direction: a point 1 (2 unless the owner
//    action is special) along the holder's aim angle (+244) and 1 further along its facing;
//  * else, when the holder faces the player's facing within 112.5 degrees: from the holder's point (+524/+528), a
//    point 0.75 / |cos| along the aim angle when the team's probe at the holder misses (the cosine of the aim angle
//    relative to the direction to the point (+524, 0)), or 0.75 along whichever flank (facing -+90 degrees) the
//    team is nearer to (player_distance_to_point) - extended by player_polar_point_extended;
//  * else (facing away from the player): the event action or the walk unless the evaluation byte is 1, the holder
//    is markable (+180 bits 0x82, kind flags 12): then a point the owner value along the team's direction from the
//    holder and 0.5 further along the holder's facing.
// A target point is set with the eased heading (mode 0 when the player's reach beats the holder's, else 4); the two
// cases around the holder's point and the turned-away holder then mark the holder on the 90/30 cycle. Returns 7, or
// the result of the routine the step handed over to.
int32_t player_act_press_holder(uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 68;  // r8-r13, fr12-fr15, pr and 24 bytes of locals
    constexpr uint32_t kLocalX = 0, kLocalZ = 4;  // the point the polar routines fill
    const SavedCalleeSavedFloats savedFloats;
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeam));
    const uint32_t holder = ctx.player(load<int32_t>(ctx.state() + kStateHolder));
    const uint32_t holderAi = load<uint32_t>(holder + kPlayerAi);
    const auto eventAction = [&] {
        return call_game<int32_t>(kRunEventAction, player, static_cast<int32_t>(load<int8_t>(holder + kPlayerNumber)));
    };
    const auto walk = [&] { return call_game<int32_t>(kWalkToAiPoint, player); };
    const auto outreaches = [&] { return load<float>(ai + kAiReach) > load<float>(holderAi + kAiHolderReach); };
    const auto pointX = [&] { return load<float>(frame[kLocalX]); };
    const auto pointZ = [&] { return load<float>(frame[kLocalZ]); };
    const auto setTarget = [&](int32_t mode) {
        const int32_t heading = call_game<int32_t>(kEaseHeading, player, 0);
        call_game(kSetTargetPos, ai, mode, heading, pointX(), pointZ());
    };
    const auto markHolder = [&] {
        call_game(kMarkOnCycle, player, static_cast<int32_t>(load<int8_t>(holder + kPlayerNumber)), kMarkCycle,
                  kMarkPhase);
    };

    if (load<int8_t>(ctx.world() + kWorldFlag) == 1) {
        return load<int8_t>(ai + kAiEvaluation) == 1 ? eventAction() : walk();
    }
    if (call_game<int32_t>(kCheckIdleFlag, holderAi) == 1) return call_game<int32_t>(kCheckSlot, player);
    if (outreaches()) {
        const float distance = planar_distance(load<float>(player + kPlayerX) - load<float>(holder + kPlayerX),
                                               load<float>(player + kPlayerZ) - load<float>(holder + kPlayerZ));
        if (distance > kEventReach) return eventAction();
    }
    if (load<int8_t>(ai + kAiEvaluation) == 0 && call_game<int32_t>(kCheckMatchOwner) == 0) return walk();

    if (angle_gap(load<int16_t>(team + kTeamDirectionAngle), load<int16_t>(holderAi + kAiFacing)) > kWideTurn) {
        const float radius = call_game<int32_t>(kOwnerActionSpecial, player) == 1 ? 1.0f : 2.0f;
        call_game(kPolarOffset16, load<uint32_t>(holderAi + kAiAimAngle), frame[kLocalX], frame[kLocalZ],
                  load<float>(holder + kPlayerX), load<float>(holder + kPlayerZ), radius);
        call_game(kPolarOffset16, load<uint32_t>(holderAi + kAiFacing), frame[kLocalX], frame[kLocalZ], pointX(),
                  pointZ(), 1.0f);
        setTarget(kModeEased);
        markHolder();
        return kTargetSet;
    }

    if (angle_gap(load<int16_t>(holderAi + kAiFacing), load<int16_t>(ai + kAiFacing)) < kWideTurn) {
        const float baseX = load<float>(holderAi + kAiPointX);
        const float baseZ = load<float>(holderAi + kAiPointZ);
        uint32_t angle;
        float radius;
        if (call_game<int32_t>(kProbeCell, team, kProbeSlot, load<float>(holder + kPlayerX),
                               load<float>(holder + kPlayerZ)) != kProbeHit) {
            const float dz = -load<float>(holder + kPlayerZ) + 0.0f;
            const float dx = baseX - load<float>(holder + kPlayerX);
            const int32_t direction = context_angle(context.address, dx, dz);
            const uint32_t towardsPoint = static_cast<uint16_t>(direction);
            const int16_t relative = static_cast<int16_t>(load<int16_t>(holderAi + kAiAimAngle) - towardsPoint);
            const math::SineCosine sc = math::fsca_sin_cos(static_cast<uint32_t>(static_cast<int32_t>(relative)));
            radius = kFlankRadius / std::fabs(sc.cos);
            angle = load<uint32_t>(holderAi + kAiAimAngle);
        } else {
            const uint32_t right = (load<int16_t>(holderAi + kAiFacing) + kMinusQuarterTurn) & 0xFFFF;
            const uint32_t left = (load<int16_t>(holderAi + kAiFacing) + kQuarterTurn) & 0xFFFF;
            radius = kFlankRadius;
            call_game(kPolarOffset16, right, frame[kLocalX], frame[kLocalZ], baseX, baseZ, kFlankRadius);
            const float rightDistance = call_game<float>(kDistanceToPoint, team, kProbeSlot, pointX(), pointZ());
            call_game(kPolarOffset16, left, frame[kLocalX], frame[kLocalZ], baseX, baseZ, radius);
            const float leftDistance = call_game<float>(kDistanceToPoint, team, kProbeSlot, pointX(), pointZ());
            angle = leftDistance > rightDistance ? right : left;
        }
        call_game(kPolarPointExtended, player, angle, frame[kLocalX], frame[kLocalZ], baseX, baseZ, radius);
        setTarget(outreaches() ? kModeDirect : kModeEased);
        markHolder();
        return kTargetSet;
    }

    if (load<int8_t>(ai + kAiEvaluation) != 1) return walk();
    if ((load<uint32_t>(holderAi + kAiFlags) & kFlagsMarkable) == 0) return eventAction();
    if (call_game<int32_t>(kKindFlagTest, static_cast<int32_t>(load<int8_t>(holderAi + kAiKind)), kKindFlags) == 0) {
        return eventAction();
    }
    float ownerValue;
    {
        // The two point addresses are pushed across the call.
        const PushedWords saved{frame[kLocalZ], frame[kLocalX]};
        ownerValue = call_game<float>(kOwnerValue, holder);
    }
    call_game(kPolarOffset16, load<uint32_t>(team + kTeamDirectionAngle), frame[kLocalX], frame[kLocalZ],
              load<float>(holder + kPlayerX), load<float>(holder + kPlayerZ), ownerValue);
    call_game(kPolarOffset16, load<uint32_t>(holderAi + kAiFacing), frame[kLocalX], frame[kLocalZ], pointX(), pointZ(),
              kBehindRadius);
    setTarget(kModeEased);
    return kTargetSet;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DB776, player_act_press_holder, game::player::player_act_press_holder)
