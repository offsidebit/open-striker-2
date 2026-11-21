// Pair handler of ai_scan_pairs for an AI record in posture 15 or 16 (+138): launches the pair's event on the match
// ring (match_ring_begin_at_point, match_ring_launch) towards a point offset from the pair midpoint, with a heading
// and a speed taken from the player's movement (or the cached pair midpoint), and marks the pass candidates.
// `record` (r4) is the AI record, `player` (r5) the player record and `pair` (r6) the pair number (0..16); the
// context (r14) is the match context.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPairMidpoint = 0x0C07BD98;        // ai_pair_midpoint(player, pair, out x, out z)
constexpr uint32_t kPlayerIndexFromId = 0x0C0685E4;   // player_index_from_id(id) -> index
constexpr uint32_t kCachedPairMidpoint = 0x0C07AA60;  // ai_cached_pair_midpoint(table, key, pair, out x) + out z
constexpr uint32_t kLerpFrac16 = 0x0C10A02A;          // math_lerp_frac16(fraction, from, to) -> float
constexpr uint32_t kPolarOffset16 = 0x0C0E4EF8;       // math_polar_offset16(angle, out a, out b, a, b, radius)
constexpr uint32_t kRingBeginAtPoint = 0x0C070C16;    // match_ring_begin_at_point(world, x, height, z)
constexpr uint32_t kMarkPassCandidates = 0x0C0A48AE;  // ai_mark_pass_candidates(player, pair, flag)
constexpr uint32_t kRingLaunch = 0x0C070FA8;          // match_ring_launch(world, slot, heading, code, speed, a, b)
constexpr uint32_t kOutsideWindow = 0x0C072030;       // match_position_outside_window(world, team slot)
constexpr uint32_t kResetSubRecords = 0x0C0AD7DE;     // ai_reset_sub_records(record)
constexpr uint32_t kClearPlayerFlags = 0x0C06F712;    // ai_clear_player_flags()

// AI record.
constexpr uint32_t kRecordDescriptor = 0;     // word: record whose float +128 is the posture-15 launch speed
constexpr uint32_t kDescriptorSpeed = 128;
constexpr uint32_t kRecordLaunched = 45;      // byte: set to 1
constexpr uint32_t kRecordFlag126 = 126;      // s8: cleared when 1
constexpr uint32_t kRecordPosture = 138;      // byte
constexpr uint32_t kRecordTime = 328;         // float: compared with the player's animation time
constexpr uint32_t kRecordTimePair = 332;     // word: pair number (12 or 16) the time window applies to

// Player record.
constexpr uint32_t kPlayerSlot = 12;          // s8
constexpr uint32_t kPlayerTeamSlot = 14;      // s8
constexpr uint32_t kPlayerFacing = 40;        // word: facing angle (low 16 bits)
constexpr uint32_t kPlayerId = 68;            // s16
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;          // floats: position
constexpr uint32_t kPlayerFromX = 1148, kPlayerFromZ = 1156;  // floats: the point the movement is measured from
constexpr uint32_t kPlayerSpeed = 1168;       // float: speed per frame
constexpr uint32_t kPlayerAnimTime = 1184;    // float

// Match context and its records.
constexpr uint32_t kCtxWorld = 4;             // word: world record (mode s8 +0)
constexpr uint32_t kCtxBallState = 20;        // word: record with the word +276
constexpr uint32_t kCtxPairTable = 40;        // word: pair table (heights by slot at +672)
constexpr uint32_t kCtxControllers = 76;      // inline array of controller records by team slot
constexpr uint32_t kWorldBall = 14488;        // word: ball record (heading s16 +6, float +20)
constexpr uint32_t kWorldSelectedSlot = 14504;  // word
constexpr uint32_t kWorldRingStarted = 15504;   // byte: set to 1
constexpr uint32_t kBallHeading = 6;
constexpr uint32_t kBallSpeedFactor = 20;
constexpr uint32_t kPairHeights = 672;        // floats by slot
constexpr uint32_t kControllerPlayer = 776;   // word: the controller's player slot
constexpr uint32_t kBallStateWord = 276;      // word: 1 is cleared when the launch is inside the window

// Tables in the game's data.
constexpr uint32_t kTimeWindows = 0x0C12BD24;   // two floats per player index
constexpr uint32_t kPairRadii = 0x0C192958;     // float per pair number

