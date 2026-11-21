// Intercept tests of the AI: where the ball's track will be when a player could reach it, and whether that point is
// usable. The track is looked up with match_track_lookup (sub_0c071d50) a whole number of steps ahead; the point
// is then judged by sub_0c065c02 (ai_evaluate_vector_target), filtered by its height, and written into the caller's
// candidate record (+0x1C..+0x24 the point, +40/+44 its offset from the player's reach point). The context (r14)
// is the match context.
#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kRatioRoundUp = 0x0C109E6A;     // ratio_round_up(a, b): a / b in whole units, rounded up
constexpr uint32_t kTrackLookup = 0x0C071D50;      // sub_0c071d50(world, steps, &x, &y, [&z]) -> 0 without track
constexpr uint32_t kEvaluateTarget = 0x0C065C02;   // sub_0c065c02(player, pair, point, candidate, time, rate)
constexpr uint32_t kCopyToCandidate = 0x0C065820;  // vec3_copy_to_0x1c(candidate, source)
constexpr uint32_t kRotateByAngle = 0x0C109EB0;    // vec_rotate2_angle(dst, src, angle)

constexpr uint32_t kPairTolerance = 0x0C192958;    // float per pair number

constexpr uint32_t kContextWorld = 4;              // word: world record; s8 at +0 is its mode (2: no intercepts)
constexpr uint32_t kContextObjects = 56;           // object record per object id
constexpr uint32_t kWorldOwnerSide = 14504;        // word: side that owns the ball
constexpr uint32_t kWorldLastTouch = 14496;        // word: copied into the AI record on success

constexpr uint32_t kPlayerSide = 12;               // s8
constexpr uint32_t kPlayerFlag13 = 13;             // s8: zero lets kinds 77..79 use the plain height limit
constexpr uint32_t kPlayerReachIndex = 17;         // s8: index of the object's reach point
constexpr uint32_t kPlayerHeading = 44;            // word: binary angle
constexpr uint32_t kPlayerObjectId = 68;           // s16
constexpr uint32_t kPlayerWindow = 1184;           // float: time already used
constexpr uint32_t kPlayerAi = 3328;               // word: AI record
constexpr uint32_t kAiBusy = 741;                  // s8 of the AI record: non-zero skips the height filter
constexpr uint32_t kAiLastTouch = 736;             // word of the AI record

constexpr uint32_t kObjectKind = 17;               // u8
constexpr uint32_t kObjectReachPoints = 48;        // 12-byte points (x, y, z)

constexpr uint32_t kCandidateOffsetX = 40, kCandidateOffsetZ = 44;   // floats

constexpr int8_t kWorldModeNoIntercept = 2;
constexpr uint8_t kKindLowFirst = 77, kKindLowLast = 79;
constexpr float kLowKindHeight = 0x1.6CCCCCp+1f;   // 2.8499999 (0x40366666)

uint32_t object_record(uint32_t ctx, uint32_t player) {
    const int32_t id = load<int16_t>(player + kPlayerObjectId);
    return load<uint32_t>(load<uint32_t>(ctx + kContextObjects) + 4 * static_cast<uint32_t>(id));
}

uint32_t reach_point(uint32_t object, uint32_t player) {
    const int32_t index = load<int8_t>(player + kPlayerReachIndex);
    return object + kObjectReachPoints + 12 * static_cast<uint32_t>(index);
}

}  // namespace

