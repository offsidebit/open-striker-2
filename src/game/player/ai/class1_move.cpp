// The end of a class-1 move of an AI-driven player: the move code of the AI move record selects how the ball action
// starts (generic, turned, with a turn, second motion row, a kick record or a pair launch), the event ring is
// launched with the move's heading, the move's sound is played, and the player's per-move state is cleared.
#include <cstring>

#include "abi.h"
#include "guest.h"
#include "player/context.h"
#include "player/zones/planar.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kClearStateBlock = 0x0C0657DC;      // player_clear_state_block(block)
constexpr uint32_t kStartMoveProbe = 0x0C066FB2;       // ai_start_move_probe_target(player, descriptor)
constexpr uint32_t kRestartRingAtMidpoint = 0x0C067570;  // match_restart_ring_at_midpoint(move, player)
constexpr uint32_t kPlaceFromEntity = 0x0C06B488;      // player_place_from_entity(move, player, code, flags, x, y)
constexpr uint32_t kFaceSelected = 0x0C06D42A;         // ai_face_selected(player)
constexpr uint32_t kActionFactor = 0x0C06E6E4;         // ai_action_factor(move, player) -> float
constexpr uint32_t kReleaseModeFlag = 0x0C0702D4;      // ai_release_mode_flag(player, flag)
constexpr uint32_t kActionCodeShift = 0x0C07096C;      // action_code_shift(code) -> code or 0
constexpr uint32_t kRingBeginAtPoint = 0x0C070C16;     // match_ring_begin_at_point(world, x, y, z)
constexpr uint32_t kRingLaunch = 0x0C070FA8;           // match_ring_launch(world, id, heading, pitch, speed, y, z)
constexpr uint32_t kQueueAHeadValue1 = 0x0C07122A;     // match_queue_a_head_value1(world) -> float
constexpr uint32_t kQueueAHeadValue2 = 0x0C07124C;     // match_queue_a_head_value2(world) -> float
constexpr uint32_t kOutsideWindow = 0x0C072030;        // match_position_outside_window(world, side) -> int
constexpr uint32_t kClearPendingUnless = 0x0C096EA0;   // ai_clear_pending_unless(pairs, id)
constexpr uint32_t kSetPending = 0x0C096EEA;           // ai_set_pending(pairs, id, frames)
constexpr uint32_t kPairLaunchAim = 0x0C0A3AC4;        // ai_pair_launch_aim(controller, &heading, &pitch, &speed)
constexpr uint32_t kMarkPassCandidates = 0x0C0A48AE;   // ai_mark_pass_candidates(player, value, flag)
constexpr uint32_t kResetSubRecords = 0x0C0AD7DE;      // ai_record_reset_entries(ball action)
constexpr uint32_t kStartActionGeneric = 0x0C0AD808;   // ball_start_action_generic(ball action, player, mode)
constexpr uint32_t kStartActionWithTurn = 0x0C0B0094;  // ball_start_action_with_turn(ball action, player, mode)
constexpr uint32_t kStartActionTurned = 0x0C0B039C;    // ball_start_action_turned(ball action, player, mode)
constexpr uint32_t kStartSecondMotionRow = 0x0C0B0570;  // player_start_second_motion_row(ball action, player, mode)
constexpr uint32_t kClearStateFlags = 0x0C0F5824;      // player_clear_state_flags(kick)
constexpr uint32_t kKickRecordUpdate = 0x0C0F72E8;     // player_kick_record_update(kick, player)
constexpr uint32_t kKickPrepare = 0x0C0F77C0;          // player_kick_aim_heading(kick, player)
constexpr uint32_t kKickAim = 0x0C0F86FC;              // player_kick_adjust_flight(kick, player, 0)
constexpr uint32_t kKickSteering = 0x0C0F8DD8;         // kick_steering(kick, player)
constexpr uint32_t kReadAngleSigned = 0x0C10996E;      // math_read_angle_signed(x, y) -> folded angle
constexpr uint32_t kPlaySound = 0x0C11603E;            // snd_play_se_command_2(id)

