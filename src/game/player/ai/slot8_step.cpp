// The slot-8 step of a player's state record (entry 8 of the slot-step dispatcher, run from player_dispatch_action).
// The record steers the player toward a point 8 units away along its aim heading (+116, the pad-driven level of
// player_step_pad_level) and, once the record has decided (+40) in one of two aim modes (+48), classifies the aim
// into the result byte +35.
//
// On its first run it marks the record set up, takes the team's base heading (+100) and points the AI target at it
// (or at the ball). Records without the aimed variant (+36 clear) only try to follow the event track sample and end.
// The aimed variant either
//  * picks a target itself (the side's option byte +24 clear): when the record needs a new target, the team mate the
//    team record names (+852, or +856 when that is the player himself) is checked against the team's extents and the
//    opponents near him; the aim heading then comes from one of the two scanned levels (+108/+112) by the side of
//    the team heading he is on, or else a random spread of +-4096 around the team heading;
//  * or follows the pad: a countdown (+120) plays the crowd reaction at 120, draws the player card frame and the
//    minute marker on whole seconds, and a pad press (the side's mask rows against the context's word +68) or the end
//    of the countdown decides the mode; the pad then moves the level.
// The result byte is 1/0 by the side's team code in mode 1, and 3/2 in mode 2 by whether an opponent is within 8 of
// the aimed point. What the slot means in the match is not established; the names describe the mechanics.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "math/fsca.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSpecialIdInRange = 0x0C068FB0;     // player_special_id_in_range(player) -> int
constexpr uint32_t kGoalCrowdReaction = 0x0C094618;    // match_goal_crowd_reaction(side)
constexpr uint32_t kSetActionSlot = 0x0C09CB96;        // player_set_action_slot(record, slot)
constexpr uint32_t kFollowNeedsRetarget = 0x0C0A1C54;  // ai_follow_needs_retarget(record) -> int
constexpr uint32_t kFollowTrackSampleTry = 0x0C0A267A; // ai_follow_track_sample_try(record) -> int
constexpr uint32_t kNearestOutfieldInHalf = 0x0C0A27E8;  // team_nearest_outfield_in_half(side, &index, x, z) -> float
constexpr uint32_t kSteerToPoint = 0x0C0A408E;         // ai_steer_to_point(record, mode, heading, x, z)
constexpr uint32_t kStepPadLevel = 0x0C0A4154;         // player_step_pad_level(record)
constexpr uint32_t kScanNearestTwoSides = 0x0C0A43E6;  // player_scan_nearest_two_sides(record, reach)
constexpr uint32_t kSetTargetPos = 0x0C0C869C;         // player_set_target_pos(ai, mode, heading, x, z)
constexpr uint32_t kShiftPosition = 0x0C0DADE4;        // player_shift_position(player, dx, dz)
constexpr uint32_t kStartStateClip = 0x0C0E0234;       // player_start_state_clip(player)
constexpr uint32_t kPolarOffset16 = 0x0C0E4EF8;        // math_polar_offset16(angle, &a, &b, a0, b0, radius)
constexpr uint32_t kDrawCardFrame = 0x0C0EA27E;        // hud_draw_card_frame(side)
constexpr uint32_t kDrawMinuteMarker = 0x0C0EA90C;     // hud_draw_minute_marker(marker, countdown)
constexpr uint32_t kClearPlayerCard = 0x0C0EAA64;      // hud_clear_player_card()
constexpr uint32_t kClassifyPoint = 0x0C100564;        // player_classify_point(record, x, z) -> flag
constexpr uint32_t kRandFloatAbs = 0x0C10AA1C;         // rand_float_abs() -> [0, 1]

// Saved r8..r13 (24), fr15, pr and macl (12), then 36 bytes of locals.
constexpr uint32_t kFrameBytes = 24 + 12 + 36;
constexpr uint32_t kLocalAimX = 0, kLocalAimZ = 4;       // floats: the aimed point (math_polar_offset16's results)
constexpr uint32_t kLocalOwnNearest = 24;                // word: team_nearest_outfield_in_half's index, own side
constexpr uint32_t kLocalOtherNearest = 28;              // word: the same for the other side