// sub_0c065874 @0C065874: the track point `steps` = ceil((time - window) / rate) ahead must exist and pass
// sub_0c065c02, whose result is returned (1 = usable). A usable point is dropped (0) when the AI record is idle and
// the point is too high: for kinds 77..79 of a player with +13 clear above 2.85, otherwise when the height above
// the reach point squared exceeds the pair tolerance squared, doubled twice against a side not owning the ball.
// With a track the candidate gets the point and its offset from the reach point turned by the player's heading.
int32_t ai_intercept_test(uint32_t player, float time, uint32_t pair, uint32_t candidate, float rate,
                          ContextPointer context) {
    const uint32_t ctx = context.address;
    // Five saved registers, two saved floats, the return address and 48 bytes of locals: the pair (+0), the world
    // (+4, +8), a turned vector (+12..+20), a point copy (+28, +32) and the track point (+36..+44).
    GuestFrame frame(80);
    const uint32_t savedPair = frame[0], savedWorld = frame[4], world = frame[8], turned = frame[12];
    const uint32_t pointCopy = frame[28], trackX = frame[36], trackY = frame[40], trackZ = frame[44];

    store<uint32_t>(savedPair, pair);
    const int32_t steps = call_game<int32_t>(kRatioRoundUp, time - load<float>(player + kPlayerWindow), rate);
    store<uint32_t>(world, load<uint32_t>(ctx + kContextWorld));
    if (load<int8_t>(load<uint32_t>(world)) == kWorldModeNoIntercept) return 0;
    {
        PushedWords pushed{trackZ};
        if (call_game<int32_t>(kTrackLookup, load<uint32_t>(world), steps, trackX, trackY) == 0) return 0;
    }

    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t object = object_record(ctx, player);
    store<float>(pointCopy, load<float>(trackX));
    store<float>(pointCopy + 4, load<float>(trackZ));
    int32_t result = call_game<int32_t>(kEvaluateTarget, player, load<uint32_t>(savedPair), pointCopy, candidate,
                                        time, rate);

    if (result == 1 && load<int8_t>(ai + kAiBusy) == 0) {
        const float height = load<float>(trackY);
        bool lowKind = false;
        if (load<int8_t>(player + kPlayerFlag13) == 0 && load<uint8_t>(object + kObjectKind) >= kKindLowFirst) {
            lowKind = !(load<uint8_t>(object + kObjectKind) > kKindLowLast);
        }
        if (lowKind) {
            if (height > kLowKindHeight) result = 0;
        } else {
            const uint32_t reach = reach_point(object, player);
            const uint32_t worldRecord = load<uint32_t>(ctx + kContextWorld);
            const float above = height - load<float>(reach + 4);
            const float tolerance = load<float>(kPairTolerance + 4 * load<uint32_t>(savedPair));
            store<uint32_t>(savedWorld, worldRecord);
            const bool ownerSide = load<int32_t>(worldRecord + kWorldOwnerSide) == load<int8_t>(player + kPlayerSide);
            const float factor = ownerSide ? 1.0f : 2.0f;
            const float limit = ((tolerance * factor) * tolerance) * factor;
            if (above * above > limit) result = 0;
        }
        if (result == 1) {
            store<uint32_t>(ai + kAiLastTouch, load<uint32_t>(load<uint32_t>(ctx + kContextWorld) + kWorldLastTouch));
        }
    }

    call_game<void>(kCopyToCandidate, candidate, trackX);
    const uint32_t reach = reach_point(object_record(ctx, player), player);
    store<float>(turned, load<float>(reach));
    store<float>(turned + 4, load<float>(reach + 8));
    store<float>(turned + 8, -1.0f);
    call_game<void>(kRotateByAngle, turned, turned, load<uint32_t>(player + kPlayerHeading));
    store<float>(candidate + kCandidateOffsetX, load<float>(trackX) - load<float>(turned));
    store<float>(candidate + kCandidateOffsetZ, load<float>(trackZ) - load<float>(turned + 4));
    return result;
}

namespace {

constexpr uint32_t kAnchorPoint = 0x0C068B74;      // sub_0c068b74(player, which): anchor 0 or 1 into the scratch record
constexpr uint32_t kSetPoint = 0x0C065812;         // vec3_set_at_0x1c(candidate, x, y, z)

constexpr uint32_t kContextAngle = 0;              // word: the angle function, (dx, dz) -> binary angle
constexpr uint32_t kContextScratch = 296;          // word: scratch record the anchors are written to (+1136, +1144)
constexpr uint32_t kScratchX = 1136, kScratchZ = 1144;

constexpr uint32_t kAiPointX = 524, kAiPointZ = 528;   // floats of the AI record: the AI's own point
constexpr uint32_t kAiMode = 208;                  // u8: mode 2 aims the candidate when the point is not usable
constexpr uint32_t kAiPointTouch = 552;            // word copied into +736 before the test

constexpr uint32_t kObjectReach = 28;              // float of the object record
constexpr uint32_t kCandidateDirection = 8;        // two floats: the reach-scaled direction (sin, cos)
constexpr uint32_t kCandidateReach = 16;           // float
constexpr uint32_t kCandidateHeading = 20;         // word: the direction as a binary angle

constexpr uint8_t kAiModeAim = 2;
constexpr float kMinusZero = -0.0f;

}  // namespace