constexpr uint32_t kSoundState = 0x0C2E208C;  // pointer to a sound state record (+12 mode, +16 value)
constexpr uint32_t kSoundFlag = 0x0C2855CC;   // word: 1 suppresses the special sound of move 17

constexpr uint32_t kNone = 0xFFFFFFFE;  // -2

// Context words.
constexpr uint32_t kCtxWorld = 0x04, kCtxPairRecord = 0x08, kCtxKick = 0x10, kCtxBallAction = 0x14;
constexpr uint32_t kCtxControllers = 0x54;  // inline array of the two sides' controller records

// The AI move record (first argument).
constexpr uint32_t kMoveDescriptor = 0;     // pointer: the action descriptor
constexpr uint32_t kMoveHeadingOut = 24;    // word: the heading the move ended with
constexpr uint32_t kMoveHeading = 32;       // word
constexpr uint32_t kMoveAltHeading = 52;    // word: the base heading of move 10
constexpr uint32_t kMoveFlag113 = 113, kMoveFlag126 = 126, kMoveFlag128 = 128;  // bytes
constexpr uint32_t kMoveCode = 138;         // u8
constexpr uint32_t kMoveHeadingOffset = 172;  // s16
constexpr uint32_t kMoveStateBlock = 276;   // 13 words cleared at the end
constexpr uint32_t kMoveReach = 328;        // float

// The action descriptor.
constexpr uint32_t kDescId = 0;             // word
constexpr uint32_t kDescSound = 20;         // word: sound effect id
constexpr uint32_t kDescPassValue = 100;
constexpr uint32_t kDescSpeed = 128;        // float
constexpr uint32_t kDescPitch = 132;        // word
constexpr uint32_t kDescTurn = 136;         // word: added to the heading (negated for a mirrored player)
constexpr uint32_t kDescY = 140, kDescZ = 144;  // floats

// The player record (second argument).
constexpr uint32_t kPlayerId = 12;          // s8
constexpr uint32_t kPlayerKind = 13;        // s8
constexpr uint32_t kPlayerSide = 14;        // s8
constexpr uint32_t kPlayerFlags = 24;       // word: bit 1 mirrors the move
constexpr uint32_t kPlayerAnimation = 68;   // s16
constexpr uint32_t kPlayerStatus = 83;      // s8: bit 2 plays sound 129, 0x80 a modified kick, 0x84 sound 263
constexpr uint32_t kPlayerReach = 1184, kPlayerLift = 1192;  // floats
constexpr uint32_t kPlayerAi = 3328;        // pointer: the AI record

// The AI record.
constexpr uint32_t kAiMode24 = 24;          // u8
constexpr uint32_t kAiMode28 = 28;          // word
constexpr uint32_t kAiFlag185 = 185;        // s8
constexpr uint32_t kAiFlag236 = 236;        // u8
constexpr uint32_t kAiAimA = 456, kAiAimB = 460;  // floats: a point to aim at

// The ball action record (context +0x14).
constexpr uint32_t kBallPassA = 88, kBallPassB = 92;  // floats: the pass point
constexpr uint32_t kBallHeight = 96;        // float
constexpr uint32_t kBallSpeed = 140;        // float
constexpr uint32_t kBallPitch = 144, kBallHeading = 148;  // words
constexpr uint32_t kBallZ = 152, kBallY = 156;  // floats
constexpr uint32_t kBallLaunched = 168;     // word
constexpr uint32_t kBallFlag268 = 268;      // s8
constexpr uint32_t kBallFlag276 = 276;      // word
constexpr uint32_t kBallFlag312 = 312;      // word

// The kick record (context +0x10).
constexpr uint32_t kKickFlag12 = 12, kKickTarget = 16, kKickTargetCopy = 20, kKickShooter = 28;  // words
constexpr uint32_t kKickHeading = 40, kKickPitch = 44;  // words
constexpr uint32_t kKickSpeed = 52, kKickY = 60, kKickZ = 56;  // floats

