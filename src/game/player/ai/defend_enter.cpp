// Entry into the defensive mode (7) of an AI record {actor, partner, ...}: refreshes the AI points of the actor and
// of the opposing team's current player, flags the actor's team when that point falls in a marked class, runs the
// defensive step and marks the partner record. The context (r14) is the match context. Field meanings beyond what
// the code shows are not established. The defensive step itself (ai_defend_step) follows a lane, opens out, chases,
// covers a point or an offset, steers to its defending point or guards.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "math/fsca.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kActiveSlotIndex = 0x0C09DF30;  // ai_active_slot_index(team index): -2 when the owner test fails
constexpr uint32_t kPickTargetPoint = 0x0C0E447E;  // player_ai_pick_target_point(player)
constexpr uint32_t kClassifyPoint = 0x0C100564;    // player_classify_point(team, x, z): class bits
constexpr uint32_t kDefendStep = 0x0C09E0C8;       // ai_defend_step(record): the defensive step
constexpr uint32_t kTeamFlags = 0x0C25B750;        // words, one per team index: 1 or 2 when flagged here

constexpr uint32_t kStepFollowLane = 0x0C0A3588;   // ai_step_follow_lane(record) -> 1 when the lane step took over
constexpr uint32_t kInSideRectangle = 0x0C0A206C;  // player_in_side_rectangle(x, z) -> 0/1
constexpr uint32_t kHeadingInWindow = 0x0C09DF94;  // ai_heading_in_target_window(player, x, z) -> s8
constexpr uint32_t kTrackPos = 0x0C071DB2;         // match_track_pos(world, index, &x, &z)
constexpr uint32_t kMoveToPoint = 0x0C0A150C;      // sub_0c0a150c(record, x, z)
constexpr uint32_t kSetSlot = 0x0C09CB96;          // player_set_action_slot(record, slot)
constexpr uint32_t kInterceptStep = 0x0C0A10E2;    // ai_intercept_step(record)
constexpr uint32_t kChaseStep = 0x0C0A3FBC;        // ai_chase_step(record)
constexpr uint32_t kBallAwayFromLines = 0x0C0A1F58;  // ai_ball_away_from_lines(record) -> non-zero
constexpr uint32_t kCoverPointStep = 0x0C0A158A;   // ai_cover_point_step(record)
constexpr uint32_t kDefendTargetPoint = 0x0C0A17C2;  // ai_defend_target_point(record, &z) -> kind
constexpr uint32_t kSteerToPoint = 0x0C0A408E;     // ai_steer_to_point(record, mode, heading, x, z)
constexpr uint32_t kTargetPointOpen = 0x0C0A20BC;  // ai_target_point_open(player, other ai, flag) -> non-zero
constexpr uint32_t kCoverOffsetStep = 0x0C0A21CC;  // ai_cover_offset_step(record, other ai)
constexpr uint32_t kGuardStep = 0x0C0A0C7C;        // ai_guard_step(record, mode)

// Fields of the match context.
constexpr uint32_t kContextWorld = 4;       // word: world record
constexpr uint32_t kContextState = 8;       // word: match state record
constexpr uint32_t kContextPace = 16;       // word: record with two speeds (+68, +72)
constexpr uint32_t kContextPhase = 52;      // word: record whose word +44 bit 0 selects the flag value
constexpr uint32_t kContextTeams = 76;      // words: team records indexed by a team index
constexpr uint32_t kContextPlayers = 196;   // words: the player records

constexpr uint32_t kStateOwner = 80, kStatePreviousOwner = 84;  // words in the match state record
constexpr uint32_t kStatePressure = 72;     // word in the match state record: above 40 the actor chases
constexpr uint32_t kStateMarkedPlayer = 224;  // word in the match state record: player index, -2 for none
constexpr uint32_t kPaceA = 68, kPaceB = 72;  // floats of the pace record
constexpr uint32_t kWorldBall = 14488;      // word of the world record: the ball, x at +8 and z at +16
constexpr uint32_t kBallX = 8, kBallZ = 16;
constexpr uint32_t kPhaseBits = 44;                             // word in the phase record
constexpr uint32_t kTeamCurrent = 776;      // word in a team record: index of the team's current player
constexpr uint32_t kTeamDepthScale = 76;    // float in a team record
constexpr uint32_t kTeamPointX = 744, kTeamPointZ = 748;  // floats in a team record

