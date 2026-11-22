// The per-frame motion step of a player: picks the axis rule, adjusts the step counter and moves the player along
// its axis.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPlayerTeamByte = 0x0C;  // s8: index into the match context's team array

// Game routines called through the game's calling convention.
constexpr uint32_t kAxisValue = 0x0C0C9A04;    // player_get_axis_value(player) -> axis rule
constexpr uint32_t kZoneCounter = 0x0C0C9A62;  // ai_step_zone_counter(player, counter*)
constexpr uint32_t kBoundaryCounter = 0x0C0C9B92;  // player_step_counter_at_boundary(player, counter*)
constexpr uint32_t kMoveAxis = 0x0C0C984A;     // player_move_axis(player, counter, x*, z*) -> float
constexpr uint32_t kCoverCorrection = 0x0C0C9C64;  // player_step_cover_correction(player, x*, z*)
constexpr uint32_t kKindFlagTest = 0x0C10A056;     // player_kind_flag_test(kind, flags)
constexpr uint32_t kPickTargetPoint = 0x0C0E447E;  // player_ai_pick_target_point(player): fills the AI's +0x240
constexpr uint32_t kProbeCell = 0x0C100360;        // player_probe_cell(team, slot, x, z) -> 4 on a hit
constexpr uint32_t kNearestMember = 0x0C0E1AA0;    // team_find_nearest_member(team index, offset, x, z)
constexpr uint32_t kFreeLane = 0x0C0E33BE;         // ai_point_is_free_lane(player, slot) -> 1 when free
constexpr uint32_t kSegmentIntersection = 0x0C109D98;  // math_segment_intersection(&x, &z, 8 floats) -> 1 / 0

}  // namespace

// One motion step of the player: the step counter starts from the team's +0x2B0 and is adjusted by the zone rule
// (axis rule 3) or the boundary rule (any other rule); player_move_axis then computes the new (x, z), which rule 1
// and above (other than 2 and 3) may still correct through player_step_cover_correction when the player's +0xB0 is 3.
// The result is written to `outX`/`outZ`.
void player_step_motion(uint32_t player, uint32_t outX, uint32_t outZ, ContextPointer context) {
    constexpr uint32_t kTeamStepCounter = 0x2B0;  // s8
    constexpr uint32_t kPlayerBand = 0xB0;        // s8
    constexpr int8_t kRuleZone = 3, kRuleBoundary = 2;
    constexpr int8_t kBandCorrect = 3;
    constexpr uint32_t kFrameBytes = 28;          // r13, pr and 20 bytes of locals
    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const uint32_t counter = frame[0], x = frame[4], z = frame[8];
    store<uint32_t>(frame[16], outX);
    store<uint32_t>(frame[12], outZ);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeamByte));
    store<uint8_t>(counter, load<uint8_t>(team + kTeamStepCounter));

    const int8_t rule = static_cast<int8_t>(call_game<int32_t>(kAxisValue, player, outX, outZ));
    const auto move = [&]() {
        call_game<float>(kMoveAxis, player, static_cast<int32_t>(load<int8_t>(counter)), x, z);
    };
    if (rule == kRuleZone) {
        call_game<void>(kZoneCounter, player, counter);
        move();
    } else if (rule == kRuleBoundary) {
        call_game<void>(kBoundaryCounter, player, counter);
        move();
    } else {
        call_game<void>(kBoundaryCounter, player, counter);
        move();
        if (load<int8_t>(player + kPlayerBand) == kBandCorrect) call_game<void>(kCoverCorrection, player, x, z);
    }
    store<uint32_t>(load<uint32_t>(frame[16]), load<uint32_t>(x));
    store<uint32_t>(load<uint32_t>(frame[12]), load<uint32_t>(z));
}