// The state record handed in.
constexpr uint32_t kRecordPlayer = 0;        // word: the player record
constexpr uint32_t kRecordAi = 4;            // word: the player's AI record
constexpr uint32_t kRecordFlag9 = 9;         // u8: cleared when the slot is dropped
constexpr uint32_t kRecordActive = 10;       // s8: set to 1 on the first run; zero ends the step at once
constexpr uint32_t kRecordPhase = 11;        // u8: 7 once set up
constexpr uint32_t kRecordByte34 = 34;       // u8: cleared on entry unless the current action is of type 20
constexpr uint32_t kRecordResult = 35;       // u8: the aim's classification (0..3)
constexpr uint32_t kRecordAimed = 36;        // word: non-zero selects the aimed variant
constexpr uint32_t kRecordDecided = 40;      // word: 1 once the step has decided
constexpr uint32_t kRecordAimMode = 48;      // word: 0 undecided, 1 or 2
constexpr uint32_t kRecordWord56 = 56;       // word: cleared when the slot is dropped
constexpr uint32_t kRecordTrackFollowed = 61;  // u8: set to 1 when the event track sample is followed
constexpr uint32_t kRecordClipPending = 62;  // s8: non-zero starts the player's state clip once
constexpr uint32_t kRecordWord64 = 64;       // word: set to 1 with a decision, cleared when the slot is dropped
constexpr uint32_t kRecordLevelState = 68;   // u8: player_step_pad_level's state (5 kept)
constexpr uint32_t kRecordSpecialId = 81;    // s8: player_special_id_in_range's result
constexpr uint32_t kRecordLevelA = 108, kRecordLevelB = 112;  // words: the two scanned levels
constexpr uint32_t kRecordAimHeading = 116;  // word: the aim heading (the pad-driven level), 65536 = a full turn
constexpr uint32_t kRecordCountdown = 120;   // u16: frames left for the pad

// The player record.
constexpr uint32_t kPlayerId = 12;           // s8: the player's number
constexpr uint32_t kPlayerSide = 14;         // s8: index of his side
constexpr uint32_t kPlayerOtherSide = 15;    // s8: the opposing side's index
constexpr uint32_t kPlayerAnimation = 68;    // s16
constexpr uint32_t kPlayerFlags = 83;        // u8
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;

// The AI record.
constexpr uint32_t kAiTargetHeading = 132;   // word
constexpr uint32_t kAiFacing = 244;          // word: binary angle
constexpr uint32_t kAiAction = 628;          // word: the current action record (u8 +16 type, u8 +17 kind)
constexpr uint32_t kAiByte741 = 741;         // s8: non-zero (with an action of type 20) skips the set-up
constexpr uint32_t kAiModeChar = 766;        // u8: 'M', 'P', 'R', 'S' ...; below 'K' drops the slot
constexpr uint32_t kAiStateCode = 964;       // u8: the AI state chosen
constexpr uint32_t kActionType = 16, kActionKind = 17;  // u8s of the action record

// The team record.
constexpr uint32_t kTeamHeadingRef = 88;     // s16: the heading the aim is compared with
constexpr uint32_t kTeamMarker = 48;         // s8: the side's minute-marker index
constexpr uint32_t kTeamLevel = 100;         // u16: the team's base level / heading
constexpr uint32_t kTeamMate = 852, kTeamMateAlt = 856;  // words: player numbers

// The match context.
constexpr uint32_t kCtxWorld = 4, kCtxState = 8, kCtxOptions = 12;
constexpr uint32_t kCtxPadWord = 68;         // word: pad buttons, tested against the side's mask rows
constexpr uint32_t kCtxTeams = 76;           // team record per side
constexpr uint32_t kCtxSideLists = 92;       // pointer per side: its first word selects the mask row
constexpr uint32_t kCtxPlayers = 196;        // player record per number
constexpr uint32_t kWorldBall = 14488;       // word: the ball record (x +8, z +16)
constexpr uint32_t kBallX = 8, kBallZ = 16;
constexpr uint32_t kStateOwner = 80;         // word: a player number
constexpr uint32_t kStateClock = 96;         // s32
constexpr uint32_t kOptionsSides = 36, kOptionsSideSize = 36;  // a 36-byte block per side
constexpr uint32_t kSideTeamCode = 8;        // s8: the side's team code
constexpr uint32_t kSidePadFlag = 24;        // s8: non-zero lets the pad aim