// Fields of the AI record.
constexpr uint32_t kRecordActor = 0;        // word: the actor's player record
constexpr uint32_t kRecordPartner = 4;      // word: a second record; its byte +964 is set to 7
constexpr uint32_t kRecordKind = 8;         // u8: 2 opens without the distance tests
constexpr uint32_t kRecordOpened = 9;       // byte: set to 1 when the actor opens out
constexpr uint32_t kRecordIntercepting = 10;  // byte: non-zero hands the step to the intercept
constexpr uint32_t kRecordMode = 11;        // u8
constexpr uint32_t kRecordHold = 12;        // u8: non-zero keeps the actor off its defending point
constexpr uint32_t kRecordPhase = 14;       // byte: 2 after a chase or an opening, at least 1 after steering
constexpr uint32_t kRecordModeTimer = 16;   // byte, cleared when the mode changes
constexpr uint32_t kRecordOpeningAllowed = 80;  // u8: 1 lets the actor open out
constexpr uint32_t kRecordBallX = 128, kRecordBallZ = 136;  // floats: the ball when the actor stood still
constexpr uint32_t kRecordLastX = 188, kRecordLastZ = 192;  // floats: the actor's position last step

// Fields of the partner record (the actor's AI record).
constexpr uint32_t kPartnerHeading = 132;   // word; also read as s16
constexpr uint32_t kPartnerReach = 148;     // float: below 15 the actor chases
constexpr uint32_t kPartnerAimHeading = 540;  // s16
constexpr uint32_t kPartnerHeight = 544;    // float
constexpr uint32_t kPartnerTicks = 584;     // word
constexpr uint32_t kPartnerProgress = 592;  // float
constexpr uint32_t kPartnerMode = 964;      // byte in the partner record

// Fields of a player record and of his AI record (the word at +0xD00).
constexpr uint32_t kPlayerTeamIndex = 14;   // s8: the player's team
constexpr uint32_t kPlayerOpponents = 15;   // s8: the opposing team
constexpr uint32_t kAiPointX = 576, kAiPointZ = 580;
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;  // floats
constexpr uint32_t kPlayerHeading = 44;     // word
constexpr uint32_t kAiFacing = 52;          // word in an AI record: heading

constexpr int32_t kNoSlot = -2;
constexpr uint32_t kNoPlayer = 0xFFFFFFFEu;
constexpr uint32_t kTrackIndex = 20;
constexpr float kTinySquare = 0x1.ad7f28p-24f;  // game value 9.99999941e-08 (0x33D6BF94)

uint32_t team_of(uint32_t context, uint32_t actor, uint32_t indexOffset) {
    return load<uint32_t>(context + kContextTeams + 4 * signed_index(load<int8_t>(actor + indexOffset)));
}

uint32_t player_at(uint32_t context, uint32_t index) {
    return load<uint32_t>(context + kContextPlayers + 4 * index);
}

uint32_t team_flag(uint32_t actor) {
    return load<uint32_t>(kTeamFlags + 4 * signed_index(load<int8_t>(actor + kPlayerTeamIndex)));
}

// The opening move of the defensive step: when allowed and the opponent's AI is ahead in progress (+592) while the
// actor's own AI point lies in the side rectangle, the actor opens out - unless its record is of kind 2, only when it
// lags the opponent's tick count by more than 20 or (still on a lane) its AI point is within 4.06 of the team's
// point. Off a lane it first needs an active slot, its opponent's heading into the window around the opponent's AI
// point and the tracked point 20 close enough (squared distance under 9 or 2.25, by the team's flag); it then moves
// to the tracked point, or - when the match marks a player - 1.5 from itself along its heading turned toward that
// player's heading by 8191 when the two differ by more than 8191 and less than 24575. The slot becomes 6.
struct DefendStep {
    uint32_t ctx, record, actor, partner;
    uint32_t ownTeam, opponent, opponentAi;  // read before the lane step and the AI point refreshes
    int32_t slot;
    bool onLane;
};

