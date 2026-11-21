// ai_pair_launch_general: the general pair handler of ai_scan_pairs (record posture +138 not 15/16). After a series
// of vetoes it launches the ball on a new flight from the player: a heading, a pitch angle and a speed chosen from
// the pair kind, the record's posture and action, the ball's current flight and the player's own motion; then it
// restarts the flight ring at the pair's kick point, marks the pass candidates and plays the kick sound.
//
// The ring (context +4) is the ball's flight: its current sample (+14488) carries a heading halfword (+6), the speed
// (+20) and the vertical speed (+24) - meanings inferred from the use made of them here.
//
// Register state: the original keeps its working values in r8..r13 and fr12..fr15 (saved and restored) and builds
// a matrix in XMTRX that it leaves behind; the matrix is rebuilt here exactly. Each callee reads only the arguments
// passed to it (bank-aware liveness): match_ring_launch fr4..fr6, match_ring_begin_at_point fr4..fr6,
// math_read_angle_signed and the context angle routine fr4/fr5; the others integer arguments, r14 and stack
// words. None reaches ai_pipeline_apply_action. The fr4 the original loads before ai_pair_launch_aim (9.14) is not
// read by it.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "math/current_matrix.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kEventGetXz = 0x0C070F2E;        // match_event_get_xz(ring, index, &x, &z)
constexpr uint32_t kPairMidpoint3 = 0x0C07BCC0;     // ai_pair_midpoint3(player, part, &x, &y, &z (stack))
constexpr uint32_t kQueueHeadValue2 = 0x0C07124C;   // match_queue_a_head_value2(ring) -> float
constexpr uint32_t kQueueHeadValue1 = 0x0C07122A;   // match_queue_a_head_value1(ring) -> float
constexpr uint32_t kLaunchAim = 0x0C0A3AC4;         // ai_pair_launch_aim(side record, &heading, &pitch, &speed)
constexpr uint32_t kReadAngleSigned = 0x0C10996E;   // math_read_angle_signed(x, y) -> angle folded to +-90 degrees
constexpr uint32_t kPlaySound = 0x0C11603E;         // snd_play_se_a(id)
constexpr uint32_t kActionChain = 0x0C06FAF4;       // ai_check_action_chain(record, player, chain, level)
constexpr uint32_t kPairMetric = 0x0C07BD40;        // player_pair_metric(player, pair, &out)
constexpr uint32_t kPairMidpoint = 0x0C07BD98;      // ai_pair_midpoint(player, pair, &x, &z)
constexpr uint32_t kRingBeginAtPoint = 0x0C070C16;  // match_ring_begin_at_point(ring, x, y, z)
constexpr uint32_t kMarkPassCandidates = 0x0C0A48AE;  // ai_mark_pass_candidates(player, pair, 0)
constexpr uint32_t kRingLaunch = 0x0C070FA8;        // match_ring_launch(ring, index, heading, pitch, speed, a, b)
constexpr uint32_t kClearPendingUnless = 0x0C096EA0;  // ai_clear_pending_unless(state, index)
constexpr uint32_t kOutsideWindow = 0x0C072030;     // match_position_outside_window(ring, side)
constexpr uint32_t kResetSubRecords = 0x0C0AD7DE;   // ai_reset_sub_records(record)
constexpr uint32_t kClearPlayerFlags = 0x0C06F712;  // ai_clear_player_flags()