constexpr uint32_t kPadMasks = 0x0C192EC8;   // 44-byte rows, one per value of a side's list word
constexpr uint32_t kPadMaskRow = 44;
constexpr uint32_t kMaskModeOne = 8, kMaskModeTwo = 16;

constexpr uint8_t kPhaseSetUp = 7;
constexpr uint8_t kActionTypeHeld = 20, kActionTypeOne = 1;
constexpr uint8_t kActionKindTrack = 75, kActionKindPad = 80;
constexpr uint8_t kModeCharFirst = 75;
constexpr uint8_t kStateAimed = 7;
constexpr uint8_t kLevelKept = 5;
constexpr int16_t kShiftAnimation = 691;
constexpr int32_t kClockLimit = 600;
constexpr uint32_t kTargetMode = 4;          // the mode both the target and the steering are given
constexpr uint32_t kTrackSlot = 6, kDroppedSlot = 0;
constexpr uint32_t kClassifyFar = 0x80;      // player_classify_point's flag for the mate's position

constexpr uint32_t kCountdownCrowd = 120, kCountdownCard = 360, kCountdownKeep = 180;
constexpr int32_t kFramesPerSecond = 60;

constexpr float kShiftXMin = 0x1.a09998p+5f;   // 52.075 (0x42504CCC)
constexpr float kShiftXMax = 0x1.a56666p+5f;   // 52.675 (0x4252B333)
constexpr float kShiftZMin = 0x1.be1478p+1f;   // 3.485 (0x405F0A3C)
constexpr float kShiftZMax = 0x1.0570a2p+2f;   // 4.085 (0x4082B851)
constexpr float kShiftStep = 0x1.ccccccp-2f;   // 0.45 (0x3EE66666)
constexpr float kMateClearance = 10.0f;
constexpr float kAimRadius = 8.0f;
constexpr float kRandomSpread = 8192.0f;       // (rand - 0.5) * 8192: +-4096, a sixteenth of a turn either way

uint32_t side_of(uint32_t player) { return signed_index(load<int8_t>(player + kPlayerSide)); }

uint32_t team_of(ContextPointer context, uint32_t player) {
    return load<uint32_t>(context.address + kCtxTeams + 4 * side_of(player));
}

// The side's 36-byte block of the match options.
uint32_t side_options(ContextPointer context, uint32_t player) {
    return load<uint32_t>(context.address + kCtxOptions) + kOptionsSides + kOptionsSideSize * side_of(player);
}

// A word of the side's pad mask row (the original multiplies with mul.l, leaving the product in MACL).
uint32_t pad_mask(ContextPointer context, uint32_t player, uint32_t offset) {
    const uint32_t list = load<uint32_t>(context.address + kCtxSideLists + 4 * side_of(player));
    return load<uint32_t>(kPadMasks + offset + multiply_32(kPadMaskRow, load<uint32_t>(list)));
}

bool pad_pressed(ContextPointer context, uint32_t player, uint32_t offset) {
    return (load<uint32_t>(context.address + kCtxPadWord) & pad_mask(context, player, offset)) != 0;
}

// Mode 1's result: whether the side's team code is one of a fixed set (code 37 only for players without flag
// 0x10). Codes outside 0..39 give 0.
bool team_code_marked(int8_t code, uint32_t player) {
    switch (signed_index(code)) {
    case 0: case 2: case 3: case 8: case 11: case 14: case 22: case 24: case 29: case 31: case 33: case 36: case 39:
        return true;
    case 37:
        return (load<uint8_t>(player + kPlayerFlags) & 0x10) == 0;
    default:
        return false;
    }
}