// The pair record (context +0x08).
constexpr uint32_t kPairPlayerA = 60, kPairPlayerC = 76;  // words: player ids
constexpr uint32_t kPairFlag156 = 156;      // u8
constexpr uint32_t kPairFlags = 160;        // word: bit 2 asks to clear the pending request

// The world record, the ball record and others.
constexpr uint32_t kWorldMode = 0;          // s8: 2 ends the move at once
constexpr uint32_t kWorldBall = 14488;      // pointer: the ball record (x +8, y +12, z +16, velocity +20/+24)
constexpr uint32_t kWorldOwner = 14504;     // word: id of the player owning the ball
constexpr uint32_t kWorldFlag15505 = 15505;  // u8
constexpr uint32_t kBallX = 8, kBallPosY = 12, kBallPosZ = 16, kBallVelocityA = 20, kBallVelocityB = 24;
constexpr uint32_t kTeamTarget = 776, kTeamReceiver = 796;  // words of a team record: player ids
constexpr uint32_t kControllerFlag36 = 36;  // word of a controller record
constexpr uint32_t kOptionsSide35 = 35;     // u8 of the options record: a side, 255 for none
constexpr uint32_t kControlEvent = 10;      // s8 of the control record

constexpr int32_t kPlayerCount = 22;
constexpr int16_t kAnimationKeepA = 506, kAnimationKeepB = 397;  // animations that keep the AI's +236 flag

const float kKickScale = 0x1.666666p-1f;       // 0.7 (0x3F333333)
const float kClampedKickScale = 0.5f;
const float kHighBall = 12.0f, kVeryHighBall = 25.0f;
const float kLiftBonus = 11.0f;
const float kSpeedFactor = 0x1.ccccccp-2f;     // 0.45 (0x3EE66666)
const float kMinSpeed = 0x1.79c71ap+3f;        // 11.805554 (0x413CE38D)
const float kAimedZ = -2.5f;
const float kFastAnimationScale = 1.5f, kSlowAnimationScale = 0x1.999998p-1f;  // 0.79999995 (0x3F4CCCCC)
const float kTouchlineZ = 31.5f;
const float kThrowSpeed = 0x1.dffffep+2f;      // 7.4999995 (0x40EFFFFF)
const float kHeaderSpeed = 0x1.638e36p+1f;     // 2.7777774 (0x4031C71B)

uint32_t float_bits(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

}  // namespace