void open_out(const DefendStep& step, const GuestFrame& frame) {
    constexpr uint8_t kKindDirect = 2;
    constexpr int32_t kTickLead = 20;
    constexpr float kTeamPointRange = 0x1.03d708p+2f;  // game value 4.05999947 (0x4081EB84)
    constexpr uint32_t kFlagFar = 2;
    constexpr float kFarSquare = 0x1.1ffffcp+3f;      // game value 8.99999809 (0x410FFFFE)
    constexpr float kNearSquare = 0x1.1ffffcp+1f;     // game value 2.24999952 (0x400FFFFE)
    constexpr int32_t kTurnFloor = 8191, kTurnCeiling = 24575;
    constexpr uint32_t kTurnStep = 8191;
    constexpr float kStepOut = 0x1.7ffffep+0f;        // game value 1.49999988 (0x3FBFFFFF)
    constexpr uint32_t kOpenSlot = 6;
    constexpr uint32_t kTrackX = 0, kTrackZ = 4;      // locals: the tracked point

    const uint32_t ctx = step.ctx, record = step.record, actor = step.actor, partner = step.partner;
    const uint32_t opponentAi = step.opponentAi;

    if (load<uint8_t>(record + kRecordOpeningAllowed) != 1) return;
    if (!(load<float>(opponentAi + kPartnerProgress) > load<float>(partner + kPartnerProgress))) return;
    const uint32_t inside =
        call_game<uint32_t>(kInSideRectangle, load<float>(partner + kAiPointX), load<float>(partner + kAiPointZ));
    if (static_cast<uint8_t>(inside) != 1) return;

    if (load<uint8_t>(record + kRecordKind) != kKindDirect) {
        const int32_t ticks = static_cast<int32_t>(load<uint32_t>(partner + kPartnerTicks) + kTickLead);
        if (ticks >= load<int32_t>(opponentAi + kPartnerTicks)) {
            if (!step.onLane) return;
            const float dx = load<float>(step.ownTeam + kTeamPointX) - load<float>(partner + kAiPointX);
            const float dz = load<float>(step.ownTeam + kTeamPointZ) - load<float>(partner + kAiPointZ);
            const float square = dx * dx + dz * dz;
            const float distance = kTinySquare > square ? 0.0f : std::sqrt(square);
            if (!(kTeamPointRange > distance)) return;
        }
    }

    if (!step.onLane) {
        if (step.slot == kNoSlot) return;
        const int32_t window = call_game<int32_t>(kHeadingInWindow, step.opponent, load<float>(opponentAi + kAiPointX),
                                                  load<float>(opponentAi + kAiPointZ));
        if (static_cast<int8_t>(window) != 1) return;
        call_game<void>(kTrackPos, load<uint32_t>(ctx + kContextWorld), kTrackIndex, frame[kTrackX], frame[kTrackZ]);
        const float reachSquare = team_flag(actor) == kFlagFar ? kFarSquare : kNearSquare;
        float x = load<float>(frame[kTrackX]);
        float z = load<float>(frame[kTrackZ]);
        const float dx = x - load<float>(actor + kPlayerX);
        const float dz = z - load<float>(actor + kPlayerZ);
        if (!(reachSquare > dx * dx + dz * dz)) return;

        const uint32_t marked = load<uint32_t>(load<uint32_t>(ctx + kContextState) + kStateMarkedPlayer);
        if (marked != kNoPlayer) {
            const uint32_t markedAi = Player(player_at(ctx, marked)).team();
            uint32_t heading = load<uint32_t>(partner + kPartnerHeading);
            const int32_t turn = static_cast<int16_t>(load<uint32_t>(markedAi + kAiFacing) - heading);
            const int32_t size = turn >= 0 ? turn : -turn;
            if (size > kTurnFloor && size < kTurnCeiling) heading += turn >= 0 ? kTurnStep : 0u - kTurnStep;
            const math::SineCosine direction = math::fsca_sin_cos(heading);
            x = load<float>(actor + kPlayerX) + direction.sin * kStepOut;
            z = load<float>(actor + kPlayerZ) + direction.cos * kStepOut;
        }
        call_game<void>(kMoveToPoint, record, x, z);
    }
    call_game<void>(kSetSlot, record, kOpenSlot);
    store<uint8_t>(record + kRecordOpened, 1);
    store<uint8_t>(record + kRecordIntercepting, 1);
    store<uint8_t>(record + kRecordPhase, 2);
}

}  // namespace