// Raises the step counter at `counter` by one (kept within 0..10) for a player of the controlled team (the state's
// +0x34) whose role byte (+0x11, or +0x13 when the team's +0x7C is set) is 3, 4, 19 or 20 and equals the team's byte
// at +0x8D or +0x91. Which of the two is used depends on whether player_kind_flag_test(team +0x2DD, 6) and the slot
// owning the world's target z (+0x3A/+0x3B by the sign of z) agree.
void player_step_counter_at_boundary(uint32_t player, uint32_t counter, ContextPointer context) {
    constexpr uint32_t kTeamMode = 0x7C;                  // s8
    constexpr uint32_t kRoleNormal = 0x11, kRoleAlternate = 0x13;  // s8 in the player
    constexpr uint32_t kStateControlledTeam = 0x34;       // word in the match state record
    constexpr uint32_t kWorldTargetZ = 0x3968;            // float
    constexpr uint32_t kSlotBeyond = 0x3A, kSlotWithin = 0x3B;
    constexpr uint32_t kTeamKind = 0x2DD;                 // s8
    constexpr uint32_t kKindFlags = 6;
    constexpr uint32_t kTeamRoles = 0x8D;                 // s8 at +0 and +4
    constexpr uint32_t kRoleOffset = 4;
    constexpr int32_t kCounterMax = 10;
    constexpr uint32_t kFrameBytes = 20;                  // r11-r13, pr and 4 bytes of locals
    const MatchContext ctx(context);
    const uint32_t team = ctx.team(load<int8_t>(player + kPlayerTeamByte));
    const int8_t role = load<int8_t>(player + (load<int8_t>(team + kTeamMode) == 0 ? kRoleNormal : kRoleAlternate));
    if (role != 19 && role != 20 && role != 3 && role != 4) return;
    if (load<uint32_t>(ctx.state() + kStateControlledTeam) !=
        static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerTeamByte)))) {
        return;
    }
    const bool beyond = load<float>(ctx.world() + kWorldTargetZ) > 0.0f;
    const int8_t slot = load<int8_t>(team + (beyond ? kSlotBeyond : kSlotWithin));
    const GuestFrame frame(kFrameBytes);
    const int32_t flagged = call_game<int32_t>(
        kKindFlagTest, static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(team + kTeamKind))), kKindFlags);
    const bool alternate = flagged == 0 ? slot != 0 : slot == 0;
    if (load<int8_t>(team + kTeamRoles + (alternate ? kRoleOffset : 0)) != role) return;
    int32_t next = load<int8_t>(counter) + 1;
    if (next < 0) next = 0;
    else if (next > kCounterMax) next = kCounterMax;
    store<uint8_t>(counter, static_cast<uint8_t>(next));
}