// Context words.
constexpr uint32_t kCtxRing = 4, kCtxState = 8, kCtxOptions = 12, kCtxSubRecords = 20, kCtxTeams = 40;
constexpr uint32_t kCtxTeamRecords = 76, kCtxSideRecords = 84, kCtxPlayers = 196;
// The ring.
constexpr uint32_t kRingState = 0;                  // s8: 2 = no launch
constexpr uint32_t kRingStart = 4;                  // s32: samples since the flight began
constexpr uint32_t kRingCurrent = 14488, kRingPrevious = 14492;   // sample pointers
constexpr uint32_t kRingOwnerSide = 14504, kRingLastTouchSide = 14516;   // s32
constexpr uint32_t kRingOutFlag = 14680;            // s8
constexpr uint32_t kRingPending = 15504;            // u8
constexpr uint32_t kSampleHeading = 6, kSampleX = 8, kSampleZ = 16, kSampleSpeed = 20, kSampleClimb = 24;
// The team block at context +40.
constexpr uint32_t kTeamsFirst = 0, kTeamsSecond = 4, kTeamsMasks = 320, kTeamsChains = 408, kTeamsHeights = 672;
// The AI state record (context +8).
constexpr uint32_t kStateMarked = 60, kStateKeeper = 188, kStateTaker = 204;   // s32 player indexes, -2 none
constexpr uint32_t kStateFlags = 160;               // s32: bit 2 has a pending entry
// Sub records (context +20).
constexpr uint32_t kSubAllowed = 125;               // s8
constexpr uint32_t kSubWindowCheck = 276;           // s32
constexpr uint32_t kOptionsSide = 35;               // u8, 255 none
constexpr uint32_t kTeamLeader = 776;               // s32
// The pair record.
constexpr uint32_t kRecordPlayers = 0;              // two player pointers
constexpr uint32_t kRecordFacing = 52;              // s32, low half a binary angle
constexpr uint32_t kRecordFlag45 = 45, kRecordFlag126 = 126;   // u8
constexpr uint32_t kRecordAction = 137, kRecordPosture = 138;  // u8
constexpr uint32_t kRecordDual = 208;               // u8: 1 picks the faster of the two players
constexpr uint32_t kRecordPairKind = 332;           // s32
// The player record.
constexpr uint32_t kPlayerIndex = 12, kPlayerRole = 13, kPlayerSide = 14, kPlayerSideFlag = 15;   // s8
constexpr uint32_t kPlayerHeading = 40;             // s32
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerState = 3328;
constexpr uint32_t kStateHeight = 148;              // float of the state record
constexpr uint32_t kStateFacing = 132;              // s16 of the state record
constexpr uint32_t kMotionStep = 32;                // the motion's x/z step at +40/+44 (+8/+12 of it)
constexpr uint32_t kMotionScale = 92, kMotionScaleEnd = 96;    // floats
constexpr uint32_t kMotionKind = 165;               // u8 of the pair's first player
constexpr uint32_t kMotionRange = 128, kMotionAngle = 132;     // float, s32 of the first player
constexpr uint32_t kKickReach = 0x0C192958;         // float per pair kind
constexpr uint32_t kSoundBlock = 0x0C2855CC;        // s32: 1 silences the special kick sound
constexpr int32_t kNone = -2;

// Binary angles.
constexpr int32_t kQuarterTurnLess1 = 16383, kHalfTurn = 32768, kEighthLess1 = 8191, kSixth = 10922;
constexpr int32_t kPitchLimit = 16384;

// Speeds (the ring's units per frame; most are round values in km/h / 3.6).
constexpr float kFastFlight = 0x1.5aaaa8p+4f;       // 21.67 (0x41AD5554)
constexpr float kFlightLong = 0x1.371c70p+3f;       // 9.72 (0x411B8E38)
constexpr float kFlightShort = 0x1.aaaaa8p+2f;      // 6.67 (0x40D55554)
constexpr float kMoveFast = 0x1.0aaaa8p+2f;         // 4.17 (0x40855554)
constexpr float kLobSpeed = 0x1.2471c4p+3f;         // 9.14 (0x411238E2)
constexpr float kLowLiftMin = 0x1.638e36p+1f;       // 2.78 (0x4031C71B)
constexpr float kFlightMax = 0x1.29c71ap+4f;        // 18.61 (0x4194E38D)
constexpr float kChainFast = 0x1.a638e0p+4f;        // 26.39 (0x41D31C70)
constexpr float kChainFaster = 0x1.e8e38cp+4f;      // 30.56 (0x41F471C6)
constexpr float kMetricLimit = 0x1.280496p-1f;      // 0.578 (0x3F14024B)
constexpr float kSlowFlight = 0x1.0aaaa8p+3f;       // 8.33 (0x41055554)
constexpr float kHighHeight = 0.5f, kLowHeight = 0x1.d3458cp-3f;   // 0.5, 0.228 (0x3E69A2C6)
constexpr float kTinySquare = 0x1.ad7f28p-24f;      // 1e-7 (0x33D6BF94)