// ai_defend_step: one step of the defensive mode. The lane step runs and the AI points of the actor and of the
// opposing team's current player are refreshed; then the actor may open out (see open_out). A record handed to the
// intercept (+10) runs that. Otherwise, with the pace record moving, the actor chases when its partner's reach is
// under 15 or the match pressure exceeds 40 - unless its height (+544) is at least 1.83 and its aim lies between
// 8191 and 24575 off its heading. Failing that, with the ball away from the lines it covers a point (an actor that
// has not moved since the last step and sees the ball more than 18 from the centre line in z also remembers the
// ball and its heading); otherwise it steers to its defending point, covers the offset of the active slot's AI
// (when that slot's team flag is not 1 and its target point is open) or guards.
void ai_defend_step(uint32_t record, ContextPointer context) {
    constexpr int32_t kKindHold = 4;
    constexpr uint32_t kSteerMode = 4;
    constexpr float kSteerScale = 0x1.999998p+5f;   // game value 51.1999969 (0x424CCCCC)
    constexpr float kLowHeight = 0x1.d47ae0p+0f;    // game value 1.83 (0x3FEA3D70)
    constexpr int32_t kSidewaysFloor = 8191, kSidewaysCeiling = 24575;
    constexpr float kChaseReach = 15.0f;
    constexpr int32_t kChasePressure = 40;
    constexpr float kBallFarZ = 18.0f;
    constexpr uint32_t kFlagNoCover = 1;
    constexpr uint32_t kGuardMode = 2;
    constexpr uint32_t kDefendPoint = 20;           // local: z of the defending point

    // Six saved registers, fr12, the return address and 32 bytes of locals.
    const GuestFrame frame(6 * 4 + 4 + 4 + 32);
    const uint32_t ctx = context.address;
    DefendStep step{};
    step.ctx = ctx;
    step.record = record;
    step.actor = load<uint32_t>(record + kRecordActor);
    step.partner = load<uint32_t>(record + kRecordPartner);
    step.ownTeam = team_of(ctx, step.actor, kPlayerTeamIndex);
    step.opponent = player_at(ctx, load<uint32_t>(team_of(ctx, step.actor, kPlayerOpponents) + kTeamCurrent));
    step.opponentAi = Player(step.opponent).team();
    const uint32_t actor = step.actor, partner = step.partner;

    step.slot = call_game<int32_t>(kActiveSlotIndex, signed_index(load<int8_t>(actor + kPlayerTeamIndex)));
    step.onLane = call_game<int32_t>(kStepFollowLane, record) != 0;
    call_game<void>(kPickTargetPoint, actor);
    call_game<void>(kPickTargetPoint, step.opponent);
    open_out(step, frame);

    if (load<int8_t>(record + kRecordIntercepting) != 0) {
        call_game<void>(kInterceptStep, record);
        return;
    }

    const auto pace_moving = [&] {
        const uint32_t pace = load<uint32_t>(ctx + kContextPace);
        return load<float>(pace + kPaceA) > 0.0f || load<float>(pace + kPaceB) > 0.0f;
    };
    if (pace_moving()) {
        const int32_t turn = static_cast<int16_t>(load<int16_t>(partner + kPartnerAimHeading) -
                                                  load<int16_t>(partner + kPartnerHeading));
        const int32_t turnSize = static_cast<uint16_t>(turn >= 0 ? turn : -turn);
        const bool sideways = !(kLowHeight > load<float>(partner + kPartnerHeight)) && turnSize >= kSidewaysFloor &&
                              !(turnSize > kSidewaysCeiling);
        if (!sideways && (kChaseReach > load<float>(partner + kPartnerReach) ||
                          load<int32_t>(load<uint32_t>(ctx + kContextState) + kStatePressure) > kChasePressure)) {
            call_game<void>(kChaseStep, record);
            store<uint8_t>(record + kRecordPhase, 2);
            return;
        }
    }

    if (call_game<int32_t>(kBallAwayFromLines, record) != 0) {
        const auto ball = [&](uint32_t axis) {
            return load<float>(load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldBall) + axis);
        };
        if (load<float>(actor + kPlayerX) == load<float>(record + kRecordLastX) &&
            load<float>(actor + kPlayerZ) == load<float>(record + kRecordLastZ) &&
            std::fabs(ball(kBallZ)) > kBallFarZ) {
            store<float>(record + kRecordBallX, ball(kBallX));
            store<float>(record + kRecordBallZ, ball(kBallZ));
            store<uint32_t>(actor + kPlayerHeading, load<uint16_t>(partner + kPartnerHeading));
        } else {
            store<float>(record + kRecordLastX, load<float>(actor + kPlayerX));
            store<float>(record + kRecordLastZ, load<float>(actor + kPlayerZ));
        }
        call_game<void>(kCoverPointStep, record);
        return;
    }

    const int32_t kind = call_game<int32_t>(kDefendTargetPoint, record, frame[kDefendPoint]);
    const uint32_t slotAi =
        step.slot != kNoSlot ? Player(player_at(ctx, static_cast<uint32_t>(step.slot))).team() : 0;
    if (kind != kKindHold && load<uint8_t>(record + kRecordHold) == 0) {
        const float x = load<float>(team_of(ctx, actor, kPlayerTeamIndex) + kTeamDepthScale) * kSteerScale;
        call_game<void>(kSteerToPoint, record, kSteerMode, load<uint32_t>(partner + kPartnerHeading), x,
                        load<float>(frame[kDefendPoint]));
        if (load<int8_t>(record + kRecordPhase) == 0) store<uint8_t>(record + kRecordPhase, 1);
        return;
    }
    if (slotAi != 0 && team_flag(actor) != kFlagNoCover &&
        call_game<int32_t>(kTargetPointOpen, actor, slotAi, 1u) != 0) {
        call_game<void>(kCoverOffsetStep, record, slotAi);
        return;
    }
    call_game<void>(kGuardStep, record, kGuardMode);
}