constexpr int8_t kModeFrozen = 2;
constexpr uint8_t kPostureFacing = 15;
constexpr int32_t kPairNear = 12, kPairFar = 16, kPairNearB = 11, kPairFarB = 15;
constexpr uint32_t kCodeMoving = 728;          // ring code of pairs 12/16 inside the player type's time window
constexpr float kFramesPerSecond = 60.0f;
constexpr float kMinDistanceSquared = 0x1.ad7f28p-24f;   // game value 9.99999941e-08
constexpr float kLerpFrom = 0x1.199998p+0f;              // game value 1.0999999
constexpr float kLerpTo = 2.0f;
constexpr float kWindowBefore = -8.0f, kWindowAfter = 12.0f;
constexpr float kMaxSpeed = 0x1.0aaaa8p+4f;              // game value 16.6666641
constexpr float kMinSpeed = 0x1.638e36p+1f;              // game value 2.77777743

// r8..r13, fr12..fr15, pr and 16 bytes of locals: the midpoint (x, z) and the cached midpoint (x, z).
constexpr uint32_t kFrameBytes = 60;
constexpr uint32_t kMidX = 0, kMidZ = 4, kCachedX = 8, kCachedZ = 12;

bool is_near_or_far(int32_t pair) { return pair == kPairFar || pair == kPairNear; }

}  // namespace