// The frame: r8..r13, fr12..fr15 and pr pushed, then 132 bytes of locals. Words handed to callees: the launch
// speed at 0 (ai_pair_launch_aim), the kick point 20/24, the body parts' points 12..40, the event point 44/48,
// the pair metric 60 and the aim halfwords 76/80 and 84/88.
constexpr uint32_t kSavedBytes = 176;
constexpr uint32_t kSpeedWord = 0, kKickX = 20, kKickZ = 24, kEventZ = 44, kEventX = 48, kMetric = 60;
constexpr uint32_t kAimHeadingA = 84, kAimPitchA = 88, kAimHeadingB = 76, kAimPitchB = 80;
// Body points of ai_pair_midpoint3: part 0 at x 40, y 16, z 36; part 1 at x 32, y 12, z 28.
constexpr uint32_t kPart0X = 40, kPart0Y = 16, kPart0Z = 36, kPart1X = 32, kPart1Y = 12, kPart1Z = 28;

float guarded_sqrt(float square) { return kTinySquare > square ? 0.0f : std::sqrt(square); }

// |a - b| of two binary angles as the 16-bit magnitude of their sign-extended difference.
uint32_t angle_gap(uint32_t a, uint32_t b) {
    const int32_t gap = static_cast<int16_t>(a - b);
    return static_cast<uint32_t>(gap < 0 ? -gap : gap) & 0xFFFF;
}

uint32_t ring_of(uint32_t ctx) { return load<uint32_t>(ctx + kCtxRing); }
int32_t index_of(uint32_t player) { return load<int8_t>(player + kPlayerIndex); }
int32_t side_of(uint32_t player) { return load<int8_t>(player + kPlayerSide); }
bool owner_side_is(uint32_t ctx, uint32_t player) {
    return load<int32_t>(ring_of(ctx) + kRingOwnerSide) == index_of(player);
}

// The vetoes before anything is launched; true when the launch goes ahead.
bool launch_allowed(uint32_t record, uint32_t player, int32_t pair, uint32_t ctx) {
    if (load<int8_t>(ring_of(ctx) + kRingState) == 2) return false;
    const auto team_word = [ctx](bool second) {
        return load<uint32_t>(load<uint32_t>(ctx + kCtxTeams) + (second ? kTeamsSecond : kTeamsFirst));
    };
    const uint32_t ownTeam = team_word(load<int8_t>(player + kPlayerSideFlag) != 0);
    if (load<uint32_t>(ring_of(ctx) + kRingOwnerSide) == ownTeam) {
        const int32_t index = index_of(player);
        if (static_cast<uint32_t>(index) == team_word(side_of(player) != 0)) {
            // A player already masked out in his team's mask word is not launched again.
            const uint32_t teams = load<uint32_t>(ctx + kCtxTeams);
            const uint32_t mask = load<uint32_t>(teams + kTeamsMasks + 4 * load<uint32_t>(teams + kTeamsFirst));
            if (mask & op_shad(1, load<uint32_t>(teams + kTeamsSecond))) return false;
        }
    }
    const int32_t taker = load<int32_t>(load<uint32_t>(ctx + kCtxState) + kStateTaker);
    if (taker != kNone && taker != index_of(player) &&
        load<int32_t>(ring_of(ctx) + kRingLastTouchSide) == side_of(player)) {
        if (pair >= 9) return false;
        if (load<int8_t>(load<uint32_t>(ctx + kCtxSubRecords) + kSubAllowed) == 0) return false;
    }
    if (load<uint8_t>(record + kRecordPosture) == 34 && pair >= 9) return false;
    const int32_t marked = load<int32_t>(load<uint32_t>(ctx + kCtxState) + kStateMarked);
    if (marked != kNone && marked != index_of(player)) {
        const uint32_t posture = load<uint8_t>(record + kRecordPosture);
        if (posture == 2 || posture == 13) {
            const uint32_t markedIndex = load<uint32_t>(load<uint32_t>(ctx + kCtxState) + kStateMarked);
            const uint32_t other = load<uint32_t>(ctx + kCtxPlayers + 4 * markedIndex);
            const uint32_t own = load<uint32_t>(player + kPlayerState);
            const uint32_t theirs = load<uint32_t>(other + kPlayerState);
            if (!(load<float>(theirs + kStateHeight) > load<float>(own + kStateHeight))) {
                const int32_t gap = static_cast<int16_t>(load<int16_t>(theirs + kStateFacing) -
                                                         load<int16_t>(own + kStateFacing));
                if (!((static_cast<uint32_t>(gap < 0 ? -gap : gap) & 0xFFFF) > kQuarterTurnLess1)) return false;
            }
        }
    }
    return true;
}

}  // namespace