// ai_finish_class1_move(move, player): finishes the class-1 move of the AI move record `move` for `player`; returns
// 1 when it did, 0 when the world is in mode 2 or the move's reach (+328) exceeds the player's (+1184). Starts the
// ball action and launches the event ring by move code (+138), plays the move's sound and clears the per-move state
// (+113, +276 block, the AI flags +236 of all players not in animation 506/397), then stores the heading at +24.
// The game meaning of most move codes is not known; the comments name what each one calls.
int32_t finish_class1_move(uint32_t move, uint32_t player, ContextPointer context) {
    // Saved r8..r13 (24), fr15 (4), pr (4), then 36 bytes of locals.
    constexpr uint32_t kFrameBytes = 24 + 4 + 4 + 36;
    constexpr uint32_t kLocalAimHeading = 8, kLocalAimPitch = 12, kLocalAimSpeed = 16;  // ai_pair_launch_aim's results
    const GuestFrame frame(kFrameBytes);
    const uint32_t ctx = context.address;

    auto world = [&] { return context_word(context, kCtxWorld); };
    auto pairs = [&] { return context_word(context, kCtxPairRecord); };
    auto kick = [&] { return context_word(context, kCtxKick); };
    auto ball_action = [&] { return context_word(context, kCtxBallAction); };
    auto descriptor = [&] { return load<uint32_t>(move + kMoveDescriptor); };
    auto code = [&] { return load<uint8_t>(move + kMoveCode); };
    auto id = [&] { return static_cast<uint32_t>(load<int8_t>(player + kPlayerId)); };
    auto side = [&] { return static_cast<uint32_t>(load<int8_t>(player + kPlayerSide)); };
    auto team = [&](uint32_t index) { return load<uint32_t>(ctx + kCtxTeams + 4 * index); };
    auto player_record = [&](uint32_t number) { return load<uint32_t>(ctx + kCtxPlayers + 4 * number); };
    auto status = [&] { return load<int8_t>(player + kPlayerStatus); };
    auto mirrored = [&] { return ((load<uint32_t>(player + kPlayerFlags) >> 1) & 1) != 0; };
    auto turn = [&] {
        const uint32_t offset = load<uint32_t>(descriptor() + kDescTurn);
        return mirrored() ? 0u - offset : offset;
    };

    auto probe = [&] { call_game<void>(kStartMoveProbe, player, descriptor()); };
    auto launch = [&](uint32_t heading, uint32_t pitch, float speed, float y, float z) {
        call_game<void>(kRingLaunch, world(), id(), heading, pitch, speed, y, z);
    };
    // The ring launched with the ball action record's own heading, pitch, speed and point.
    auto launch_from_ball = [&] {
        const uint32_t action = ball_action();
        launch(load<uint32_t>(action + kBallHeading), load<uint32_t>(action + kBallPitch),
               load<float>(action + kBallSpeed), load<float>(action + kBallY), load<float>(action + kBallZ));
    };
    auto mark_launched = [&] { store<uint32_t>(ball_action() + kBallLaunched, 1); };
    auto play_move_sound = [&] { call_game<void>(kPlaySound, load<uint32_t>(descriptor() + kDescSound)); };
    // Places the player for the shifted action code at height reach + lift (plus kLiftBonus when asked).
    auto place = [&](uint32_t shifted, bool withBonus) {
        const float lift = load<float>(player + kPlayerLift);
        const float height = load<float>(player + kPlayerReach) + lift;
        call_game<void>(kPlaceFromEntity, move, player, shifted, load<uint32_t>(player + kPlayerFlags) | 4,
                        withBonus ? height + kLiftBonus : height, lift);
    };
    auto claim_pair = [&] {
        if (load<uint32_t>(pairs() + kPairPlayerA) != id()) store<uint32_t>(pairs() + kPairPlayerC, id());
        if (load<int8_t>(move + kMoveFlag128) == 0) store<uint8_t>(move + kMoveFlag128, 1);
    };
    // The kick moves end alike: sound 263 for a special player status, else the move's; then the kick record notes
    // the shot and is reset.
    auto finish_kick = [&] {
        if (status() & 0x84) {
            call_game<void>(kPlaySound, 263u);
        } else {
            play_move_sound();
        }
        store<uint32_t>(kick() + kKickFlag12, 1);
        store<uint32_t>(kick() + kKickTargetCopy, load<uint32_t>(kick() + kKickTarget));
        store<uint32_t>(kick() + kKickShooter, id());
        call_game<void>(kClearStateFlags, kick());
    };
    auto launch_kick = [&](uint32_t pitch, float speed) {
        const uint32_t record = kick();
        launch(load<uint32_t>(record + kKickHeading), pitch, speed, load<float>(record + kKickY),
               load<float>(record + kKickZ));
    };
    // A quarter more pitch (rounded toward zero, as the original's shifts do).
    auto boosted = [](uint32_t pitch) {
        const int32_t value = static_cast<int32_t>(pitch);
        return static_cast<uint32_t>(value + value / 4);
    };

    if (load<int8_t>(world() + kWorldMode) == 2) return 0;
    uint32_t heading = (load<uint32_t>(move + kMoveHeading) + load<int16_t>(move + kMoveHeadingOffset)) & 0xFFFF;
    heading = (turn() + heading) & 0xFFFF;
    if (load<float>(move + kMoveReach) > load<float>(player + kPlayerReach)) return 0;

    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    if ((load<uint32_t>(pairs() + kPairFlags) & 4) == 4) call_game<void>(kClearPendingUnless, pairs(), id());
    if (load<int8_t>(ai + kAiFlag185) == 1) store<uint8_t>(ai + kAiFlag185, 0);
    call_game<void>(kResetSubRecords, ball_action());
    call_game<void>(kMarkPassCandidates, player, load<uint32_t>(descriptor() + kDescPassValue), 1u);

    switch (code()) {
        case 4:
            if ((status() & 0x80) != 0 && load<uint32_t>(world() + kWorldOwner) != id()) {
                call_game<void>(kResetSubRecords, ball_action());
                break;
            }
            [[fallthrough]];
        case 11:
        case 58:
            call_game<void>(kStartActionGeneric, ball_action(), player, 2u);
            probe();
            if (load<float>(ball_action() + kBallHeight) > kHighBall) {
                const uint32_t shifted =
                    call_game<uint32_t>(kActionCodeShift, load<int16_t>(player + kPlayerAnimation));
                if (shifted != 0) place(shifted, false);
            }
            launch_from_ball();
            mark_launched();
            play_move_sound();
            break;
        case 5:
        case 12:
        case 60:
        case 25: {
            call_game<void>(kStartActionGeneric, ball_action(), player, 2u);
            probe();
            store<int8_t>(ball_action() + kBallFlag268, -2);
            const uint32_t action = ball_action();
            if (load<float>(action + kBallHeight) > kVeryHighBall && load<uint32_t>(action + kBallFlag312) == 0) {
                constexpr uint32_t kHighShift = 141;
                const uint32_t shifted =
                    call_game<uint32_t>(kActionCodeShift, load<int16_t>(player + kPlayerAnimation));
                if (shifted == kHighShift) {
                    place(shifted, true);
                } else if (shifted != 0) {
                    place(shifted, false);
                }
            }
            launch_from_ball();
            mark_launched();
            play_move_sound();
            break;
        }
        case 57:
        case 59: {
            constexpr int32_t kFirstAimedId = 886, kLastAimedId = 895;
            const int32_t descId = static_cast<int32_t>(load<uint32_t>(descriptor() + kDescId));
            if (descId >= kFirstAimedId && descId <= kLastAimedId) {
                // Aimed along the ball's velocity: pitch from its angle, speed 0.45 of its planar speed (at least
                // 11.81); the pitch is kept within 2048..10240 (an angle beyond is replaced by its negation if larger).
                constexpr int32_t kPitchBase = 3072, kPitchMin = 2048, kPitchMax = 10240;
                const uint32_t ballA = load<uint32_t>(world() + kWorldBall);
                const int32_t angle = call_game<int32_t>(kReadAngleSigned, load<float>(ballA + kBallVelocityB),
                                                         load<float>(ballA + kBallVelocityA));
                int32_t pitch = kPitchBase - angle;
                const uint32_t ballB = load<uint32_t>(world() + kWorldBall);
                float speed =
                    planar_distance(load<float>(ballB + kBallVelocityB), load<float>(ballB + kBallVelocityA)) *
                    kSpeedFactor;
                if (kMinSpeed > speed) speed = kMinSpeed;
                if (pitch > kPitchMax) {
                    pitch = -angle > kPitchMax ? -angle : kPitchMax;
                } else if (pitch < kPitchMin) {
                    pitch = kPitchMin;
                }
                probe();
                launch(heading, static_cast<uint32_t>(pitch), speed, load<float>(descriptor() + kDescY), kAimedZ);
            } else {
                call_game<void>(kStartActionGeneric, ball_action(), player, 2u);
                probe();
                launch_from_ball();
                mark_launched();
            }
            play_move_sound();
            break;
        }
        case 49:
        case 48:
        case 44:
            call_game<void>(kStartActionGeneric, ball_action(), player, 2u);
            probe();
            launch_from_ball();
            mark_launched();
            play_move_sound();
            break;
        case 43:
            probe();
            call_game<void>(kStartActionTurned, ball_action(), player, 2u);
            launch_from_ball();
            mark_launched();
            play_move_sound();
            break;
        case 39:
        case 38:
            probe();
            call_game<void>(kStartActionWithTurn, ball_action(), player, 2u);
            launch_from_ball();
            mark_launched();
            play_move_sound();
            break;
        case 31:
            probe();
            call_game<void>(kStartSecondMotionRow, ball_action(), player, 1u);
            launch_from_ball();
            mark_launched();
            play_move_sound();
            store<int8_t>(ball_action() + kBallFlag268, -2);
            if (load<int8_t>(context_word(context, kCtxControlRecord) + kControlEvent) != 0) {
                // A set piece: it is over; the receiver of the player's team aims at the ball action's pass point.
                constexpr uint32_t kPendingFrames = 300;
                store<int8_t>(context_word(context, kCtxControlRecord) + kControlEvent, 0);
                store<uint8_t>(pairs() + kPairFlag156, 1);
                call_game<void>(kSetPending, pairs(), id(), kPendingFrames);
                const uint32_t receiver =
                    load<uint32_t>(player_record(load<uint32_t>(team(side()) + kTeamReceiver)) + kPlayerAi);
                store<float>(receiver + kAiAimB, load<float>(ball_action() + kBallPassB));
                store<float>(receiver + kAiAimA, load<float>(ball_action() + kBallPassA));
            }
            break;
        case 8:
        case 7: {
            claim_pair();
            probe();
            if (status() & 4) call_game<void>(kPlaySound, 129u);
            const uint32_t desc = descriptor();
            launch(heading, load<uint32_t>(desc + kDescPitch), load<float>(desc + kDescSpeed),
                   load<float>(desc + kDescY), load<float>(desc + kDescZ));
            break;
        }
        case 9: {
            probe();
            float speed = load<float>(descriptor() + kDescSpeed);
            if (load<uint8_t>(ai + kAiMode24) == 1) {
                const int16_t animation = load<int16_t>(player + kPlayerAnimation);
                if (animation == 352 || animation == 353 || animation == 354) {
                    speed = speed * kFastAnimationScale;
                } else if (animation == 355 || animation == 356 || animation == 357 || animation == 358) {
                    speed = speed * kSlowAnimationScale;
                }
            }
            const uint32_t desc = descriptor();
            launch(heading, load<uint32_t>(desc + kDescPitch), speed, load<float>(desc + kDescY),
                   load<float>(desc + kDescZ));
            play_move_sound();
            break;
        }
        case 6:
            claim_pair();
            call_game<void>(kFaceSelected, player);
            break;
        case 10: {
            heading = (load<uint32_t>(move + kMoveAltHeading) + turn()) & 0xFFFF;
            claim_pair();
            probe();
            const uint32_t kickRecord = kick();
            uint32_t desc;
            float speed;
            if (load<uint32_t>(kickRecord) == 1 && load<uint32_t>(kickRecord + 4) == 1) {
                desc = descriptor();
                speed = load<float>(desc + kDescSpeed) * 1.0f;  // the original multiplies by 1.0 (fldi1)
            } else {
                if (status() & 4) call_game<void>(kPlaySound, 129u);
                desc = descriptor();
                speed = load<float>(desc + kDescSpeed);
            }
            launch(heading, load<uint32_t>(desc + kDescPitch), speed, load<float>(desc + kDescY),
                   load<float>(desc + kDescZ));
            play_move_sound();
            break;
        }
        case 15: {
            if (load<uint32_t>(pairs() + kPairPlayerA) != kNone) {
                call_game<void>(kReleaseModeFlag, player_record(load<uint32_t>(pairs() + kPairPlayerA)), 1u);
            }
            if (load<uint32_t>(ball_action() + kBallFlag276) == 1 &&
                load<uint32_t>(team(side()) + kTeamTarget) == id() &&
                call_game<uint32_t>(kOutsideWindow, world(), side()) == 0) {
                store<uint32_t>(ball_action() + kBallFlag276, 0);
            }
            if (load<int8_t>(move + kMoveFlag126) == 1) store<uint8_t>(move + kMoveFlag126, 0);
            const uint32_t worldRecord = world();
            const uint32_t ballRecord = load<uint32_t>(worldRecord + kWorldBall);
            call_game<void>(kRingBeginAtPoint, worldRecord, load<float>(ballRecord + kBallX),
                            load<float>(ballRecord + kBallPosY), load<float>(ballRecord + kBallPosZ));
            // Throw-in actions (ids 525..536): near a touchline (|z| > 31.5) a heading within a 4096 window short of
            // the quarter turn facing away from it snaps onto that quarter turn.
            constexpr uint32_t kFirstThrowId = 525, kThrowIds = 12;
            if (load<uint32_t>(descriptor() + kDescId) - kFirstThrowId < kThrowIds) {
                constexpr int32_t kQuarter = 16383, kThreeQuarters = 49151;
                const int32_t value = static_cast<int32_t>(heading);
                if (load<float>(load<uint32_t>(world() + kWorldBall) + kBallPosZ) > kTouchlineZ) {
                    if (value < kThreeQuarters && value > 45055) {
                        heading = kThreeQuarters;
                    } else if (value > kQuarter && value < 20479) {
                        heading = kQuarter;
                    }
                } else if (-kTouchlineZ > load<float>(load<uint32_t>(world() + kWorldBall) + kBallPosZ)) {
                    if (value > kThreeQuarters && value < 53247) {
                        heading = kThreeQuarters;
                    } else if (value < kQuarter && value > 12287) {
                        heading = kQuarter;
                    }
                }
            }
            const uint32_t desc = descriptor();
            launch(heading, load<uint32_t>(desc + kDescPitch), kThrowSpeed, load<float>(desc + kDescY),
                   load<float>(desc + kDescZ));
            break;
        }
        case 17: {
            probe();
            const int16_t animation = load<int16_t>(player + kPlayerAnimation);
            if (load<uint32_t>(ai + kAiMode28) == 3 && animation >= 332 &&
                load<int16_t>(player + kPlayerAnimation) <= 335) {
                constexpr uint32_t kHeaderPitch = 12288;
                const uint32_t desc = descriptor();
                launch(heading, kHeaderPitch, kHeaderSpeed, load<float>(desc + kDescY), load<float>(desc + kDescZ));
                store<uint8_t>(world() + kWorldFlag15505, 1);
            } else {
                const uint32_t desc = descriptor();
                const float z = load<float>(desc + kDescZ);
                const float y = load<float>(desc + kDescY);
                float factor;
                {
                    // The original keeps z and y pushed on the stack across the call.
                    const PushedWords pushed{float_bits(z), float_bits(y)};
                    factor = call_game<float>(kActionFactor, move, player);
                }
                launch(heading, load<uint32_t>(descriptor() + kDescPitch), factor, y, z);
            }
            // Sound 273 for a kind-9 player of the options' side (unless suppressed), else the move's.
            constexpr uint8_t kNoSide = 255;
            const uint8_t optionsSide = load<uint8_t>(context_word(context, kCtxOptions) + kOptionsSide35);
            if (optionsSide != kNoSide && optionsSide == side() && load<int8_t>(player + kPlayerKind) == 9 &&
                load<uint32_t>(kSoundFlag) != 1) {
                call_game<void>(kPlaySound, 273u);
            } else {
                play_move_sound();
            }
            break;
        }
        case 28:
        case 27: {
            probe();
            call_game<void>(kKickPrepare, kick(), player);
            if (load<uint32_t>(kick() + kKickTarget) == kNone) call_game<void>(kKickRecordUpdate, kick(), player);
            call_game<void>(kKickAim, kick(), player, 0u);
            const uint32_t record = kick();
            float speed = load<float>(record + kKickSpeed);
            uint32_t pitch = load<uint32_t>(record + kKickPitch);
            if (status() & 0x80) {
                pitch = boosted(pitch);
                speed = speed * kKickScale;
            }
            launch_kick(pitch, speed);
            finish_kick();
            break;
        }
        case 50:
        case 54:
        case 61:
        case 62: {
            probe();
            call_game<void>(kKickPrepare, kick(), player);
            if (load<uint32_t>(kick() + kKickTarget) == kNone || code() == 62 || code() == 61) {
                call_game<void>(kKickRecordUpdate, kick(), player);
            }
            if (code() == 50) call_game<void>(kKickSteering, kick(), player);
            const uint32_t record = kick();
            float speed = load<float>(record + kKickSpeed);
            uint32_t pitch = load<uint32_t>(record + kKickPitch);
            if (status() & 0x80) {
                const uint8_t kind = code();
                if (kind == 50 || kind == 54) {
                    pitch = boosted(pitch);
                    speed = speed * kKickScale;
                } else {
                    // The pitch is negated and kept within +-2730.
                    constexpr int32_t kPitchLimit = 2730;
                    const int32_t negated = -static_cast<int32_t>(pitch);
                    pitch = static_cast<uint32_t>(negated < -kPitchLimit  ? -kPitchLimit
                                                  : negated > kPitchLimit ? kPitchLimit
                                                                          : negated);
                    speed = speed * kClampedKickScale;
                }
            }
            launch_kick(pitch, speed);
            finish_kick();
            break;
        }
        case 77:
        case 78: {
            const uint32_t controller = load<uint32_t>(ctx + kCtxControllers + 4 * side());
            store<uint32_t>(controller + kControllerFlag36, 1);
            call_game<void>(kRestartRingAtMidpoint, move, player);
            play_move_sound();
            store<uint32_t>(load<uint32_t>(kSoundState) + 12, 3);
            store<uint32_t>(load<uint32_t>(kSoundState) + 16, 15);
            break;
        }
        case 79: {
            const uint32_t controller = load<uint32_t>(ctx + kCtxControllers + 4 * side());
            call_game<void>(kPairLaunchAim, controller, frame[kLocalAimHeading], frame[kLocalAimPitch],
                            frame[kLocalAimSpeed]);
            probe();
            const float first = call_game<float>(kQueueAHeadValue1, world());
            float second;
            {
                // The original keeps the first value pushed on the stack across the second call.
                const PushedWords pushed{float_bits(first)};
                second = call_game<float>(kQueueAHeadValue2, world());
            }
            launch(static_cast<uint16_t>(load<int16_t>(frame[kLocalAimHeading])),
                   static_cast<uint16_t>(load<int16_t>(frame[kLocalAimPitch])), load<float>(frame[kLocalAimSpeed]),
                   second, first);
            play_move_sound();
            store<uint32_t>(load<uint32_t>(kSoundState) + 12, 2);
            store<uint32_t>(load<uint32_t>(kSoundState) + 16, 15);
            break;
        }
        default: break;
    }

    store<uint8_t>(move + kMoveFlag113, 0);
    call_game<void>(kClearStateBlock, move + kMoveStateBlock);
    store<uint8_t>(ai + kAiFlag236, 0);
    for (int32_t number = 0; number < kPlayerCount; ++number) {
        const int16_t animation = load<int16_t>(player_record(number) + kPlayerAnimation);
        if (animation != kAnimationKeepA && animation != kAnimationKeepB) {
            store<uint8_t>(load<uint32_t>(player_record(number) + kPlayerAi) + kAiFlag236, 0);
        }
    }
    store<uint32_t>(move + kMoveHeadingOut, heading);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06DA14, ai_finish_class1_move, game::player::finish_class1_move)