// The end of every step: drops the slot when the step decided without the aimed variant or the AI mode character
// is below 'K', then sets the AI state code.
void finish_step(uint32_t record, uint32_t ai) {
    const bool decidedUnaimed =
        load<uint32_t>(record + kRecordDecided) == 1 && load<uint32_t>(record + kRecordAimed) == 0;
    if (decidedUnaimed || load<uint8_t>(ai + kAiModeChar) < kModeCharFirst) {
        store<uint32_t>(record + kRecordWord64, 0);
        store<uint32_t>(record + kRecordWord56, 0);
        store<uint32_t>(record + kRecordAimMode, 0);
        store<uint8_t>(record + kRecordFlag9, 0);
        store<uint8_t>(record + kRecordLevelState, 0);
        call_game(kSetActionSlot, record, kDroppedSlot);
    }
    store<uint8_t>(ai + kAiStateCode, kStateAimed);
}

// The aimed variant without the pad: a new aim heading when the record needs a new target.
void pick_aim(uint32_t record, uint32_t player, uint32_t team, ContextPointer context, const GuestFrame& frame) {
    if (load<uint32_t>(record + kRecordDecided) != 0) return;
    if (call_game<int32_t>(kFollowNeedsRetarget, record) == 0) return;
    store<uint32_t>(record + kRecordDecided, 1);
    call_game(kScanNearestTwoSides, record, 0.0f);

    uint32_t mateNumber = load<uint32_t>(team_of(context, player) + kTeamMate);
    if (mateNumber == signed_index(load<int8_t>(player + kPlayerId)))
        mateNumber = load<uint32_t>(team_of(context, player) + kTeamMateAlt);
    const uint32_t mate = load<uint32_t>(context.address + kCtxPlayers + 4 * mateNumber);
    const uint32_t flags = call_game<uint32_t>(kClassifyPoint, team_of(context, player), load<float>(mate + kPlayerX),
                                               load<float>(mate + kPlayerZ));
    if ((flags & kClassifyFar) != 0) {
        const float opponentDistance =
            call_game<float>(kNearestOutfieldInHalf, signed_index(load<int8_t>(player + kPlayerOtherSide)),
                             frame[kLocalOtherNearest], load<float>(mate + kPlayerX), load<float>(mate + kPlayerZ));
        if (opponentDistance > kMateClearance) {
            const float dz = load<float>(mate + kPlayerZ) - load<float>(player + kPlayerZ);
            const float dx = load<float>(mate + kPlayerX) - load<float>(player + kPlayerX);
            const int16_t heading = static_cast<int16_t>(context_angle(context, dx, dz));
            const int16_t side = static_cast<int16_t>(static_cast<uint16_t>(heading) -
                                                      load<int16_t>(team + kTeamHeadingRef));
            store<uint32_t>(record + kRecordAimHeading,
                            load<uint32_t>(record + (side >= 0 ? kRecordLevelA : kRecordLevelB)));
            store<uint32_t>(record + kRecordAimMode, 2);
        }
    }
    if (load<uint32_t>(record + kRecordAimMode) == 0) {
        const uint32_t base = load<uint16_t>(team + kTeamLevel);
        float random;
        {
            const PushedWords keptBase{base};  // the original keeps the base on the stack across the call
            random = call_game<float>(kRandFloatAbs);
        }
        const uint32_t spread = op_ftrc((random - 0.5f) * kRandomSpread) & 0xFFFF;
        store<uint32_t>(record + kRecordAimHeading, spread + base);
        store<uint32_t>(record + kRecordAimMode, 1);
    }
}