void pair_launch_general(uint32_t record, uint32_t player, int32_t pair, ContextPointer context) {
    const uint32_t ctx = context.address;
    if (!launch_allowed(record, player, pair, ctx)) return;
    math::require_single_moves("ai_pair_launch_general entered with FPSCR.SZ=1");
    GuestFrame frame(kSavedBytes);

    // The ball's current flight.
    const uint32_t sample = load<uint32_t>(ring_of(ctx) + kRingCurrent);
    float climb = load<float>(sample + kSampleClimb);
    float speed = load<float>(sample + kSampleSpeed);
    const float flightSpeed = speed;
    uint32_t heading = static_cast<uint32_t>(load<int16_t>(sample + kSampleHeading));

    if (!owner_side_is(ctx, player)) {
        const uint32_t posture = load<uint8_t>(record + kRecordPosture);
        if (posture == 15 || load<uint32_t>(load<uint32_t>(record + kRecordPlayers)) == 397) {
            heading = load<uint32_t>(player + kPlayerHeading) & 0xFFFF;
        } else {
            // Mirror the flight's heading about the direction from the player to an event point: the previous
            // sample, or (on a slow ball some samples into a flight) the event five samples back.
            store<float>(frame[kEventX], load<float>(load<uint32_t>(ring_of(ctx) + kRingPrevious) + kSampleX));
            store<float>(frame[kEventZ], load<float>(load<uint32_t>(ring_of(ctx) + kRingPrevious) + kSampleZ));
            if (load<int8_t>(ring_of(ctx) + kRingOutFlag) == 0 && kFastFlight > speed) {
                const int32_t start = load<int32_t>(ring_of(ctx) + kRingStart);
                if (start > 5)
                    call_game(kEventGetXz, ring_of(ctx), static_cast<uint32_t>(start - 5), frame[kEventX],
                              frame[kEventZ]);
            }
            const float dz = load<float>(frame[kEventZ]) - load<float>(player + kPlayerZ);
            const float dx = load<float>(frame[kEventX]) - load<float>(player + kPlayerX);
            const uint32_t toward = static_cast<uint32_t>(context_angle(context, dx, dz)) & 0xFFFF;
            const uint32_t reversed = (heading + kHalfTurn) & 0xFFFF;
            const int32_t offset = static_cast<int16_t>(reversed - toward);
            heading = (toward - static_cast<uint32_t>(offset)) & 0xFFFF;
        }

        // The vertical speed is turned upward for a head-height ball close to the player's heading (pairs 0, 1)
        // and always for pairs 2..4.
        bool flip = false;
        if ((pair == 0 || pair == 1) && angle_gap(heading, load<uint32_t>(player + kPlayerHeading)) <
                                            static_cast<uint32_t>(kQuarterTurnLess1)) {
            for (const uint32_t word : {kPart1Z, kPart1Y, kPart1X, kPart0Z, kPart0Y, kPart0X})
                store<float>(frame[word], 0.0f);
            {
                PushedWords part0{frame[kPart0Z]};
                call_game(kPairMidpoint3, player, 0u, frame[kPart0X], frame[kPart0Y]);
                PushedWords part1{frame[kPart1Z]};
                call_game(kPairMidpoint3, player, 1u, frame[kPart1X], frame[kPart1Y]);
            }
            if (load<float>(frame[kPart1Y]) > load<float>(frame[kPart0Y])) {
                const float dxParts = load<float>(frame[kPart0X]) - load<float>(frame[kPart1X]);
                const float dzParts = load<float>(frame[kPart0Z]) - load<float>(frame[kPart1Z]);
                const float apart = guarded_sqrt(dxParts * dxParts + dzParts * dzParts);
                const float rise = load<float>(frame[kPart1Y]) - load<float>(frame[kPart0Y]);
                const int32_t slope = static_cast<int16_t>(context_angle(context, rise, apart));
                flip = slope < kEighthLess1 && climb > 0.0f;
            }
        } else if (pair == 2 || pair == 3 || pair == 4) {
            flip = 0.0f > climb;
        }
        if (flip) climb = -climb;

        // Damped by how long the ball has flown: half at the start, a fifth from 30 samples on.
        const float samples = load<int32_t>(ring_of(ctx) + kRingStart) >= 30
                                  ? 30.0f
                                  : static_cast<float>(load<int32_t>(ring_of(ctx) + kRingStart) + 1);
        const float damping = 0.5f - samples / 100.0f;
        climb = climb * damping;
        speed = speed * damping;
    }

    // The player's own motion: the record's facing turns the motion step (of the faster player of a dual record),
    // which XMTRX keeps as its translation; scaled to 60 frames it gives the run velocity.
    const uint32_t facing = load<uint32_t>(record + kRecordFacing);
    uint32_t mover = load<uint32_t>(record + kRecordPlayers);
    const uint32_t step = mover + kMotionStep;
    if (load<uint8_t>(record + kRecordDual) == 1) {
        const uint32_t otherStep = load<uint32_t>(record + kRecordPlayers + 4) + kMotionStep;
        const float own = std::fabs(load<float>(step + 8)) + std::fabs(load<float>(step + 12));
        const float other = std::fabs(load<float>(otherStep + 8)) + std::fabs(load<float>(otherStep + 12));
        if (other > own) mover = load<uint32_t>(record + kRecordPlayers + 4);
    }
    const float span = load<float>(mover + kMotionScaleEnd) - load<float>(mover + kMotionScale);
    gfx::vector_unit::load_identity();
    math::rotate_current_y(facing & 0xFFFF);
    gfx::vector_unit::translate(load<float>(step + 8), 0.0f, load<float>(step + 12));
    const float* m = math::current_matrix();
    const float runX = m[12] / span * 60.0f;
    const float runZ = m[14] / span * 60.0f;
    const float runSpeed = guarded_sqrt(runX * runX + runZ * runZ);
    const int16_t runHeading = static_cast<int16_t>(context_angle(context, runX, runZ));

    const uint32_t facingAngle = load<uint32_t>(record + kRecordFacing) & 0xFFFF;   // re-read after the call
    float lift = call_game<float>(kQueueHeadValue2, ring_of(ctx));
    const float queueValue = call_game<float>(kQueueHeadValue1, ring_of(ctx));
    const uint32_t ownIndex = signed_index(load<int8_t>(player + kPlayerIndex));
    const float height = load<float>(load<uint32_t>(ctx + kCtxTeams) + kTeamsHeights + 4 * ownIndex);

    // A long launch for a fast enough flight or a player turned away from the facing; postures 63/64 always.
    bool longLaunch = true;
    if (pair > 2) {
        if (load<int32_t>(load<uint32_t>(ctx + kCtxState) + kStateTaker) == index_of(player))
            longLaunch = false;
        else if (kFlightShort > speed)
            longLaunch = false;
    } else if (kFlightLong > speed) {
        if (angle_gap(facingAngle, heading) < static_cast<uint32_t>(kSixth)) longLaunch = false;
    }
    const uint32_t posture = load<uint8_t>(record + kRecordPosture);
    if (posture == 63 || posture == 64) longLaunch = true;

    uint32_t pitch = 0;
    bool speedFromAim = false;
    const auto aim = [&](uint32_t headingWord, uint32_t pitchWord) {
        const uint32_t sideIndex = signed_index(load<int8_t>(player + kPlayerSide));
        const uint32_t side = load<uint32_t>(ctx + kCtxSideRecords + 4 * sideIndex);
        call_game(kLaunchAim, side, frame[headingWord], frame[pitchWord], frame[kSpeedWord]);
        pitch = static_cast<uint32_t>(load<int16_t>(frame[pitchWord])) & 0xFFFF;
        heading = static_cast<uint32_t>(load<int16_t>(frame[headingWord])) & 0xFFFF;
        speedFromAim = true;
    };
    const auto lob = [&] {   // a high ball with the lift reversed
        lift = -1.0f;
        pitch = 512;
        speed = kLobSpeed;
    };
    const uint32_t action = load<uint8_t>(record + kRecordAction);
    if (!longLaunch) {
        const bool fastRun = runSpeed > kMoveFast;
        heading = facingAngle;
        if (pair == 0 || pair == 1) {
            if (fastRun)
                pitch = 257, speed = 0x1.266664p+3f;         // 9.2 (0x41133332)
            else
                pitch = static_cast<uint32_t>(-3640), speed = 0x1.205b02p+1f;   // 2.25 (0x40102D81)
        } else if (pair == 2 || pair == 3 || pair == 4) {
            if (fastRun)
                pitch = 16, speed = 0x1.14cccap+3f;          // 8.65 (0x410A6665)
            else
                pitch = static_cast<uint32_t>(-3640), speed = 0x1.205b02p+1f;
        } else if (pair >= 5 && pair <= 8) {
            if (action == 20 && height > kHighHeight)
                aim(kAimHeadingA, kAimPitchA);
            else
                pitch = 257, speed = 0x1.266664p+3f;
        } else if (height > kHighHeight) {
            speed = fastRun ? 0x1.988886p+2f : 0x1.3a4fa0p+1f;   // 6.38 (0x40CC4443) / 2.46 (0x401D27D0)
            pitch = static_cast<uint32_t>(-2730);
        } else if ((load<uint8_t>(record + kRecordAction) == 3 || load<uint8_t>(record + kRecordAction) == 7) &&
                   load<int32_t>(record + kRecordPairKind) == pair) {
            const uint32_t first = load<uint32_t>(record + kRecordPlayers);
            speed = load<float>(first + kMotionRange) * 0x1.333332p-1f;   // 0.6 (0x3F199999)
            pitch = op_ftrc(static_cast<float>(load<int32_t>(first + kMotionAngle)) * 1.5f);
            lift = 10.0f;
            if (static_cast<int32_t>(pitch) > kPitchLimit) pitch = kPitchLimit;
        } else if (!fastRun) {
            pitch = static_cast<uint32_t>(-1820), speed = 0x1.fddddap+1f;   // 3.98 (0x407EEEED)
            lift = 0.0f;
        } else {
            lift = 1.0f;
            if (load<int32_t>(load<uint32_t>(ctx + kCtxState) + kStateKeeper) != kNone)
                lob();
            else
                speed = 0x1.977772p+2f, pitch = 1024;           // 6.37 (0x40CBBBB9)
        }
    } else if (load<int32_t>(load<uint32_t>(ctx + kCtxState) + kStateKeeper) != kNone && pair >= 9) {
        lob();
    } else if (load<uint8_t>(record + kRecordAction) == 20 && height > kHighHeight && pair >= 5 && pair <= 8) {
        aim(kAimHeadingB, kAimPitchB);
    } else {
        // Keep the ball's flight: its pitch from the (damped) vertical and horizontal speeds, a low flat ball at
        // a minimum speed.
        if (kLowHeight > height && !(climb > 0.0f)) {
            pitch = 1024;
            if (kLowLiftMin > speed) speed = kLowLiftMin;
        } else {
            pitch = call_game<uint32_t>(kReadAngleSigned, climb, speed);
        }
        if (speed > kFlightMax) speed = kFlightMax;
        speed = guarded_sqrt(climb * climb + speed * speed);
    }
    if (speedFromAim) speed = load<float>(frame[kSpeedWord]);

    // The heading follows the run when the ball would not outrun it, else blends the run in.
    g_cpu.fpul = pitch & 0xFFFF;
    const math::SineCosine pitchSc = math::fsca_sin_cos(pitch & 0xFFFF);
    const float forward = std::fabs(pitchSc.cos * speed);
    bool steer = false;
    float aimX = 0.0f, aimZ = 0.0f;
    if (angle_gap(heading, static_cast<uint32_t>(runHeading)) < static_cast<uint32_t>(kEighthLess1) &&
        runSpeed > forward) {
        aimX = runX * 0x1.199998p+0f;    // 1.1 (0x3F8CCCCC)
        aimZ = runZ * 0x1.199998p+0f;
        steer = true;
    } else if (!owner_side_is(ctx, player)) {
        g_cpu.fpul = heading;
        const math::SineCosine h = math::fsca_sin_cos(heading);
        const float alongX = h.sin * forward, alongZ = h.cos * forward;
        constexpr float kRunShare = 0x1.333332p-2f;   // 0.3 (0x3E999999)
        aimX = kRunShare * runX + alongX;
        aimZ = kRunShare * runZ + alongZ;
        steer = true;
    }
    // (The original also takes the aim vector's guarded length here; nothing reads it.)
    if (steer) heading = static_cast<uint32_t>(static_cast<int16_t>(context_angle(context, aimX, aimZ)));

    // The kick sound, unless the player's side already owns the ball.
    if (!owner_side_is(ctx, player)) {
        if (load<uint8_t>(record + kRecordAction) == 20 && height > kHighHeight && pair >= 5 && pair <= 8) {
            call_game(kPlaySound, 255u);
        } else if (load<int32_t>(ring_of(ctx) + kRingStart) > 30) {
            const uint32_t optionSide = load<uint8_t>(load<uint32_t>(ctx + kCtxOptions) + kOptionsSide);
            if (optionSide != 255 && optionSide == static_cast<uint32_t>(side_of(player)) &&
                load<int8_t>(player + kPlayerRole) == 9 && load<int32_t>(kSoundBlock) != 1)
                call_game(kPlaySound, 273u);
            else
                call_game(kPlaySound, pair >= 9 ? 261u : 256u);
        }
    }

    // A fast incoming ball met by a pair of kind below 9 in a running motion starts the player's action chain.
    if (!(0.0f > load<float>(load<uint32_t>(ring_of(ctx) + kRingCurrent) + kSampleClimb)) &&
        flightSpeed > kChainFast && pair < 9 && load<uint8_t>(record + kRecordPosture) != 63) {
        const uint32_t kind = load<uint8_t>(load<uint32_t>(record + kRecordPlayers) + kMotionKind);
        if (kind == 4 || load<uint8_t>(load<uint32_t>(record + kRecordPlayers) + kMotionKind) == 3) {
            uint32_t level = pair == 2 ? 100 : 98;
            if (flightSpeed > kChainFaster) level -= 1;
            const uint32_t chain = load<uint32_t>(load<uint32_t>(ctx + kCtxTeams) + kTeamsChains +
                                                  4 * signed_index(load<int8_t>(player + kPlayerIndex)));
            call_game(kActionChain, record, player, chain, level);
        }
    }

    // Postures 55 and 70 keep a slow ball low when the pair is close.
    const uint32_t lastPosture = load<uint8_t>(record + kRecordPosture);
    if (lastPosture == 70 || lastPosture == 55) {
        call_game(kPairMetric, player, 0u, frame[kMetric]);
        if (kMetricLimit > load<float>(frame[kMetric]) &&
            kSlowFlight > load<float>(load<uint32_t>(ring_of(ctx) + kRingCurrent) + kSampleSpeed))
            speed = kLowLiftMin;
    }

    // The kick point: the pair's midpoint pushed out along the new heading by the pair kind's reach.
    const float reach = load<float>(kKickReach + 4 * static_cast<uint32_t>(pair));
    call_game(kPairMidpoint, player, static_cast<uint32_t>(pair), frame[kKickX], frame[kKickZ]);
    g_cpu.fpul = heading;
    const math::SineCosine out = math::fsca_sin_cos(heading);
    const float kickX = load<float>(frame[kKickX]) + out.sin * reach;
    const float kickZ = load<float>(frame[kKickZ]) + out.cos * reach;
    store<float>(frame[kKickX], kickX);
    store<float>(frame[kKickZ], kickZ);
    call_game(kRingBeginAtPoint, ring_of(ctx), kickX, height, kickZ);
    store<uint8_t>(ring_of(ctx) + kRingPending, 1);
    call_game(kMarkPassCandidates, player, static_cast<uint32_t>(pair), 0u);
    call_game(kRingLaunch, ring_of(ctx), static_cast<uint32_t>(index_of(player)), heading, pitch, speed, lift,
              queueValue);
    store<uint8_t>(record + kRecordFlag45, 1);

    const uint32_t state = load<uint32_t>(ctx + kCtxState);
    if ((load<uint32_t>(state + kStateFlags) & 4) == 4)
        call_game(kClearPendingUnless, load<uint32_t>(ctx + kCtxState), static_cast<uint32_t>(index_of(player)));
    if (load<int32_t>(load<uint32_t>(ctx + kCtxSubRecords) + kSubWindowCheck) == 1) {
        const uint32_t team =
            load<uint32_t>(ctx + kCtxTeamRecords + 4 * signed_index(load<int8_t>(player + kPlayerSide)));
        if (load<int32_t>(team + kTeamLeader) == index_of(player) &&
            call_game<uint32_t>(kOutsideWindow, ring_of(ctx), static_cast<uint32_t>(side_of(player))) == 0)
            store<int32_t>(load<uint32_t>(ctx + kCtxSubRecords) + kSubWindowCheck, 0);
    }
    if (load<int8_t>(record + kRecordFlag126) == 1) store<uint8_t>(record + kRecordFlag126, 0);
    call_game(kResetSubRecords, load<uint32_t>(ctx + kCtxSubRecords));
    call_game(kClearPlayerFlags);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06E8DC, ai_pair_launch_general, game::player::pair_launch_general)