// ai_defend_enter @0C09DE70: looks up the opposing team's current player, takes the active slot of the actor's team,
// picks the AI points of the actor and of that player, and switches the record to mode 7 (clearing +16) if it is
// not there yet. When the ball owner changed (state +80 != +84) and the slot is valid, the opponent's AI point is
// classified against the actor's team; with class bits 0x60 the team's flag word becomes 2 (phase bit 0 set) or 1.
// Then the defensive step runs and the partner record's byte +964 becomes 7.
void ai_defend_enter(uint32_t record, ContextPointer context) {
    constexpr uint8_t kModeDefend = 7;
    constexpr uint32_t kMarkedClasses = 0x60;
    constexpr uint32_t kFlagPhaseSet = 2, kFlagPhaseClear = 1;

    // Four saved registers, the return address, and two locals: the partner (+4) and the slot (+0, first the team
    // byte passed to ai_active_slot_index).
    GuestFrame frame(28);
    const uint32_t actor = load<uint32_t>(record + kRecordActor);
    store<uint32_t>(frame[4], load<uint32_t>(record + kRecordPartner));
    store<int8_t>(frame[0], load<int8_t>(actor + kPlayerTeamIndex));
    const int32_t opponents = load<int8_t>(actor + kPlayerOpponents);
    const uint32_t opponent_team =
        load<uint32_t>(context.address + kContextTeams + 4 * static_cast<uint32_t>(opponents));
    const uint32_t opponent =
        load<uint32_t>(context.address + kContextPlayers + 4 * load<uint32_t>(opponent_team + kTeamCurrent));
    const uint32_t opponent_ai = Player(opponent).team();

    const int32_t team_byte = load<int8_t>(frame[0]);
    const int32_t slot = call_game<int32_t>(kActiveSlotIndex, static_cast<uint32_t>(team_byte));
    store<int32_t>(frame[0], slot);
    call_game<void>(kPickTargetPoint, actor);
    call_game<void>(kPickTargetPoint, opponent);

    if (load<uint8_t>(record + kRecordMode) != kModeDefend) {
        store<uint8_t>(record + kRecordMode, kModeDefend);
        store<uint8_t>(record + kRecordModeTimer, 0);
    }

    const uint32_t state = load<uint32_t>(context.address + kContextState);
    if (load<uint32_t>(state + kStatePreviousOwner) != load<uint32_t>(state + kStateOwner) &&
        load<int32_t>(frame[0]) != kNoSlot) {
        const int32_t team_index = load<int8_t>(actor + kPlayerTeamIndex);
        const uint32_t team = load<uint32_t>(context.address + kContextTeams + 4 * static_cast<uint32_t>(team_index));
        const uint32_t classes = call_game<uint32_t>(kClassifyPoint, team, load<float>(opponent_ai + kAiPointX),
                                                     load<float>(opponent_ai + kAiPointZ));
        if ((classes & kMarkedClasses) != 0) {
            const uint32_t phase = load<uint32_t>(context.address + kContextPhase);
            const bool phase_set = (load<uint32_t>(phase + kPhaseBits) & 1) != 0;
            const int32_t flagged = load<int8_t>(actor + kPlayerTeamIndex);
            store<uint32_t>(kTeamFlags + 4 * static_cast<uint32_t>(flagged),
                            phase_set ? kFlagPhaseSet : kFlagPhaseClear);
        }
    }

    call_game<void>(kDefendStep, record);
    store<uint8_t>(load<uint32_t>(frame[4]) + kPartnerMode, kModeDefend);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C09DE70, ai_defend_enter, game::player::ai_defend_enter)
VS2_GAME_FUNCTION(0x0C09E0C8, ai_defend_step, game::player::ai_defend_step)