// The aimed variant with the pad: the countdown, the HUD cues and the pad's choice of mode; then the pad moves the
// level.
void follow_pad(uint32_t record, uint32_t player, uint32_t action, ContextPointer context) {
    const auto countdown = [&] { return load<uint16_t>(record + kRecordCountdown); };
    if (countdown() == kCountdownCrowd) call_game(kGoalCrowdReaction, side_of(player));

    if (load<uint32_t>(record + kRecordAimMode) == 0) {
        if (game_mod(countdown(), kFramesPerSecond) == 0) {
            if (countdown() == kCountdownCard) call_game(kDrawCardFrame, side_of(player));
            const uint32_t marker = signed_index(load<int8_t>(team_of(context, player) + kTeamMarker));
            call_game(kDrawMinuteMarker, marker, static_cast<uint32_t>(countdown()));
        }
        if (countdown() < kCountdownKeep) store<uint8_t>(record + kRecordLevelState, kLevelKept);
        if (countdown() != 0) store<uint16_t>(record + kRecordCountdown, load<int16_t>(record + kRecordCountdown) - 1);
        if (load<uint8_t>(action + kActionKind) != kActionKindPad) return;

        const uint32_t padWord = load<uint32_t>(context.address + kCtxPadWord);
        const uint32_t row = kPadMasks + multiply_32(kPadMaskRow,
                                                     load<uint32_t>(load<uint32_t>(context.address + kCtxSideLists +
                                                                                   4 * side_of(player))));
        const bool pressed = (load<uint32_t>(row + kMaskModeOne) & padWord) != 0 ||
                             (load<uint32_t>(row + kMaskModeTwo) & padWord) != 0;
        if (pressed || load<int16_t>(record + kRecordCountdown) == 0) {
            // A press of the mode-one buttons, or the end of the countdown, gives mode 1; anything else mode 2.
            const bool modeTwo = load<int16_t>(record + kRecordCountdown) != 0 &&
                                 !pad_pressed(context, player, kMaskModeOne);
            store<uint32_t>(record + kRecordAimMode, modeTwo ? 2 : 1);
            store<uint32_t>(record + kRecordWord64, 1);
            store<uint16_t>(record + kRecordCountdown, 0);
            call_game(kClearPlayerCard);
            store<uint32_t>(record + kRecordDecided, 1);
        }
    }

    if (load<uint8_t>(action + kActionKind) != kActionKindPad) return;
    if (load<uint8_t>(action + kActionType) == kActionTypeOne) {
        if (pad_pressed(context, player, kMaskModeOne))
            store<uint32_t>(record + kRecordAimMode, 1);
        else if (pad_pressed(context, player, kMaskModeTwo))
            store<uint32_t>(record + kRecordAimMode, 2);
    }
    call_game(kStepPadLevel, record);
}

// The aimed variant: the target, the small shift of animation 691 near the goal posts, the aim and its result.
void step_aimed(uint32_t record, uint32_t player, uint32_t ai, uint32_t team, uint32_t action, ContextPointer context,
                const GuestFrame& frame) {
    const uint32_t state = load<uint32_t>(context.address + kCtxState);
    if (load<uint32_t>(state + kStateOwner) == signed_index(load<int8_t>(player + kPlayerId)) &&
        load<int32_t>(state + kStateClock) > kClockLimit) {
        store<uint32_t>(record + kRecordAimHeading, load<uint16_t>(team_of(context, player) + kTeamLevel));
        store<uint32_t>(record + kRecordAimMode, 1);
        store<uint32_t>(record + kRecordWord64, 1);
        store<uint16_t>(record + kRecordCountdown, 0);
        store<uint32_t>(record + kRecordDecided, 1);
    }

    if (load<int16_t>(player + kPlayerAnimation) == kShiftAnimation) {
        const float x = std::fabs(load<float>(player + kPlayerX));
        const float z = std::fabs(load<float>(player + kPlayerZ));
        if (x > kShiftXMin && kShiftXMax > x && z > kShiftZMin && kShiftZMax > z) {
            const math::SineCosine facing = math::fsca_sin_cos(load<uint32_t>(ai + kAiFacing));
            call_game(kShiftPosition, player, facing.sin * kShiftStep, facing.cos * kShiftStep);
        }
    }

    if (load<int8_t>(side_options(context, player) + kSidePadFlag) == 0)
        pick_aim(record, player, team, context, frame);
    else
        follow_pad(record, player, action, context);

    call_game(kPolarOffset16, load<uint32_t>(record + kRecordAimHeading), frame[kLocalAimX], frame[kLocalAimZ],
              load<float>(player + kPlayerX), load<float>(player + kPlayerZ), kAimRadius);
    call_game(kSteerToPoint, record, kTargetMode, load<uint32_t>(record + kRecordAimHeading),
              load<float>(frame[kLocalAimX]), load<float>(frame[kLocalAimZ]));

    if (load<uint32_t>(record + kRecordDecided) == 0 || load<uint32_t>(record + kRecordAimMode) == 0) return;
    if (load<uint32_t>(record + kRecordAimMode) == 1) {
        const int8_t code = load<int8_t>(side_options(context, player) + kSideTeamCode);
        store<uint8_t>(record + kRecordResult, team_code_marked(code, player) ? 1 : 0);
    } else {
        const float distance = call_game<float>(kNearestOutfieldInHalf, side_of(player), frame[kLocalOwnNearest],
                                                load<float>(frame[kLocalAimX]), load<float>(frame[kLocalAimZ]));
        store<uint8_t>(record + kRecordResult, kAimRadius > distance ? 3 : 2);
    }
}

}  // namespace