// Heading and speed: the selected player keeps the ball's heading and no speed; posture 15 uses the player's facing
// and the descriptor's speed; otherwise the player's movement heading and speed (per second), or - for pairs 12 and
// 16 inside the player type's time window - the heading and distance from the cached pair midpoint (ring code 728).
// The ball's speed, scaled by a lerp of the turn from the ball's heading, is added for some pairs; the speed is
// clamped to [2.78, 16.67] and the ring starts at the midpoint offset by the pair's radius along the heading.
void pair_launch_posture_15_16(uint32_t record, uint32_t player, int32_t pair, ContextPointer context) {
    GuestFrame frame(kFrameBytes);
    const uint32_t ctx = context.address;
    const auto world = [&] { return load<uint32_t>(ctx + kCtxWorld); };
    const auto ball = [&] { return load<uint32_t>(world() + kWorldBall); };
    const auto slot = [&] { return static_cast<uint32_t>(load<int8_t>(player + kPlayerSlot)); };
    const auto movement_heading = [&] {
        const uint32_t angleRoutine = load<uint32_t>(ctx);
        const float dx = load<float>(player + kPlayerX) - load<float>(player + kPlayerFromX);
        const float dz = load<float>(player + kPlayerZ) - load<float>(player + kPlayerFromZ);
        return static_cast<uint32_t>(static_cast<uint16_t>(call_game<int32_t>(angleRoutine, dx, dz)));
    };

    uint32_t heading = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(ball() + kBallHeading)));
    float speed = 0.0f;
    uint32_t code = 0;
    if (load<int8_t>(world()) == kModeFrozen) return;

    call_game<void>(kPairMidpoint, player, pair, frame[kMidX], frame[kMidZ]);
    if (load<uint32_t>(world() + kWorldSelectedSlot) == slot()) {
        // The selected player keeps the ball's heading and no speed.
    } else if (load<uint8_t>(record + kRecordPosture) == kPostureFacing) {
        heading = load<uint32_t>(player + kPlayerFacing) & 0xFFFF;
        speed = load<float>(load<uint32_t>(record + kRecordDescriptor) + kDescriptorSpeed);
    } else {
        const uint32_t index = call_game<uint32_t>(kPlayerIndexFromId,
                                                   static_cast<uint32_t>(load<int16_t>(player + kPlayerId))) & 0xFF;
        const uint32_t window = kTimeWindows + 8 * index;
        const float time = load<float>(player + kPlayerAnimTime);
        bool fromMovement = true;
        if (is_near_or_far(pair) && !(time > load<float>(window)) && !(load<float>(window + 4) > time)) {
            int32_t cached;
            {
                const PushedWords outZ{frame[kCachedZ]};
                cached = call_game<int32_t>(kCachedPairMidpoint, load<uint32_t>(ctx + kCtxPairTable), slot(),
                                            static_cast<uint32_t>(pair), frame[kCachedX]);
            }
            if (cached != 0) {
                // Head from the cached midpoint to this one, at the speed that covers the distance in a second.
                const uint32_t angleRoutine = load<uint32_t>(ctx);
                const float toX = load<float>(frame[kMidX]) - load<float>(frame[kCachedX]);
                const float toZ = load<float>(frame[kMidZ]) - load<float>(frame[kCachedZ]);
                heading = static_cast<uint16_t>(call_game<int32_t>(angleRoutine, toX, toZ));
                const float dx = load<float>(frame[kCachedX]) - load<float>(frame[kMidX]);
                const float dz = load<float>(frame[kCachedZ]) - load<float>(frame[kMidZ]);
                const float dzSquared = dz * dz;
                const float distanceSquared = dx * dx + dzSquared;
                speed = kMinDistanceSquared > distanceSquared ? 0.0f : std::sqrt(distanceSquared);
            } else {
                heading = movement_heading();
                speed = load<float>(player + kPlayerSpeed);
            }
            code = kCodeMoving;
            fromMovement = false;
        }
        if (fromMovement) {
            heading = movement_heading();
            speed = load<float>(player + kPlayerSpeed);
        }
        speed = speed * kFramesPerSecond;
    }

    const float height = load<float>(load<uint32_t>(ctx + kCtxPairTable) + kPairHeights + 4 * slot());
    const int32_t turn = static_cast<int16_t>(load<int16_t>(ball() + kBallHeading) - heading);
    const float lead = call_game<float>(kLerpFrac16, turn, kLerpFrom, kLerpTo);

    // For the near and far pairs (and 11/15 inside the record's time window) the ball's own speed is added in.
    if (pair == kPairFar || pair == kPairNear || pair == kPairFarB || pair == kPairNearB) {
        bool addBall;
        if (load<uint8_t>(record + kRecordPosture) == kPostureFacing) {
            const float windowTime = load<float>(record + kRecordTime);
            const float time = load<float>(player + kPlayerAnimTime);
            const int32_t windowPair = load<int32_t>(record + kRecordTimePair);
            bool checkWindow = false;
            if (windowPair == kPairNear && pair != kPairNear && pair != kPairNearB) {
                addBall = true;
            } else if (windowPair == kPairFar && pair != kPairFar && pair != kPairFarB) {
                addBall = true;
            } else {
                checkWindow = true;
                addBall = false;
            }
            if (checkWindow) addBall = windowTime + kWindowBefore > time || time > windowTime + kWindowAfter;
        } else {
            addBall = is_near_or_far(pair);
        }
        if (addBall) speed = lead * load<float>(ball() + kBallSpeedFactor) + speed;
    }
    if (speed > kMaxSpeed) {
        speed = kMaxSpeed;
    } else if (kMinSpeed > speed) {
        speed = kMinSpeed;
    }

    call_game<void>(kPolarOffset16, heading, frame[kMidX], frame[kMidZ], load<float>(frame[kMidX]),
                    load<float>(frame[kMidZ]), load<float>(kPairRadii + 4 * static_cast<uint32_t>(pair)));
    call_game<void>(kRingBeginAtPoint, world(), load<float>(frame[kMidX]), height, load<float>(frame[kMidZ]));
    store<uint8_t>(world() + kWorldRingStarted, 1);
    call_game<void>(kMarkPassCandidates, player, pair, 0u);
    call_game<void>(kRingLaunch, world(), slot(), heading, code,
                    speed, 0.0f, 0.0f);
    store<uint8_t>(record + kRecordLaunched, 1);

    if (load<uint32_t>(load<uint32_t>(ctx + kCtxBallState) + kBallStateWord) == 1) {
        const int32_t teamSlot = load<int8_t>(player + kPlayerTeamSlot);
        const uint32_t controller = load<uint32_t>(ctx + kCtxControllers + 4 * teamSlot);
        if (load<uint32_t>(controller + kControllerPlayer) == slot() &&
            call_game<uint32_t>(kOutsideWindow, world(),
                                static_cast<uint32_t>(load<int8_t>(player + kPlayerTeamSlot))) == 0) {
            store<uint32_t>(load<uint32_t>(ctx + kCtxBallState) + kBallStateWord, 0);
        }
    }
    if (load<int8_t>(record + kRecordFlag126) == 1) store<uint8_t>(record + kRecordFlag126, 0);
    call_game<void>(kResetSubRecords, load<uint32_t>(ctx + kCtxBallState));
    call_game<void>(kClearPlayerFlags);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C06F3EA, ai_pair_launch_posture_15_16, game::player::pair_launch_posture_15_16)