// The step correction of a player who covers a lane (band 3), on the side of the record `team` (MatchContext::team
// of the AI record's +0x0C; the record player.h views as Player). It runs only when the controlled team is the other
// one, the match state's +0xD8 is clear, the team kind has flag 12 and the team's mode for the ball's x is 2.
//
// The player then lines up on the line from a threatening point (the ball owner's, the opposing marker's or the
// nearest opponent's target point) to the goal mouth (x = 41.5 * the team's +0x4C, z = 0) or to the team's point at
// +0x2E8: the corrected (x, z) is where that line crosses the x of the step (from z = 34 to z = -34). When the player
// is not one of the team's lane players (+0x334), the step x is only pulled towards the ball's side of the pitch
// instead.
void player_step_cover_correction(uint32_t ai, uint32_t outX, uint32_t outZ, ContextPointer context) {
    // The line point starts as what the caller left in the two callee-saved float registers: one path below (the
    // nearest opponent's position not hitting the probe) keeps it.
    float lineX = g_cpu.fr.f[14];
    float lineZ = g_cpu.fr.f[13];

    // AI record.
    constexpr uint32_t kAiTeamIndex = 0x0C, kAiOtherTeamIndex = 0x0D;  // s8, indices into MatchContext::team
    constexpr uint32_t kAiMark = 0x20C;                                // float, compared with the player's x
    constexpr uint32_t kAiTargetX = 0x240, kAiTargetZ = 0x244;         // point player_ai_pick_target_point stores
    // Player record (the AI record's first word).
    constexpr uint32_t kPlayerNumber = 0x0C;                // s8, compared with the team's player numbers
    constexpr uint32_t kPlayerX = 0x470, kPlayerZ = 0x478;  // position
    constexpr uint32_t kPlayerAi = 0xD00;
    // Team record.
    constexpr uint32_t kTeamOtherIndex = 0x00;     // s8, index of the opposing record in MatchContext::team
    constexpr uint32_t kTeamSlotAbove = 0x3A, kTeamSlotBelow = 0x3B;  // s8, chosen by the sign of a z
    constexpr uint32_t kTeamModeBeyond = 0x3C, kTeamModeWithin = 0x3D;  // s8, chosen by an x comparison
    constexpr uint32_t kTeamMargin = 0x48;         // float, added to the keeper line x
    constexpr uint32_t kTeamSideScale = 0x4C;      // float: every x bound below is a multiple of it
    constexpr uint32_t kTeamKind = 0x2DC;          // s8, for player_kind_flag_test
    constexpr uint32_t kTeamPointX = 0x2E8, kTeamPointZ = 0x2EC;
    constexpr uint32_t kTeamLanePlayer = 0x334;    // word: player number
    constexpr uint32_t kTeamMarker = 0x338;        // word: player number of the opposing record's marker
    constexpr uint32_t kTeamCoverA = 0x350, kTeamCoverB = 0x354;  // words: player numbers (B is the keeper line)
    constexpr uint32_t kTeamChaser = 0x368;        // word: player number, or -2 for none
    constexpr uint32_t kTeamLineNear = 0x36C, kTeamLineFar = 0x370;  // floats: x limits
    constexpr uint32_t kTeamPullMode = 0x80;       // s8: 4 allows the pull towards the ball's side
    constexpr uint32_t kTeamBlocked = 0x328;       // word: 1 on the opposing record disables the correction
    // Match state and world.
    constexpr uint32_t kStateControlledTeam = 0x34, kStateOwner = 0x50, kStateHold = 0xD8;
    constexpr uint32_t kWorldBallX = 0x3964, kWorldBallZ = 0x3968;

    constexpr uint32_t kKindFlags = 12;
    constexpr uint32_t kProbeSlot = 3, kFreeLaneSlot = 3;
    constexpr int32_t kProbeHit = 4, kNoPlayer = -2;
    constexpr int8_t kModeCover = 2, kModeLine = 3, kPullAllowed = 4;
    constexpr float kHalfWidth = 34.0f;    // the pitch's half width (z)
    constexpr float kBallZoneX = 33.37f;   // 0x42057AE1
    constexpr float kGoalLineX = 41.5f;
    constexpr float kPullScale = 4.0f;
    constexpr uint32_t kFrameBytes = 72;   // r8-r13, fr12-fr15, pr and 28 bytes of locals

    const MatchContext ctx(context);
    const GuestFrame frame(kFrameBytes);
    const uint32_t hitX = frame[4], hitZ = frame[8];
    store<uint32_t>(frame[12], outX);
    store<uint32_t>(frame[24], outZ);
    const auto mode = [](uint32_t record, bool beyond) {
        return load<int8_t>(record + (beyond ? kTeamModeBeyond : kTeamModeWithin));
    };

    const uint32_t team = ctx.team(load<int8_t>(ai + kAiTeamIndex));
    const uint32_t player = load<uint32_t>(ai);
    if (load<int32_t>(ctx.team(load<int8_t>(team + kTeamOtherIndex)) + kTeamBlocked) == 1) return;
    const uint32_t state = ctx.state();
    store<uint32_t>(frame[0], state);
    if (load<int32_t>(state + kStateControlledTeam) == load<int8_t>(ai + kAiTeamIndex)) return;
    if (load<uint32_t>(state + kStateHold) != 0) return;  // any non-zero word skips the correction
    if (call_game<int32_t>(kKindFlagTest, static_cast<int32_t>(load<int8_t>(team + kTeamKind)), kKindFlags) == 0) {
        return;
    }
    const auto ball_beyond = [&]() {
        const float bound = load<float>(team + kTeamSideScale) * kBallZoneX;
        return load<float>(ctx.world() + kWorldBallX) > bound;
    };
    if (mode(team, ball_beyond()) != kModeCover) return;

    const uint32_t otherTeam = ctx.team(load<int8_t>(ai + kAiOtherTeamIndex));
    const uint32_t owner = ctx.player(load<int32_t>(state + kStateOwner));
    const uint32_t marker = ctx.player(load<int32_t>(otherTeam + kTeamMarker));
    const uint32_t markerAi = load<uint32_t>(marker + kPlayerAi);
    store<uint32_t>(frame[0], markerAi);
    float stepX = load<float>(outX);
    call_game<void>(kPickTargetPoint, owner);
    const int32_t markerCell = call_game<int32_t>(kProbeCell, team, kProbeSlot, load<float>(markerAi + kAiTargetX),
                                                  load<float>(markerAi + kAiTargetZ));

    if (load<int32_t>(team + kTeamLanePlayer) != load<int8_t>(player + kPlayerNumber)) {
        // Not the lane player: pull the step x towards the ball's side, by 4/34 of the ball's |z|, when the player
        // and the ball are on different sides.
        if (load<int8_t>(team + kTeamPullMode) != kPullAllowed) return;
        if (markerCell == kProbeHit) return;
        if (load<int32_t>(team + kTeamChaser) != kNoPlayer &&
            call_game<int32_t>(kFreeLane, owner, kFreeLaneSlot) != 1) {
            return;
        }
        const uint32_t world = ctx.world();
        const float pull = std::fabs(load<float>(world + kWorldBallZ)) / kHalfWidth * kPullScale;
        store<uint32_t>(frame[16], world);
        const float ballZ = load<float>(world + kWorldBallZ);
        const int8_t ballSlot = load<int8_t>(team + (ballZ > 0.0f ? kTeamSlotAbove : kTeamSlotBelow));
        const bool playerAbove = load<float>(player + kPlayerZ) > ballZ;
        const int8_t playerSlot = load<int8_t>(team + (playerAbove ? kTeamSlotAbove : kTeamSlotBelow));
        if (playerSlot == ballSlot) return;
        store<float>(outX, pull * load<float>(team + kTeamSideScale) + stepX);
        return;
    }

    const int32_t chaser = load<int32_t>(team + kTeamChaser);
    const int32_t number = load<int8_t>(player + kPlayerNumber);
    if (load<int32_t>(team + kTeamCoverA) == number || load<int32_t>(team + kTeamCoverB) == number) {
        const float lineLimit = load<float>(team + (mode(team, ball_beyond()) == kModeLine ? kTeamLineFar
                                                                                         : kTeamLineNear));
        store<float>(frame[20], lineLimit);
        if (chaser == kNoPlayer) {
            // Nobody chases: the line starts at this player's own target point.
            call_game<void>(kPickTargetPoint, player);
            lineX = load<float>(ai + kAiTargetX);
            lineZ = load<float>(ai + kAiTargetZ);
            if (mode(team, lineX > load<float>(frame[20])) == kModeLine) {
                stepX = 0.5f * load<float>(team + kTeamSideScale) + lineX;
            }
        } else {
            // The line starts at the opponent nearest to the team's point, or at its target point.
            const uint32_t keeper = ctx.player(load<int32_t>(team + kTeamCoverB));
            store<uint32_t>(frame[0], keeper);
            const int32_t nearest =
                call_game<int32_t>(kNearestMember, static_cast<int32_t>(load<int8_t>(otherTeam)), 1,
                                   load<float>(team + kTeamPointX), load<float>(team + kTeamPointZ));
            const uint32_t opponent = ctx.player(nearest);
            const uint32_t opponentAi = load<uint32_t>(opponent + kPlayerAi);
            const bool marked = load<float>(opponentAi + kAiMark) > load<float>(opponent + kPlayerX);
            if (mode(otherTeam, marked) == kModeLine) {
                const int32_t cell = call_game<int32_t>(kProbeCell, team, kProbeSlot, load<float>(opponent + kPlayerX),
                                                        load<float>(opponent + kPlayerZ));
                if (cell == kProbeHit) {
                    lineX = load<float>(opponent + kPlayerX);
                    lineZ = load<float>(opponent + kPlayerZ);
                }
            } else {
                call_game<void>(kPickTargetPoint, opponent);
                lineX = load<float>(opponentAi + kAiTargetX);
                lineZ = load<float>(opponentAi + kAiTargetZ);
                if (call_game<int32_t>(kProbeCell, team, kProbeSlot, lineX, lineZ) != kProbeHit) return;
            }
            bool markerAhead = false;
            if (call_game<int32_t>(kProbeCell, team, kProbeSlot, load<float>(marker + kPlayerX),
                                   load<float>(marker + kPlayerZ)) == kProbeHit) {
                const float limit = 1.0f * load<float>(team + kTeamMargin) + load<float>(keeper + kPlayerX);
                markerAhead = mode(team, load<float>(marker + kPlayerX) > limit) == kModeLine;
            }
            if (markerAhead) {
                stepX = 2.0f * load<float>(team + kTeamSideScale) + lineX;
            } else {
                // Halfway between the step and the keeper line, truncated to a whole unit.
                const float halfway = (stepX + load<float>(keeper + kPlayerX)) / 2.0f;
                stepX = static_cast<float>(static_cast<int32_t>(op_ftrc(halfway)));
            }
        }
    } else {
        // Neither cover player: only when the owner is beyond the far line, from the owner's target point.
        const float limit = 1.0f * load<float>(team + kTeamMargin) + load<float>(team + kTeamLineFar);
        if (mode(team, load<float>(owner + kPlayerX) > limit) != kModeLine) return;
        const uint32_t ownerAi = load<uint32_t>(owner + kPlayerAi);
        call_game<void>(kPickTargetPoint, owner);
        lineX = load<float>(ownerAi + kAiTargetX);
        lineZ = load<float>(ownerAi + kAiTargetZ);
        if (mode(team, lineX > load<float>(team + kTeamLineFar)) == kModeLine) {
            stepX = 2.0f * load<float>(team + kTeamSideScale) + lineX;
        }
    }

    if (call_game<int32_t>(kFreeLane, owner, kFreeLaneSlot) != 1) return;
    if (mode(team, lineX > stepX) != kModeCover) return;
    const float goalX = load<float>(team + kTeamSideScale) * kGoalLineX;
    int32_t crossed;
    if (mode(team, lineX > goalX) == kModeCover) {
        crossed = call_game<int32_t>(kSegmentIntersection, hitX, hitZ, lineX, lineZ,
                                     load<float>(team + kTeamSideScale) * kGoalLineX, 0.0f, stepX, kHalfWidth, stepX,
                                     -kHalfWidth);
    } else {
        crossed = call_game<int32_t>(kSegmentIntersection, hitX, hitZ, lineX, lineZ, load<float>(team + kTeamPointX),
                                     load<float>(team + kTeamPointZ), stepX, kHalfWidth, stepX, -kHalfWidth);
    }
    if (crossed != 1) return;
    store<uint32_t>(load<uint32_t>(frame[12]), load<uint32_t>(hitX));
    store<uint32_t>(load<uint32_t>(frame[24]), load<uint32_t>(hitZ));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0C97B6, player_step_motion, game::player::player_step_motion)
VS2_GAME_FUNCTION(0x0C0C9B92, player_step_counter_at_boundary, game::player::player_step_counter_at_boundary)
VS2_GAME_FUNCTION(0x0C0C9C64, player_step_cover_correction, game::player::player_step_cover_correction)