void slot8_step(uint32_t record, ContextPointer context) {
    const SavedMacl savedMacl;  // the original saves MACL around its multiplications
    const GuestFrame frame(kFrameBytes);
    const uint32_t player = load<uint32_t>(record + kRecordPlayer);
    const uint32_t ai = load<uint32_t>(record + kRecordAi);
    const uint32_t team = team_of(context, player);  // read once; later reads of the team table re-read it
    const uint32_t action = load<uint32_t>(ai + kAiAction);

    if (load<int8_t>(ai + kAiByte741) == 0 || load<uint8_t>(action + kActionType) != kActionTypeHeld) {
        if (load<uint8_t>(record + kRecordPhase) != kPhaseSetUp) {
            store<uint8_t>(record + kRecordPhase, kPhaseSetUp);
            store<uint8_t>(record + kRecordActive, 1);
            store<uint32_t>(record + kRecordAimHeading, load<uint16_t>(team + kTeamLevel));
            if (load<uint32_t>(record + kRecordAimed) != 0) {
                call_game(kSetTargetPos, ai, kTargetMode, load<uint32_t>(record + kRecordAimHeading), 0.0f, 0.0f);
            } else {
                const uint32_t heading = load<uint32_t>(ai + kAiTargetHeading);
                const uint32_t ball = load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldBall);
                call_game(kSetTargetPos, ai, kTargetMode, heading, load<float>(ball + kBallX),
                          load<float>(ball + kBallZ));
            }
        }
        if (load<uint8_t>(action + kActionType) != kActionTypeHeld) store<uint8_t>(record + kRecordByte34, 0);
    }

    if (load<int8_t>(record + kRecordActive) != 0) {
        if (load<uint32_t>(record + kRecordAimed) != 0) {
            step_aimed(record, player, ai, team, action, context, frame);
        } else {
            // Without the aimed variant the record only tries the event track sample.
            store<uint8_t>(record + kRecordSpecialId, call_game<uint32_t>(kSpecialIdInRange, player));
            const bool special = load<int8_t>(record + kRecordSpecialId) != 0;
            if (load<uint8_t>(action + kActionType) != kActionTypeHeld || special) {
                if (load<int8_t>(record + kRecordClipPending) != 0) {
                    store<uint8_t>(record + kRecordClipPending, 0);
                    call_game(kStartStateClip, player);
                }
                if (load<uint8_t>(action + kActionKind) == kActionKindTrack ||
                    load<int8_t>(record + kRecordSpecialId) != 0) {
                    if (call_game<int32_t>(kFollowTrackSampleTry, record) != 0) {
                        store<uint8_t>(record + kRecordTrackFollowed, 1);
                        call_game(kSetActionSlot, record, kTrackSlot);
                    }
                } else {
                    store<uint32_t>(record + kRecordDecided, 1);
                }
            }
        }
    }
    finish_step(record, ai);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C09F910, ai_slot8_step, game::player::slot8_step)