// sub_0c065a38 @0C065A38: tests the AI record's own point (+524, +528) as an intercept target with sub_0c065c02 (pair
// 0), the point taken relative to the gap between the player's two anchor points. A usable point becomes the
// candidate's point and offset (result 1). Otherwise, in AI mode 2, the candidate gets the direction from anchor 0
// to the AI point, scaled by the object's reach, and its angle (result 0). The direction angle is guarded like in
// ai_face_selected: behind a test that the stack vector's third component (always -1) is negative, else the word
// after it is used.
int32_t ai_point_target_test(uint32_t player, uint32_t candidate, float time, float rate, ContextPointer context) {
    const uint32_t ctx = context.address;
    // Four saved registers, a saved float, the return address and 56 bytes of locals.
    GuestFrame frame(80);
    const uint32_t savedRate = frame[0], savedTime = frame[4], aimVector = frame[8], gapVector = frame[16];
    const uint32_t aimPoint = frame[24], point = frame[32], anchor1 = frame[40], anchor0 = frame[48];
    store<float>(savedTime, time);
    store<float>(savedRate, rate);
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t scratch = load<uint32_t>(ctx + kContextScratch);

    call_game<void>(kAnchorPoint, player, 0);
    store<float>(anchor0, load<float>(scratch + kScratchX));
    store<float>(anchor0 + 4, load<float>(scratch + kScratchZ));
    call_game<void>(kAnchorPoint, player, 1);
    store<float>(anchor1, load<float>(scratch + kScratchX));
    store<float>(anchor1 + 4, load<float>(scratch + kScratchZ));
    store<float>(gapVector, load<float>(anchor0) - load<float>(anchor1));
    store<float>(gapVector + 4, load<float>(anchor0 + 4) - load<float>(anchor1 + 4));
    store<float>(gapVector + 8, -1.0f);

    const float pointZ = load<float>(ai + kAiPointZ) - load<float>(gapVector + 4);
    const float pointX = load<float>(ai + kAiPointX) - load<float>(gapVector);
    store<float>(point, pointX);
    store<float>(point + 4, pointZ);
    store<uint32_t>(ai + kAiLastTouch, load<uint32_t>(ai + kAiPointTouch));

    if (call_game<int32_t>(kEvaluateTarget, player, 0, point, candidate, load<float>(savedTime),
                           load<float>(savedRate)) != 0) {
        call_game<void>(kSetPoint, candidate, load<float>(ai + kAiPointX), 0.0f, load<float>(ai + kAiPointZ));
        store<float>(candidate + kCandidateOffsetX, load<float>(ai + kAiPointX));
        store<float>(candidate + kCandidateOffsetZ, load<float>(ai + kAiPointZ));
        return 1;
    }
    if (load<uint8_t>(ai + kAiMode) != kAiModeAim) return 0;

    const uint32_t object = object_record(ctx, player);
    store<float>(aimPoint, load<float>(ai + kAiPointX));
    store<float>(aimPoint + 4, load<float>(ai + kAiPointZ));
    store<float>(aimVector, load<float>(aimPoint) - load<float>(anchor0));
    store<float>(aimVector + 4, load<float>(aimPoint + 4) - load<float>(anchor0 + 4));
    store<float>(aimVector + 8, -1.0f);   // overlays the gap vector's x
    const float reach = load<float>(object + kObjectReach);

    const auto direction = [&]() -> uint32_t {
        if (!(0.0f > load<float>(aimVector + 8))) return load<uint32_t>(aimVector + 12);
        const float z = load<float>(aimVector + 4) + kMinusZero;
        const float x = load<float>(aimVector) + kMinusZero;
        const int16_t angle = static_cast<int16_t>(call_game<int32_t>(load<uint32_t>(ctx + kContextAngle), x, z));
        return static_cast<uint16_t>(angle);
    };
    const math::SineCosine unit = math::fsca_sin_cos(direction() & 0xFFFF);
    store<float>(candidate + kCandidateDirection, unit.sin);
    store<float>(candidate + kCandidateDirection + 4, unit.cos);
    store<float>(candidate + kCandidateDirection, load<float>(candidate + kCandidateDirection) * reach);
    store<float>(candidate + kCandidateDirection + 4, load<float>(candidate + kCandidateDirection + 4) * reach);
    store<float>(candidate + kCandidateReach, load<float>(object + kObjectReach));
    store<uint32_t>(candidate + kCandidateHeading, direction());
    return 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C065874, ai_intercept_test, game::player::ai_intercept_test)
VS2_GAME_FUNCTION(0x0C065A38, ai_point_target_test, game::player::ai_point_target_test)
